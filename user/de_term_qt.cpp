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
#include <cstring>
#include <string>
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

QColor ansiColor(int idx, bool bright) {
    static const QColor norm[8] = {
        QColor(30, 33, 40),    QColor(224, 108, 117), QColor(152, 195, 121), QColor(229, 192, 123),
        QColor(97, 175, 239),  QColor(198, 120, 221), QColor(86, 182, 194),  QColor(220, 223, 228)
    };
    static const QColor hi[8] = {
        QColor(92, 99, 112),   QColor(240, 128, 138), QColor(172, 220, 140), QColor(242, 212, 145),
        QColor(125, 196, 255), QColor(218, 148, 240), QColor(110, 212, 224), QColor(255, 255, 255)
    };
    if (idx < 0 || idx > 7) return norm[7];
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
        m_font.setStyleHint(QFont::Monospace);
        m_font.setFixedPitch(true);
        QFontMetrics fm(m_font);
        m_cellW = std::max(8, fm.averageCharWidth());
        m_cellH = std::max(16, fm.height() + 2);
        m_ascent = fm.ascent();

        recalcGrid(80, 24);

        sysOutCapture(1, nullptr, 0);
        m_shellTid = sysSpawnArgs("/apps/core/msh", "--no-autostart");
        if (m_shellTid < 0) {
            m_shellTid = sysSpawnArgs("/msh", "--no-autostart");
        }
        if (m_shellTid < 0) {
            sysOutCapture(0, nullptr, 0);
            feedText("\x1b[31mFailed to spawn /apps/core/msh\x1b[0m\r\n");
        }

        m_pollTimer = new QTimer(this);
        m_pollTimer->setInterval(12);
        connect(m_pollTimer, &QTimer::timeout, this, &TerminalWidget::pollShell);
        m_pollTimer->start();
    }

    ~TerminalWidget() override {
        if (m_shellTid >= 0) {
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
        if (m_shellTid < 0) return;

        QByteArray out;
        if ((mods & Qt::ControlModifier) && (mods & Qt::ShiftModifier) && key == Qt::Key_V) {
            if (auto* cb = QGuiApplication::clipboard()) {
                out = cb->text().toUtf8();
            }
        } else if ((mods & Qt::ControlModifier) && key >= Qt::Key_A && key <= Qt::Key_Z) {
            out.append(static_cast<char>(key - Qt::Key_A + 1));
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
        } else if (key == Qt::Key_Home) {
            out.append("\x1b[H");
        } else if (key == Qt::Key_End) {
            out.append("\x1b[F");
        } else {
            QString txt = ev->text();
            if (!txt.isEmpty()) out = txt.toUtf8();
        }

        if (!out.isEmpty()) {
            sysOutCapture(3, out.data(), static_cast<uint64_t>(out.size()));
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
    void printOut(const std::string& s) {
        std::string norm;
        norm.reserve(s.size() + 16);
        for (char c : s) {
            if (c == '\n') norm += "\r\n";
            else norm += c;
        }
        feedText(norm.c_str(), static_cast<int>(norm.size()));
    }

    void pollShell() {
        if (m_shellTid < 0) return;

        bool changed = false;
        for (int iter = 0; iter < 12; ++iter) {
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
                if (list[i].id == m_shellTid && list[i].state != 2 && list[i].state != 0) {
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
            sysWait(m_shellTid);
            sysOutCapture(0, nullptr, 0);
            m_shellTid = -1;
            QApplication::quit();
            return;
        }
        if (changed) update();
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
    int m_scrollOffset = 0;
    int m_shellTid = -1;
    int m_escState = 0;
    char32_t m_utf8Acc = 0;
    int m_utf8Need = 0;
    char m_capBuf[1024]{};
    std::vector<char> m_csiBuf;
    QColor m_curFg = QColor(220, 223, 228);
    QColor m_curBg = QColor(18, 20, 25);
    std::vector<std::vector<Cell>> m_screen;
    std::vector<std::vector<Cell>> m_history;
    QTimer* m_pollTimer = nullptr;
};

} // пространство имён

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    app.setApplicationName("Terminal");

    auto* term = new TerminalWidget();
    term->setWindowTitle("Terminal");
    term->resize(800, 470);
    term->show();
    return app.exec();
}
