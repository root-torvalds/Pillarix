#include <QApplication>
#include <QClipboard>
#include <QFont>
#include <QFontMetrics>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QPainter>
#include <QTimer>
#include <QWheelEvent>
#include <QWidget>
#include <QtPlugin>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <map>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

#include "de_ipc.h"
#include "pillarix_sys.h"

Q_IMPORT_PLUGIN(QPillarixIntegrationPlugin)

namespace {

struct TaskInfo {
    int id;
    int cpu_id;
    int is_user;
    int state;
    uint64_t rsp, kstack_top, user_mem_base, user_mem_size, exit_code, ticks_used;
    char name[32];
};

struct CpuInfo {
    uint32_t cpu_id;
    uint32_t task_count;
    uint64_t ticks;
};

inline int64_t sc3(uint64_t n, uint64_t a1, uint64_t a2, uint64_t a3) {
    int64_t ret;
    uint64_t d1, d2, d3;
    __asm__ volatile("int $0x80"
        : "=a"(ret), "=D"(d1), "=S"(d2), "=d"(d3)
        : "a"(n), "1"(a1), "2"(a2), "3"(a3)
        : "rcx", "r8", "r9", "r10", "r11", "memory");
    return ret;
}

int sysOutCapture(uint64_t op, void* buf, uint64_t len) {
    return static_cast<int>(sc3(38, op, reinterpret_cast<uint64_t>(buf), len));
}

int sysSpawnArgs(const char* path, const char* args) {
    return static_cast<int>(sc3(26, reinterpret_cast<uint64_t>(path), reinterpret_cast<uint64_t>(args), 0));
}

uint64_t sysWait(int tid) {
    return static_cast<uint64_t>(sc3(27, static_cast<uint64_t>(tid), 0, 0));
}

int sysPs(TaskInfo* out, int maxItems) {
    return static_cast<int>(sc3(28, reinterpret_cast<uint64_t>(out), static_cast<uint64_t>(maxItems), 0));
}

int sysCores(CpuInfo* out, int maxItems) {
    return static_cast<int>(sc3(29, reinterpret_cast<uint64_t>(out), static_cast<uint64_t>(maxItems), 0));
}

void sysReboot() { sc3(30, 0, 0, 0); }
void sysShutdown() { sc3(31, 0, 0, 0); }

QColor ansiColor(int idx, bool bright) {
    static const QColor norm[8] = {
        QColor(24, 26, 32),   QColor(224, 108, 117), QColor(152, 195, 121), QColor(229, 192, 123),
        QColor(97, 175, 239), QColor(198, 120, 221), QColor(86, 182, 194),  QColor(220, 223, 228)
    };
    static const QColor hi[8] = {
        QColor(92, 99, 112),  QColor(255, 128, 138), QColor(172, 224, 140), QColor(255, 215, 140),
        QColor(128, 198, 255),QColor(222, 145, 255), QColor(110, 215, 225), QColor(255, 255, 255)
    };
    if (idx < 0 || idx >= 8) return QColor(220, 223, 228);
    return bright ? hi[idx] : norm[idx];
}

struct Cell {
    char32_t ch = U' ';
    QColor fg = QColor(220, 223, 228);
    QColor bg = QColor(18, 20, 25);
};

class TerminalWidget : public QWidget {
public:
    explicit TerminalWidget(QWidget* parent = nullptr) : QWidget(parent) {
        setFocusPolicy(Qt::StrongFocus);
        setAttribute(Qt::WA_OpaquePaintEvent);

        m_font = QApplication::font();
        if (m_font.pointSize() <= 0) m_font.setPointSize(13);
        m_font.setFixedPitch(true);
        QFontMetrics fm(m_font);
        m_cellW = std::max(8, fm.horizontalAdvance('M'));
        m_cellH = std::max(16, fm.height() + 2);
        m_ascent = fm.ascent();

        m_env["HOME"] = "/";
        m_env["PATH"] = "/:/apps/core:/apps/GUI:/system/bin";
        m_env["TERM"] = "xterm-256color";
        m_env["SHELL"] = "/apps/GUI/de_term";
        m_env["PWD"] = "/";
        m_aliases["ll"] = "ls -l";
        m_aliases["la"] = "ls -a";
        m_aliases["cls"] = "clear";

        recalcGrid(80, 24);

        feedText("\x1b[96mmsh-qt\x1b[0m - Pillarix Qt 6 Shell ready. Type \x1b[32mhelp\x1b[0m.\r\n");
        showPrompt();

        m_pollTimer = new QTimer(this);
        m_pollTimer->setInterval(12);
        connect(m_pollTimer, &QTimer::timeout, this, &TerminalWidget::pollRunningChild);
        m_pollTimer->start();
    }

    ~TerminalWidget() override {
        if (m_fgTid >= 0) {
            sysOutCapture(0, nullptr, 0);
        }
    }

protected:
    void resizeEvent(QResizeEvent* ev) override {
        QWidget::resizeEvent(ev);
        int cols = std::max(20, (width() - 16) / m_cellW);
        int rows = std::max(6, (height() - 16) / m_cellH);
        recalcGrid(cols, rows);
    }

    void paintEvent(QPaintEvent* ev) override {
        QPainter p(this);
        p.setFont(m_font);
        const QColor defaultBg(18, 20, 25);
        const QRect dirty = ev->rect().isValid() ? ev->rect() : rect();
        p.fillRect(dirty, defaultBg);

        int totalHist = static_cast<int>(m_history.size());
        if (m_scrollOffset > totalHist) m_scrollOffset = totalHist;
        if (m_scrollOffset < 0) m_scrollOffset = 0;

        int rStart = std::max(0, (dirty.top() - 8) / m_cellH);
        int rEnd = std::min(m_rows - 1, (dirty.bottom() - 8) / m_cellH);

        for (int r = rStart; r <= rEnd; ++r) {
            int virtRow = totalHist - m_scrollOffset + r;
            const std::vector<Cell>* rowPtr = nullptr;
            if (virtRow >= 0 && virtRow < totalHist) {
                rowPtr = &m_history[virtRow];
            } else if (virtRow >= totalHist && (virtRow - totalHist) < m_rows) {
                rowPtr = &m_screen[virtRow - totalHist];
            }
            if (!rowPtr) continue;

            int y = 8 + r * m_cellH;
            int ncols = std::min(m_cols, static_cast<int>(rowPtr->size()));
            int c = 0;
            while (c < ncols) {
                const Cell& first = (*rowPtr)[c];
                if (first.bg != defaultBg) {
                    int bc = c + 1;
                    while (bc < ncols && (*rowPtr)[bc].bg == first.bg) bc++;
                    p.fillRect(8 + c * m_cellW, y, (bc - c) * m_cellW, m_cellH, first.bg);
                    c = bc;
                } else {
                    c++;
                }
            }
            c = 0;
            while (c < ncols) {
                const Cell& first = (*rowPtr)[c];
                if (first.ch == ' ' || first.ch == '\0') {
                    c++;
                    continue;
                }
                int sc = c;
                QString run;
                QColor fg = first.fg;
                while (c < ncols) {
                    const Cell& cur = (*rowPtr)[c];
                    if (cur.ch == 0 || (cur.ch != U' ' && cur.fg != fg)) break;
                    char32_t cp = cur.ch;
                    run.append(QString::fromUcs4(&cp, 1));
                    c++;
                }
                while (!run.isEmpty() && run.back() == ' ') run.chop(1);
                if (!run.isEmpty()) {
                    p.setPen(fg);
                    p.drawText(8 + sc * m_cellW, y + m_ascent, run);
                }
            }
        }

        if (m_scrollOffset == 0 && m_cy >= rStart && m_cy <= rEnd && m_cx >= 0 && m_cx < m_cols) {
            int cx = 8 + m_cx * m_cellW;
            int cy = 8 + m_cy * m_cellH;
            p.fillRect(cx, cy + 1, 2, m_cellH - 2, QColor(0, 225, 215));
        }
    }

    void keyPressEvent(QKeyEvent* ev) override {
        int key = ev->key();
        Qt::KeyboardModifiers mods = ev->modifiers();

        if (key == Qt::Key_PageUp) {
            m_scrollOffset = std::min(static_cast<int>(m_history.size()), m_scrollOffset + std::max(1, m_rows - 2));
            update();
            return;
        }
        if (key == Qt::Key_PageDown) {
            m_scrollOffset = std::max(0, m_scrollOffset - std::max(1, m_rows - 2));
            update();
            return;
        }

        m_scrollOffset = 0;

        // If a foreground child process is running, forward keys to its stdin capture
        if (m_fgTid >= 0) {
            QByteArray out;
            if ((mods & Qt::ControlModifier) && key == Qt::Key_C) {
                out.append('\x03');
            } else if ((mods & Qt::ControlModifier) && key == Qt::Key_D) {
                out.append('\x04');
            } else if (key == Qt::Key_Return || key == Qt::Key_Enter) {
                out.append('\r');
            } else if (key == Qt::Key_Backspace) {
                out.append('\x7f');
            } else if (key == Qt::Key_Tab) {
                out.append('\t');
            } else if (key == Qt::Key_Escape) {
                out.append('\x1b');
            } else if (key == Qt::Key_Up) {
                out.append("\x1b[A");
            } else if (key == Qt::Key_Down) {
                out.append("\x1b[B");
            } else if (key == Qt::Key_Right) {
                out.append("\x1b[C");
            } else if (key == Qt::Key_Left) {
                out.append("\x1b[D");
            } else {
                QString txt = ev->text();
                if (!txt.isEmpty()) out = txt.toUtf8();
            }
            if (!out.isEmpty()) {
                sysOutCapture(3, out.data(), static_cast<uint64_t>(out.size()));
            }
            return;
        }

        // Built-in instant Qt6 line editor for msh
        if ((mods & Qt::ControlModifier) && (mods & Qt::ShiftModifier) && key == Qt::Key_V) {
            if (auto* cb = QGuiApplication::clipboard()) {
                QByteArray utf8 = cb->text().toUtf8();
                for (char ch : utf8) {
                    if (ch == '\r' || ch == '\n') break;
                    if (static_cast<unsigned char>(ch) >= 32) {
                        m_line.insert(m_line.begin() + m_cursor, ch);
                        m_cursor++;
                    }
                }
                redrawPrompt();
            }
            return;
        }
        if ((mods & Qt::ControlModifier) && key == Qt::Key_L) {
            feedText("\x1b[2J\x1b[H");
            showPrompt();
            return;
        }
        if ((mods & Qt::ControlModifier) && key == Qt::Key_C) {
            feedText("^C\r\n");
            m_line.clear();
            m_cursor = 0;
            showPrompt();
            return;
        }
        if ((mods & Qt::ControlModifier) && key == Qt::Key_U) {
            m_line.clear();
            m_cursor = 0;
            redrawPrompt();
            return;
        }
        if ((mods & Qt::ControlModifier) && key == Qt::Key_A) {
            m_cursor = 0;
            redrawPrompt();
            return;
        }
        if ((mods & Qt::ControlModifier) && key == Qt::Key_E) {
            m_cursor = static_cast<int>(m_line.size());
            redrawPrompt();
            return;
        }

        if (key == Qt::Key_Return || key == Qt::Key_Enter) {
            feedText("\r\n");
            std::string cmd = m_line;
            m_line.clear();
            m_cursor = 0;
            if (!cmd.empty()) {
                if (m_hist.empty() || m_hist.back() != cmd) {
                    m_hist.push_back(cmd);
                    if (m_hist.size() > 64) m_hist.erase(m_hist.begin());
                }
                m_histIdx = static_cast<int>(m_hist.size());
                executeCommand(cmd);
            }
            if (m_fgTid < 0) {
                showPrompt();
            }
            return;
        }

        if (key == Qt::Key_Backspace) {
            if (m_cursor > 0) {
                int prev = utf8PrevBoundary(m_line, m_cursor);
                m_line.erase(m_line.begin() + prev, m_line.begin() + m_cursor);
                m_cursor = prev;
                redrawPrompt();
            }
            return;
        }
        if (key == Qt::Key_Delete) {
            if (m_cursor < static_cast<int>(m_line.size())) {
                int next = utf8NextBoundary(m_line, m_cursor);
                m_line.erase(m_line.begin() + m_cursor, m_line.begin() + next);
                redrawPrompt();
            }
            return;
        }
        if (key == Qt::Key_Left) {
            if (m_cursor > 0) {
                m_cursor = utf8PrevBoundary(m_line, m_cursor);
                redrawPrompt();
            }
            return;
        }
        if (key == Qt::Key_Right) {
            if (m_cursor < static_cast<int>(m_line.size())) {
                m_cursor = utf8NextBoundary(m_line, m_cursor);
                redrawPrompt();
            }
            return;
        }
        if (key == Qt::Key_Home) {
            m_cursor = 0;
            redrawPrompt();
            return;
        }
        if (key == Qt::Key_End) {
            m_cursor = static_cast<int>(m_line.size());
            redrawPrompt();
            return;
        }
        if (key == Qt::Key_Up) {
            if (!m_hist.empty() && m_histIdx > 0) {
                m_histIdx--;
                m_line = m_hist[m_histIdx];
                m_cursor = static_cast<int>(m_line.size());
                redrawPrompt();
            }
            return;
        }
        if (key == Qt::Key_Down) {
            if (m_histIdx < static_cast<int>(m_hist.size()) - 1) {
                m_histIdx++;
                m_line = m_hist[m_histIdx];
            } else {
                m_histIdx = static_cast<int>(m_hist.size());
                m_line.clear();
            }
            m_cursor = static_cast<int>(m_line.size());
            redrawPrompt();
            return;
        }
        if (key == Qt::Key_Tab) {
            handleTabComplete();
            return;
        }

        QString txt = ev->text();
        if (!txt.isEmpty()) {
            QByteArray utf8 = txt.toUtf8();
            bool inserted = false;
            for (char ch : utf8) {
                unsigned char uch = static_cast<unsigned char>(ch);
                if (uch >= 32 && uch != 127) {
                    m_line.insert(m_line.begin() + m_cursor, ch);
                    m_cursor++;
                    inserted = true;
                }
            }
            if (inserted) {
                redrawPrompt();
            }
        }
    }

    void wheelEvent(QWheelEvent* ev) override {
        int dy = ev->angleDelta().y();
        if (dy > 0) {
            m_scrollOffset = std::min(static_cast<int>(m_history.size()), m_scrollOffset + 3);
            update();
        } else if (dy < 0) {
            m_scrollOffset = std::max(0, m_scrollOffset - 3);
            update();
        }
        ev->accept();
    }

private:
    static int utf8CharCount(const std::string& s, int byteEnd) {
        int cnt = 0;
        int lim = std::min(byteEnd, static_cast<int>(s.size()));
        for (int i = 0; i < lim; ++i) {
            if ((static_cast<unsigned char>(s[i]) & 0xC0) != 0x80) cnt++;
        }
        return cnt;
    }

    static int utf8PrevBoundary(const std::string& s, int pos) {
        if (pos <= 0) return 0;
        int p = pos - 1;
        while (p > 0 && (static_cast<unsigned char>(s[p]) & 0xC0) == 0x80) p--;
        return p;
    }

    static int utf8NextBoundary(const std::string& s, int pos) {
        int n = static_cast<int>(s.size());
        if (pos >= n) return n;
        int p = pos + 1;
        while (p < n && (static_cast<unsigned char>(s[p]) & 0xC0) == 0x80) p++;
        return p;
    }
    std::string normalizePath(const std::string& p) const {
        if (p.empty()) return m_cwd;
        std::string raw = (p[0] == '/') ? p : (m_cwd == "/" ? ("/" + p) : (m_cwd + "/" + p));
        std::vector<std::string> parts;
        size_t i = 0;
        while (i < raw.size()) {
            while (i < raw.size() && raw[i] == '/') i++;
            size_t j = i;
            while (j < raw.size() && raw[j] != '/') j++;
            if (j > i) {
                std::string seg = raw.substr(i, j - i);
                if (seg == "..") {
                    if (!parts.empty()) parts.pop_back();
                } else if (seg != ".") {
                    parts.push_back(seg);
                }
            }
            i = j;
        }
        if (parts.empty()) return "/";
        std::string res;
        for (const auto& s : parts) res += "/" + s;
        return res;
    }

    std::string resolveProgram(const std::string& cmd) const {
        if (cmd.find('/') != std::string::npos) {
            std::string p = normalizePath(cmd);
            struct stat st{};
            if (::stat(p.c_str(), &st) == 0 && !S_ISDIR(st.st_mode)) return p;
            if (::stat((p + ".plx").c_str(), &st) == 0) return p + ".plx";
            return {};
        }
        auto it = m_env.find("PATH");
        std::string pathEnv = (it != m_env.end()) ? it->second : "/:/apps/core:/apps/GUI";
        size_t i = 0;
        while (i <= pathEnv.size()) {
            size_t colon = pathEnv.find(':', i);
            std::string dir = (colon == std::string::npos) ? pathEnv.substr(i) : pathEnv.substr(i, colon - i);
            if (!dir.empty()) {
                std::string cand = (dir == "/") ? ("/" + cmd) : (dir + "/" + cmd);
                struct stat st{};
                if (::stat(cand.c_str(), &st) == 0 && !S_ISDIR(st.st_mode)) return cand;
                if (::stat((cand + ".plx").c_str(), &st) == 0) return cand + ".plx";
            }
            if (colon == std::string::npos) break;
            i = colon + 1;
        }
        return {};
    }

    void handleTabComplete() {
        size_t sp = m_line.rfind(' ', m_cursor > 0 ? m_cursor - 1 : 0);
        size_t start = (sp == std::string::npos) ? 0 : sp + 1;
        std::string prefix = m_line.substr(start, m_cursor - start);

        std::string dirPath = m_cwd;
        std::string filePref = prefix;
        size_t slash = prefix.rfind('/');
        if (slash != std::string::npos) {
            dirPath = normalizePath(prefix.substr(0, slash == 0 ? 1 : slash));
            filePref = prefix.substr(slash + 1);
        }

        std::vector<std::string> matches;
        if (DIR* d = ::opendir(dirPath.c_str())) {
            while (dirent* ent = ::readdir(d)) {
                std::string name = ent->d_name;
                if (name == "." || name == "..") continue;
                if (name.rfind(filePref, 0) == 0) {
                    if (ent->d_type == DT_DIR) name += "/";
                    matches.push_back(name);
                }
            }
            ::closedir(d);
        }
        if (matches.size() == 1) {
            std::string add = matches[0].substr(filePref.size());
            m_line.insert(m_cursor, add);
            m_cursor += static_cast<int>(add.size());
            redrawPrompt();
        } else if (matches.size() > 1) {
            feedText("\r\n");
            for (const auto& m : matches) {
                feedText((m + "  ").c_str());
            }
            feedText("\r\n");
            redrawPrompt();
        }
    }

    std::vector<std::string> splitArgs(const std::string& line) {
        std::vector<std::string> args;
        size_t i = 0;
        while (i < line.size()) {
            while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) i++;
            if (i >= line.size()) break;
            std::string tok;
            bool inQ = false;
            char qch = 0;
            while (i < line.size()) {
                char c = line[i];
                if (inQ) {
                    if (c == qch) { inQ = false; i++; continue; }
                    tok += c;
                    i++;
                } else {
                    if (c == ' ' || c == '\t') break;
                    if (c == '"' || c == '\'') { inQ = true; qch = c; i++; continue; }
                    tok += c;
                    i++;
                }
            }
            args.push_back(tok);
        }
        return args;
    }

    void printOut(const std::string& s) {
        std::string conv;
        conv.reserve(s.size() + 16);
        for (size_t i = 0; i < s.size(); ++i) {
            if (s[i] == '\n' && (i == 0 || s[i - 1] != '\r')) conv += '\r';
            conv += s[i];
        }
        feedText(conv.c_str(), static_cast<int>(conv.size()));
    }

    void executeCommand(const std::string& rawLine) {
        auto args = splitArgs(rawLine);
        if (args.empty()) return;

        auto ait = m_aliases.find(args[0]);
        if (ait != m_aliases.end()) {
            auto rep = splitArgs(ait->second);
            rep.insert(rep.end(), args.begin() + 1, args.end());
            args.swap(rep);
        }

        const std::string& cmd = args[0];

        if (cmd == "clear" || cmd == "cls") {
            feedText("\x1b[2J\x1b[H");
            return;
        }
        if (cmd == "exit") {
            QApplication::quit();
            return;
        }
        if (cmd == "reboot") { sysReboot(); return; }
        if (cmd == "shutdown") { sysShutdown(); return; }

        if (cmd == "help") {
            printOut(
                "Built-in commands:\n"
                "  help, clear, pwd, cd, ls [-l|-a], cat, echo, touch, mkdir, rmdir,\n"
                "  rm, cp, mv, head, tail, wc, grep, ps, cores, uname, ver,\n"
                "  env, export, unset, alias, history, which, exit, reboot, shutdown\n"
            );
            return;
        }
        if (cmd == "ver" || cmd == "uname") {
            printOut("Pillarix OS x86_64 UEFI (Hybrid C + Rust, Qt 6.8.2 Plasma Shell)\n");
            return;
        }
        if (cmd == "pwd") {
            printOut(m_cwd + "\n");
            return;
        }
        if (cmd == "cd") {
            std::string target = (args.size() > 1) ? normalizePath(args[1]) : "/";
            struct stat st{};
            if (::stat(target.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
                m_cwd = target;
                m_env["PWD"] = m_cwd;
                ::chdir(m_cwd.c_str());
            } else {
                printOut("\x1b[31mcd: no such directory: " + target + "\x1b[0m\n");
            }
            return;
        }
        if (cmd == "echo") {
            std::string out;
            for (size_t i = 1; i < args.size(); ++i) {
                if (i > 1) out += ' ';
                if (!args[i].empty() && args[i][0] == '$') {
                    auto eit = m_env.find(args[i].substr(1));
                    if (eit != m_env.end()) out += eit->second;
                } else {
                    out += args[i];
                }
            }
            printOut(out + "\n");
            return;
        }
        if (cmd == "ls") {
            bool showAll = false, longFmt = false;
            std::string target = m_cwd;
            for (size_t i = 1; i < args.size(); ++i) {
                if (args[i] == "-a") showAll = true;
                else if (args[i] == "-l") longFmt = true;
                else if (args[i] == "-la" || args[i] == "-al") { showAll = true; longFmt = true; }
                else target = normalizePath(args[i]);
            }
            DIR* d = ::opendir(target.c_str());
            if (!d) {
                printOut("\x1b[31mls: cannot open " + target + "\x1b[0m\n");
                return;
            }
            std::vector<std::pair<std::string, bool>> entries;
            while (dirent* ent = ::readdir(d)) {
                std::string name = ent->d_name;
                if (!showAll && name[0] == '.') continue;
                bool isDir = (ent->d_type == DT_DIR);
                entries.push_back({name, isDir});
            }
            ::closedir(d);
            std::sort(entries.begin(), entries.end());
            for (const auto& e : entries) {
                std::string full = (target == "/") ? ("/" + e.first) : (target + "/" + e.first);
                struct stat st{};
                ::stat(full.c_str(), &st);
                if (longFmt) {
                    char buf[128];
                    std::snprintf(buf, sizeof(buf), "%c %8lld  ", e.second ? 'd' : '-', static_cast<long long>(st.st_size));
                    printOut(std::string(buf) + (e.second ? "\x1b[94m" + e.first + "/\x1b[0m\n" : e.first + "\n"));
                } else {
                    printOut((e.second ? "\x1b[94m" + e.first + "/\x1b[0m  " : e.first + "  "));
                }
            }
            if (!longFmt && !entries.empty()) printOut("\n");
            return;
        }
        if (cmd == "cat" && args.size() > 1) {
            for (size_t i = 1; i < args.size(); ++i) {
                std::string p = normalizePath(args[i]);
                int fd = ::open(p.c_str(), O_RDONLY);
                if (fd < 0) {
                    printOut("\x1b[31mcat: cannot open " + p + "\x1b[0m\n");
                    continue;
                }
                char buf[1024];
                ssize_t n;
                while ((n = ::read(fd, buf, sizeof(buf))) > 0) {
                    printOut(std::string(buf, static_cast<size_t>(n)));
                }
                ::close(fd);
                printOut("\n");
            }
            return;
        }
        if (cmd == "touch" && args.size() > 1) {
            std::string p = normalizePath(args[1]);
            int fd = ::open(p.c_str(), O_CREAT | O_WRONLY, 0644);
            if (fd >= 0) ::close(fd);
            else printOut("\x1b[31mtouch: failed\x1b[0m\n");
            return;
        }
        if (cmd == "mkdir" && args.size() > 1) {
            std::string p = normalizePath(args[1]);
            if (::mkdir(p.c_str(), 0755) != 0) printOut("\x1b[31mmkdir: failed\x1b[0m\n");
            return;
        }
        if (cmd == "rmdir" && args.size() > 1) {
            std::string p = normalizePath(args[1]);
            if (::rmdir(p.c_str()) != 0) printOut("\x1b[31mrmdir: failed\x1b[0m\n");
            return;
        }
        if (cmd == "rm" && args.size() > 1) {
            std::string p = normalizePath(args[1]);
            if (::unlink(p.c_str()) != 0 && ::rmdir(p.c_str()) != 0) printOut("\x1b[31mrm: failed\x1b[0m\n");
            return;
        }
        if (cmd == "cp" && args.size() > 2) {
            std::string src = normalizePath(args[1]);
            std::string dst = normalizePath(args[2]);
            int in = ::open(src.c_str(), O_RDONLY);
            if (in < 0) { printOut("\x1b[31mcp: cannot open src\x1b[0m\n"); return; }
            int out = ::open(dst.c_str(), O_CREAT | O_WRONLY | O_TRUNC, 0644);
            if (out < 0) { ::close(in); printOut("\x1b[31mcp: cannot open dst\x1b[0m\n"); return; }
            char buf[2048];
            ssize_t n;
            while ((n = ::read(in, buf, sizeof(buf))) > 0) ::write(out, buf, static_cast<size_t>(n));
            ::close(in);
            ::close(out);
            return;
        }
        if (cmd == "mv" && args.size() > 2) {
            if (::rename(normalizePath(args[1]).c_str(), normalizePath(args[2]).c_str()) != 0) {
                printOut("\x1b[31mmv: failed\x1b[0m\n");
            }
            return;
        }
        if (cmd == "ps") {
            std::vector<TaskInfo> list(128);
            int cnt = sysPs(list.data(), 128);
            printOut("  PID  CPU  STATE    TICKS     NAME\n");
            const char* stNames[] = {"FREE", "RUN ", "ZOMB", "BLCK"};
            for (int i = 0; i < cnt; ++i) {
                const char* st = (list[i].state >= 0 && list[i].state < 4) ? stNames[list[i].state] : "?   ";
                char line[128];
                std::snprintf(line, sizeof(line), "%5d  %3d  %s  %7llu   %s\n",
                              list[i].id, list[i].cpu_id, st,
                              static_cast<unsigned long long>(list[i].ticks_used), list[i].name);
                printOut(line);
            }
            return;
        }
        if (cmd == "cores") {
            CpuInfo ci[16]{};
            int n = sysCores(ci, 16);
            for (int i = 0; i < n; ++i) {
                char line[96];
                std::snprintf(line, sizeof(line), "CPU %u: tasks=%u ticks=%llu\n",
                              ci[i].cpu_id, ci[i].task_count, static_cast<unsigned long long>(ci[i].ticks));
                printOut(line);
            }
            return;
        }
        if (cmd == "env") {
            for (const auto& kv : m_env) printOut(kv.first + "=" + kv.second + "\n");
            return;
        }
        if (cmd == "export" && args.size() > 1) {
            size_t eq = args[1].find('=');
            if (eq != std::string::npos) m_env[args[1].substr(0, eq)] = args[1].substr(eq + 1);
            return;
        }
        if (cmd == "unset" && args.size() > 1) {
            m_env.erase(args[1]);
            return;
        }
        if (cmd == "alias") {
            if (args.size() == 1) {
                for (const auto& kv : m_aliases) printOut("alias " + kv.first + "='" + kv.second + "'\n");
            } else {
                size_t eq = args[1].find('=');
                if (eq != std::string::npos) m_aliases[args[1].substr(0, eq)] = args[1].substr(eq + 1);
            }
            return;
        }
        if (cmd == "history") {
            for (size_t i = 0; i < m_hist.size(); ++i) {
                char buf[32];
                std::snprintf(buf, sizeof(buf), "%3zu  ", i + 1);
                printOut(std::string(buf) + m_hist[i] + "\n");
            }
            return;
        }
        if (cmd == "which" && args.size() > 1) {
            std::string p = resolveProgram(args[1]);
            printOut(p.empty() ? ("\x1b[31mnot found: " + args[1] + "\x1b[0m\n") : (p + "\n"));
            return;
        }

        // External program execution
        bool bg = (!args.empty() && args.back() == "&");
        if (bg) args.pop_back();
        if (args.empty()) return;

        std::string bin = resolveProgram(args[0]);
        if (bin.empty()) {
            printOut("\x1b[31mmsh: command not found: " + args[0] + "\x1b[0m\n");
            return;
        }
        if (bin.rfind("/apps/GUI/", 0) == 0) bg = true;

        std::string argStr;
        for (size_t i = 1; i < args.size(); ++i) {
            if (i > 1) argStr += ' ';
            argStr += args[i];
        }

        if (bg) {
            int tid = sysSpawnArgs(bin.c_str(), argStr.empty() ? nullptr : argStr.c_str());
            if (tid < 0) printOut("\x1b[31mFailed to spawn " + bin + "\x1b[0m\n");
            else printOut("[bg tid=" + std::to_string(tid) + "] " + bin + "\n");
        } else {
            sysOutCapture(1, nullptr, 0);
            int tid = sysSpawnArgs(bin.c_str(), argStr.empty() ? nullptr : argStr.c_str());
            if (tid < 0) {
                sysOutCapture(0, nullptr, 0);
                printOut("\x1b[31mFailed to spawn " + bin + "\x1b[0m\n");
            } else {
                m_fgTid = tid;
            }
        }
    }

    void pollRunningChild() {
        if (m_fgTid < 0) return;

        bool changed = false;
        for (int iter = 0; iter < 8; ++iter) {
            int n = sysOutCapture(2, m_capBuf, sizeof(m_capBuf));
            if (n <= 0) break;
            printOut(std::string(m_capBuf, static_cast<size_t>(n)));
            changed = true;
        }

        TaskInfo list[128];
        int cnt = sysPs(list, 128);
        bool alive = false;
        if (cnt >= 0) {
            for (int i = 0; i < cnt; ++i) {
                if (list[i].id == m_fgTid && list[i].state != 2 && list[i].state != 0) {
                    alive = true;
                    break;
                }
            }
        }
        if (!alive) {
            for (int iter = 0; iter < 4; ++iter) {
                int n = sysOutCapture(2, m_capBuf, sizeof(m_capBuf));
                if (n <= 0) break;
                printOut(std::string(m_capBuf, static_cast<size_t>(n)));
                changed = true;
            }
            sysWait(m_fgTid);
            sysOutCapture(0, nullptr, 0);
            m_fgTid = -1;
            showPrompt();
            changed = true;
        }
        if (changed) update();
    }

    void showPrompt() {
        m_promptRow = m_cy;
        std::string p = "\x1b[92mpillarix\x1b[0m:\x1b[94m" + m_cwd + "\x1b[0m > ";
        feedText(p.c_str(), static_cast<int>(p.size()));
        m_promptCol = m_cx;
        update();
    }

    void redrawPrompt() {
        if (m_cy < 0 || m_cy >= m_rows) return;
        std::string p = "\r\x1b[2K\x1b[92mpillarix\x1b[0m:\x1b[94m" + m_cwd + "\x1b[0m > " + m_line;
        feedText(p.c_str(), static_cast<int>(p.size()));
        m_cx = std::clamp(m_promptCol + utf8CharCount(m_line, m_cursor), 0, m_cols - 1);
        update(0, 8 + m_cy * m_cellH, width(), m_cellH + 4);
    }

    void recalcGrid(int cols, int rows) {
        if (cols == m_cols && rows == m_rows && !m_screen.empty()) return;
        std::vector<std::vector<Cell>> next(rows, std::vector<Cell>(cols));
        int copyR = std::min(rows, static_cast<int>(m_screen.size()));
        for (int r = 0; r < copyR; ++r) {
            int copyC = std::min(cols, static_cast<int>(m_screen[r].size()));
            for (int c = 0; c < copyC; ++c) next[r][c] = m_screen[r][c];
        }
        m_cols = cols;
        m_rows = rows;
        m_screen.swap(next);
        m_cx = std::clamp(m_cx, 0, std::max(0, m_cols - 1));
        m_cy = std::clamp(m_cy, 0, std::max(0, m_rows - 1));
    }

    void scrollUp() {
        if (m_screen.empty()) return;
        m_history.push_back(m_screen.front());
        if (m_history.size() > 500) m_history.erase(m_history.begin());
        for (int r = 1; r < m_rows; ++r) m_screen[r - 1] = std::move(m_screen[r]);
        m_screen[m_rows - 1].assign(m_cols, Cell{});
        if (m_promptRow > 0) m_promptRow--;
    }

    void putChar(char32_t ch) {
        if (ch == '\r') { m_cx = 0; return; }
        if (ch == '\n') {
            m_cx = 0;
            m_cy++;
            if (m_cy >= m_rows) { scrollUp(); m_cy = m_rows - 1; }
            return;
        }
        if (ch == '\b' || ch == 0x7f) { if (m_cx > 0) m_cx--; return; }
        if (ch == '\t') {
            int nextTab = (m_cx + 4) & ~3;
            while (m_cx < nextTab && m_cx < m_cols) {
                m_screen[m_cy][m_cx] = Cell{U' ', m_curFg, m_curBg};
                m_cx++;
            }
            return;
        }
        if (ch < 32) return;
        if (m_cx >= m_cols) {
            m_cx = 0;
            m_cy++;
            if (m_cy >= m_rows) { scrollUp(); m_cy = m_rows - 1; }
        }
        m_screen[m_cy][m_cx] = Cell{ch, m_curFg, m_curBg};
        m_cx++;
    }

    void handleCsi(char finalCh) {
        int params[8] = {0};
        int pcnt = 0, cur = 0;
        bool hasNum = false;
        for (char ch : m_csiBuf) {
            if (ch >= '0' && ch <= '9') { cur = cur * 10 + (ch - '0'); hasNum = true; }
            else if (ch == ';') { if (pcnt < 8) params[pcnt++] = hasNum ? cur : 0; cur = 0; hasNum = false; }
        }
        if (hasNum && pcnt < 8) params[pcnt++] = cur;
        int p0 = (pcnt > 0 && params[0] > 0) ? params[0] : 1;

        if (finalCh == 'm') {
            if (pcnt == 0) { m_curFg = QColor(220, 223, 228); m_curBg = QColor(18, 20, 25); return; }
            for (int i = 0; i < pcnt; ++i) {
                int v = params[i];
                if (v == 0) { m_curFg = QColor(220, 223, 228); m_curBg = QColor(18, 20, 25); }
                else if (v >= 30 && v <= 37) m_curFg = ansiColor(v - 30, false);
                else if (v >= 90 && v <= 97) m_curFg = ansiColor(v - 90, true);
                else if (v == 39) m_curFg = QColor(220, 223, 228);
                else if (v >= 40 && v <= 47) m_curBg = ansiColor(v - 40, false);
                else if (v == 49) m_curBg = QColor(18, 20, 25);
            }
        } else if (finalCh == 'A') m_cy = std::max(0, m_cy - p0);
        else if (finalCh == 'B') m_cy = std::min(m_rows - 1, m_cy + p0);
        else if (finalCh == 'C') m_cx = std::min(m_cols - 1, m_cx + p0);
        else if (finalCh == 'D') m_cx = std::max(0, m_cx - p0);
        else if (finalCh == 'G') m_cx = std::clamp(p0 - 1, 0, m_cols - 1);
        else if (finalCh == 'H' || finalCh == 'f') {
            int row = (pcnt >= 1 && params[0] > 0) ? params[0] : 1;
            int col = (pcnt >= 2 && params[1] > 0) ? params[1] : 1;
            m_cy = std::clamp(row - 1, 0, m_rows - 1);
            m_cx = std::clamp(col - 1, 0, m_cols - 1);
        } else if (finalCh == 'J' && (pcnt == 0 || params[0] == 2)) {
            for (auto& row : m_screen) row.assign(m_cols, Cell{});
            m_cx = 0; m_cy = 0;
        } else if (finalCh == 'K') {
            int mode = (pcnt > 0) ? params[0] : 0;
            if (mode == 0) for (int c = m_cx; c < m_cols; ++c) m_screen[m_cy][c] = Cell{};
            else if (mode == 1) for (int c = 0; c <= m_cx && c < m_cols; ++c) m_screen[m_cy][c] = Cell{};
            else if (mode == 2) m_screen[m_cy].assign(m_cols, Cell{});
        }
    }

    void feedText(const char* data, int len = -1) {
        if (len < 0) len = static_cast<int>(std::strlen(data));
        for (int i = 0; i < len; ++i) {
            unsigned char b = static_cast<unsigned char>(data[i]);
            if (m_escState == 0) {
                if (b == 0x1B) {
                    m_escState = 1;
                    m_utf8Need = 0;
                } else if (b < 0x80) {
                    m_utf8Need = 0;
                    putChar(static_cast<char32_t>(b));
                } else if ((b & 0xE0) == 0xC0) {
                    m_utf8Acc = b & 0x1F; m_utf8Need = 1;
                } else if ((b & 0xF0) == 0xE0) {
                    m_utf8Acc = b & 0x0F; m_utf8Need = 2;
                } else if ((b & 0xF8) == 0xF0) {
                    m_utf8Acc = b & 0x07; m_utf8Need = 3;
                } else if ((b & 0xC0) == 0x80 && m_utf8Need > 0) {
                    m_utf8Acc = (m_utf8Acc << 6) | (b & 0x3F);
                    if (--m_utf8Need == 0) {
                        putChar(m_utf8Acc);
                    }
                }
            } else if (m_escState == 1) {
                if (b == '[') { m_escState = 2; m_csiBuf.clear(); }
                else m_escState = 0;
            } else if (m_escState == 2) {
                if (b >= 0x40 && b <= 0x7E) { handleCsi(static_cast<char>(b)); m_escState = 0; }
                else if (m_csiBuf.size() < 48) m_csiBuf.push_back(static_cast<char>(b));
            }
        }
    }

    QFont m_font;
    int m_cellW = 9, m_cellH = 18, m_ascent = 14;
    int m_cols = 80, m_rows = 24;
    int m_cx = 0, m_cy = 0;
    int m_promptRow = 0, m_promptCol = 0;
    int m_scrollOffset = 0;
    int m_fgTid = -1;
    int m_escState = 0;
    char32_t m_utf8Acc = 0;
    int m_utf8Need = 0;
    char m_capBuf[1024]{};
    std::vector<char> m_csiBuf;
    QColor m_curFg = QColor(220, 223, 228);
    QColor m_curBg = QColor(18, 20, 25);
    std::vector<std::vector<Cell>> m_screen;
    std::vector<std::vector<Cell>> m_history;

    std::string m_cwd = "/";
    std::string m_line;
    int m_cursor = 0;
    std::vector<std::string> m_hist;
    int m_histIdx = 0;
    std::map<std::string, std::string> m_env;
    std::map<std::string, std::string> m_aliases;
    QTimer* m_pollTimer = nullptr;
};

} // namespace

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    app.setApplicationName("Terminal");

    auto* term = new TerminalWidget();
    term->setWindowTitle("Terminal");
    term->resize(800, 470);
    term->show();
    return app.exec();
}
