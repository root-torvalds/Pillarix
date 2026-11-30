#include "px_fs.h"

#include <QPainter>
#include <QPixmap>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

inline int64_t sc3(uint64_t n, uint64_t a1, uint64_t a2, uint64_t a3) {
    int64_t ret;
    uint64_t d1, d2, d3;
    __asm__ volatile("int $0x80"
        : "=a"(ret), "=D"(d1), "=S"(d2), "=d"(d3)
        : "a"(n), "1"(a1), "2"(a2), "3"(a3)
        : "rcx", "r8", "r9", "r10", "r11", "memory");
    return ret;
}

QIcon makeFolderIcon() {
    QPixmap pm(32, 32);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);

    p.setPen(Qt::NoPen);
    p.setBrush(QColor(41, 128, 185));
    p.drawRoundedRect(2, 5, 13, 8, 2, 2);
    p.setBrush(QColor(61, 174, 233));
    p.drawRoundedRect(2, 9, 28, 19, 3, 3);
    p.setBrush(QColor(115, 205, 248));
    p.drawRect(4, 11, 24, 2);
    return QIcon(pm);
}

QIcon makeFileIcon(const QColor& accent, const QString& tag) {
    QPixmap pm(32, 32);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);

    p.setPen(QPen(QColor(110, 120, 132), 1));
    p.setBrush(QColor(232, 236, 240));
    p.drawRoundedRect(5, 2, 22, 28, 3, 3);

    p.setPen(Qt::NoPen);
    p.setBrush(accent);
    p.drawRoundedRect(6, 18, 20, 11, 2, 2);

    if (!tag.isEmpty()) {
        p.setPen(Qt::white);
        QFont f = p.font();
        f.setPixelSize(8);
        f.setBold(true);
        p.setFont(f);
        p.drawText(QRect(6, 18, 20, 11), Qt::AlignCenter, tag);
    } else {
        p.setBrush(QColor(180, 190, 200));
        p.drawRect(9, 7, 14, 2);
        p.drawRect(9, 11, 10, 2);
    }
    return QIcon(pm);
}

bool copySingleFile(const QString& src, const QString& dst) {
    QByteArray s = src.toUtf8();
    QByteArray d = dst.toUtf8();
    int in = ::open(s.constData(), O_RDONLY);
    if (in < 0) return false;
    int out = ::open(d.constData(), O_CREAT | O_WRONLY | O_TRUNC, 0644);
    if (out < 0) {
        ::close(in);
        return false;
    }
    QByteArray buf(32768, Qt::Uninitialized);
    bool ok = true;
    for (;;) {
        ssize_t n = ::read(in, buf.data(), static_cast<size_t>(buf.size()));
        if (n < 0) { ok = false; break; }
        if (n == 0) break;
        ssize_t off = 0;
        while (off < n) {
            ssize_t w = ::write(out, buf.constData() + off, static_cast<size_t>(n - off));
            if (w <= 0) { ok = false; break; }
            off += w;
        }
        if (!ok) break;
    }
    ::close(in);
    ::close(out);
    return ok;
}

} // namespace

namespace PxFs {

QString joinPath(const QString& dir, const QString& name) {
    if (dir.isEmpty() || dir == "/") return "/" + name;
    return dir.endsWith('/') ? (dir + name) : (dir + "/" + name);
}

QString parentPath(const QString& path) {
    if (path.isEmpty() || path == "/") return "/";
    QString clean = path;
    while (clean.size() > 1 && clean.endsWith('/')) clean.chop(1);
    int idx = clean.lastIndexOf('/');
    if (idx <= 0) return "/";
    return clean.left(idx);
}

QString baseName(const QString& path) {
    if (path == "/") return "/";
    QString clean = path;
    while (clean.size() > 1 && clean.endsWith('/')) clean.chop(1);
    int idx = clean.lastIndexOf('/');
    return (idx >= 0) ? clean.mid(idx + 1) : clean;
}

QVector<PxFsEntry> listDir(const QString& path) {
    QVector<PxFsEntry> out;
    QByteArray pbytes = path.toUtf8();
    DIR* d = ::opendir(pbytes.constData());
    if (!d) return out;

    while (dirent* de = ::readdir(d)) {
        QString name = QString::fromUtf8(de->d_name);
        if (name == "." || name == "..") continue;

        PxFsEntry ent;
        ent.name = name;
        ent.isDir = (de->d_type == DT_DIR);

        QByteArray full = joinPath(path, name).toUtf8();
        struct stat st{};
        if (::stat(full.constData(), &st) == 0) {
            ent.isDir = S_ISDIR(st.st_mode);
            ent.size = ent.isDir ? 0ULL : static_cast<uint64_t>(st.st_size > 0 ? st.st_size : 0);
            ent.mtime = static_cast<int64_t>(st.st_mtime);
            ent.mode = static_cast<uint32_t>(st.st_mode);
        }
        out.push_back(ent);
    }
    ::closedir(d);
    return out;
}

bool statEntry(const QString& path, PxFsEntry& out) {
    QByteArray p = path.toUtf8();
    struct stat st{};
    if (::stat(p.constData(), &st) != 0) return false;
    out.name = baseName(path);
    out.isDir = S_ISDIR(st.st_mode);
    out.size = out.isDir ? 0ULL : static_cast<uint64_t>(st.st_size > 0 ? st.st_size : 0);
    out.mtime = static_cast<int64_t>(st.st_mtime);
    out.mode = static_cast<uint32_t>(st.st_mode);
    return true;
}

bool isDir(const QString& path) {
    QByteArray p = path.toUtf8();
    struct stat st{};
    return ::stat(p.constData(), &st) == 0 && S_ISDIR(st.st_mode);
}

bool exists(const QString& path) {
    QByteArray p = path.toUtf8();
    struct stat st{};
    return ::stat(p.constData(), &st) == 0;
}

QByteArray readFile(const QString& path, int maxBytes) {
    if (maxBytes <= 0) return {};
    QByteArray p = path.toUtf8();
    int fd = ::open(p.constData(), O_RDONLY);
    if (fd < 0) return {};

    QByteArray buf;
    buf.reserve(std::min(maxBytes, 65536));
    char tmp[8192];
    int total = 0;
    while (total < maxBytes) {
        int want = std::min(static_cast<int>(sizeof(tmp)), maxBytes - total);
        ssize_t n = ::read(fd, tmp, static_cast<size_t>(want));
        if (n <= 0) break;
        buf.append(tmp, static_cast<int>(n));
        total += static_cast<int>(n);
    }
    ::close(fd);
    return buf;
}

bool writeFile(const QString& path, const QByteArray& data) {
    QByteArray p = path.toUtf8();
    int fd = ::open(p.constData(), O_CREAT | O_WRONLY | O_TRUNC, 0644);
    if (fd < 0) return false;

    int off = 0;
    int sz = data.size();
    bool ok = true;
    while (off < sz) {
        ssize_t w = ::write(fd, data.constData() + off, static_cast<size_t>(sz - off));
        if (w <= 0) { ok = false; break; }
        off += static_cast<int>(w);
    }
    ::close(fd);
    return ok;
}

bool mkdir(const QString& path) {
    QByteArray p = path.toUtf8();
    return ::mkdir(p.constData(), 0755) == 0;
}

bool removeRecursive(const QString& path) {
    if (isDir(path)) {
        const auto items = listDir(path);
        for (const auto& it : items) {
            if (!removeRecursive(joinPath(path, it.name))) return false;
        }
        QByteArray p = path.toUtf8();
        return ::rmdir(p.constData()) == 0;
    }
    QByteArray p = path.toUtf8();
    return ::unlink(p.constData()) == 0;
}

bool copyRecursive(const QString& src, const QString& dst) {
    if (src == dst) return true;
    if (isDir(src)) {
        if (!mkdir(dst) && !isDir(dst)) return false;
        const auto items = listDir(src);
        for (const auto& it : items) {
            if (!copyRecursive(joinPath(src, it.name), joinPath(dst, it.name)))
                return false;
        }
        return true;
    }
    return copySingleFile(src, dst);
}

bool moveItem(const QString& src, const QString& dst) {
    if (src == dst) return true;
    QByteArray s = src.toUtf8();
    QByteArray d = dst.toUtf8();
    if (::rename(s.constData(), d.constData()) == 0) return true;
    if (!copyRecursive(src, dst)) return false;
    return removeRecursive(src);
}

bool duplicateItem(const QString& path) {
    QString candidate = path + "_copy";
    int n = 2;
    while (exists(candidate) && n < 100) {
        candidate = path + "_copy" + QString::number(n++);
    }
    return copyRecursive(path, candidate);
}

int launchApp(const QString& path) {
    QByteArray p = path.toUtf8();
    return static_cast<int>(sc3(42, reinterpret_cast<uint64_t>(p.constData()), 0, 0));
}

int launchAppArgs(const QString& path, const QString& args) {
    QByteArray p = path.toUtf8();
    QByteArray a = args.toUtf8();
    return static_cast<int>(sc3(26, reinterpret_cast<uint64_t>(p.constData()),
                                reinterpret_cast<uint64_t>(a.constData()), 0));
}

QString formatSize(uint64_t bytes) {
    if (bytes < 1024ULL) return QString::number(bytes) + " B";
    if (bytes < 1024ULL * 1024ULL) return QString::number(bytes / 1024.0, 'f', 1) + " KB";
    if (bytes < 1024ULL * 1024ULL * 1024ULL) return QString::number(bytes / (1024.0 * 1024.0), 'f', 2) + " MB";
    return QString::number(bytes / (1024.0 * 1024.0 * 1024.0), 'f', 2) + " GB";
}

QString formatTime(int64_t mtime) {
    if (mtime <= 0) return "-";
    std::time_t t = static_cast<std::time_t>(mtime);
    std::tm tmBuf{};
    if (!::localtime_r(&t, &tmBuf)) return "-";
    char buf[32];
    if (std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M", &tmBuf) == 0) return "-";
    return QString::fromLatin1(buf);
}

QString formatPermissions(uint32_t mode, bool isDirFlag) {
    QString s;
    s.reserve(10);
    s += isDirFlag ? 'd' : '-';
    s += (mode & 0400) ? 'r' : '-';
    s += (mode & 0200) ? 'w' : '-';
    s += (mode & 0100) ? 'x' : '-';
    s += (mode & 0040) ? 'r' : '-';
    s += (mode & 0020) ? 'w' : '-';
    s += (mode & 0010) ? 'x' : '-';
    s += (mode & 0004) ? 'r' : '-';
    s += (mode & 0002) ? 'w' : '-';
    s += (mode & 0001) ? 'x' : '-';
    return s;
}

QString fileTypeLabel(const PxFsEntry& entry) {
    if (entry.isDir) return "Folder";
    const QString low = entry.name.toLower();
    if (low.endsWith(".plx")) return "PLX Executable";
    if (low.endsWith(".elf")) return "ELF Executable";
    if (low.endsWith(".sh"))  return "Shell Script";
    if (low.endsWith(".bin")) return "Binary Data";
    if (low.endsWith(".png") || low.endsWith(".jpg") || low.endsWith(".jpeg") || low.endsWith(".svg"))
        return "Image";
    if (low.endsWith(".c") || low.endsWith(".cpp") || low.endsWith(".h") || low.endsWith(".rs") || low.endsWith(".py"))
        return "Source Code";
    if (low.endsWith(".txt") || low.endsWith(".md") || low.endsWith(".log"))
        return "Text Document";
    if (low.endsWith(".cfg") || low.endsWith(".conf") || low.endsWith(".lnk") || low.endsWith(".desktop") || low.endsWith(".json"))
        return "Configuration";
    if ((entry.mode & 0111) != 0) return "Executable";
    return "File";
}

QIcon iconForEntry(const PxFsEntry& entry) {
    static QIcon icFolder = makeFolderIcon();
    static QIcon icApp    = makeFileIcon(QColor(39, 174, 96), "EXE");
    static QIcon icCfg    = makeFileIcon(QColor(230, 126, 34), "CFG");
    static QIcon icSh     = makeFileIcon(QColor(41, 128, 185), "SH");
    static QIcon icImg    = makeFileIcon(QColor(155, 89, 182), "IMG");
    static QIcon icCode   = makeFileIcon(QColor(22, 160, 133), "SRC");
    static QIcon icTxt    = makeFileIcon(QColor(52, 73, 94), "TXT");
    static QIcon icFile   = makeFileIcon(QColor(127, 140, 141), "");

    if (entry.isDir) return icFolder;
    const QString low = entry.name.toLower();
    if (low.endsWith(".plx") || low.endsWith(".elf") || (entry.mode & 0111)) return icApp;
    if (low.endsWith(".cfg") || low.endsWith(".conf") || low.endsWith(".lnk") || low.endsWith(".desktop") || low.endsWith(".json"))
        return icCfg;
    if (low.endsWith(".sh")) return icSh;
    if (low.endsWith(".png") || low.endsWith(".jpg") || low.endsWith(".jpeg") || low.endsWith(".svg"))
        return icImg;
    if (low.endsWith(".c") || low.endsWith(".cpp") || low.endsWith(".h") || low.endsWith(".rs") || low.endsWith(".py"))
        return icCode;
    if (low.endsWith(".txt") || low.endsWith(".md") || low.endsWith(".log"))
        return icTxt;
    return icFile;
}

} // namespace PxFs
