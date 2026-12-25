#include "qpillarixintegration.h"
#include "pillarix_sys.h"

#include <QColor>
#include <QCoreApplication>
#include <QCursor>
#include <QGuiApplication>
#include <QVariant>
#include <QWindow>
#include <qpa/qwindowsysteminterface.h>
#include <QtGui/private/qfreetypefontdatabase_p.h>
#include <QtGui/private/qgenericunixeventdispatcher_p.h>

#include <cstddef>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/un.h>
#include <unistd.h>

static QPillarixIntegration* g_instance = nullptr;

__attribute__((constructor))
static void pillarix_force_qpa_env() {
    if (!std::getenv("QT_QPA_PLATFORM")) {
        qputenv("QT_QPA_PLATFORM", "pillarix");
    }
    if (!std::getenv("QT_QPA_FONTDIR")) {
        qputenv("QT_QPA_FONTDIR", "/system");
    }
}

static void qpa_serial(const char* s) {
    while (s && *s) {
        PillarixSys::syscall3(SYS_IO_OUT, 0x3F8, 1, static_cast<uint64_t>(static_cast<uint8_t>(*s++)));
    }
}

static int connectToCompositor() {
    int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::memcpy(addr.sun_path, PX_SOCK_ABSTRACT, PX_SOCK_ABSTRACT_LEN);
    socklen_t alen = static_cast<socklen_t>(offsetof(sockaddr_un, sun_path) + PX_SOCK_ABSTRACT_LEN);

    for (int attempt = 0; attempt < 80; ++attempt) {
        if (::connect(fd, reinterpret_cast<sockaddr*>(&addr), alen) == 0) {
            int fl = ::fcntl(fd, F_GETFL, 0);
            if (fl >= 0) ::fcntl(fd, F_SETFL, fl | O_NONBLOCK);
            return fd;
        }
        ::usleep(15000);
    }
    char buf[64];
    std::snprintf(buf, sizeof(buf), "[qpillarix] connect FAILED errno=%d\n", errno);
    qpa_serial(buf);
    ::close(fd);
    return -1;
}

static int createMemfd(const char* name, uint64_t size) {
    int fd = static_cast<int>(::syscall(SYS_memfd_create, name, 0));
    if (fd < 0) return -1;
    if (::ftruncate(fd, static_cast<off_t>(size)) != 0) {
        ::close(fd);
        return -1;
    }
    return fd;
}

/* QPillarixCursor */

QPillarixCursor::QPillarixCursor(QPillarixIntegration* integ) : m_integ(integ) {}

void QPillarixCursor::changeCursor(QCursor* windowCursor, QWindow* window) {
    int shape = windowCursor ? static_cast<int>(windowCursor->shape()) : static_cast<int>(Qt::ArrowCursor);
    if (shape == m_lastShape || !m_integ || m_integ->sockFd() < 0) return;
    m_lastShape = shape;

    PxProtoMsg msg{};
    msg.magic = PX_PROTO_MAGIC;
    msg.type = PX_C2S_SET_CURSOR;
    msg.win_id = window ? static_cast<uint32_t>(window->winId()) : 0;
    msg.param = shape;
    m_integ->sendProtoMsg(msg);
}

/* QPillarixTheme */

QPillarixTheme::QPillarixTheme() {
    const QColor windowBg(0x1e, 0x22, 0x28);
    const QColor baseBg(0x17, 0x1a, 0x20);
    const QColor surfaceBg(0x26, 0x2b, 0x33);
    const QColor textFg(0xef, 0xf0, 0xf1);
    const QColor textDim(0x9a, 0xa3, 0xaf);
    const QColor accent(0x3d, 0xae, 0xe9);

    m_palette.setColor(QPalette::Window, windowBg);
    m_palette.setColor(QPalette::WindowText, textFg);
    m_palette.setColor(QPalette::Base, baseBg);
    m_palette.setColor(QPalette::AlternateBase, surfaceBg);
    m_palette.setColor(QPalette::ToolTipBase, surfaceBg);
    m_palette.setColor(QPalette::ToolTipText, textFg);
    m_palette.setColor(QPalette::Text, textFg);
    m_palette.setColor(QPalette::Button, surfaceBg);
    m_palette.setColor(QPalette::ButtonText, textFg);
    m_palette.setColor(QPalette::BrightText, Qt::white);
    m_palette.setColor(QPalette::Link, accent);
    m_palette.setColor(QPalette::Highlight, accent);
    m_palette.setColor(QPalette::HighlightedText, Qt::white);
    m_palette.setColor(QPalette::PlaceholderText, textDim);
    m_palette.setColor(QPalette::Disabled, QPalette::Text, textDim);
    m_palette.setColor(QPalette::Disabled, QPalette::ButtonText, textDim);
}

const QPalette* QPillarixTheme::palette(Palette) const {
    return &m_palette;
}

QVariant QPillarixTheme::themeHint(ThemeHint hint) const {
    switch (hint) {
    case StyleNames:
        return QStringList{QStringLiteral("Fusion")};
    case MouseDoubleClickInterval:
        return 400;
    case CursorFlashTime:
        return 1000;
    case ShowShortcutsInContextMenus:
        return true;
    case UseFullScreenForPopupMenu:
        return false;
    case UiEffects:
        return 0;
    default:
        return QPlatformTheme::themeHint(hint);
    }
}

/* QPillarixScreen */

QPillarixScreen::QPillarixScreen(int w, int h) : m_w(w), m_h(h) {}

/* QPillarixClipboard */

QPillarixClipboard::QPillarixClipboard(QPillarixIntegration* integ)
    : m_integ(integ), m_mime(new QMimeData()) {}

QPillarixClipboard::~QPillarixClipboard() {
    delete m_mime;
}

bool QPillarixClipboard::supportsMode(QClipboard::Mode mode) const {
    return mode == QClipboard::Clipboard;
}

QMimeData* QPillarixClipboard::mimeData(QClipboard::Mode mode) {
    return (mode == QClipboard::Clipboard) ? m_mime : nullptr;
}

void QPillarixClipboard::updateFromServer(const QString& text) {
    if (!m_mime) m_mime = new QMimeData();
    m_mime->setText(text);
    emitChanged(QClipboard::Clipboard);
}

void QPillarixClipboard::setMimeData(QMimeData* data, QClipboard::Mode mode) {
    if (mode != QClipboard::Clipboard) return;
    if (m_mime != data) {
        delete m_mime;
        m_mime = data ? data : new QMimeData();
    }
    if (m_integ && m_mime->hasText()) {
        PxProtoMsg msg{};
        msg.magic = PX_PROTO_MAGIC;
        msg.type = PX_C2S_SET_CLIPBOARD;
        QByteArray utf8 = m_mime->text().toUtf8();
        std::snprintf(msg.text, sizeof(msg.text), "%s", utf8.constData());
        m_integ->sendProtoMsg(msg);
    }
    emitChanged(mode);
}

/* QPillarixWindow */

QPillarixWindow::QPillarixWindow(QWindow* window, uint32_t winId, QPillarixIntegration* integ)
    : QPlatformWindow(window), m_integ(integ), m_winId(winId) {
    int x = window->x();
    int y = window->y();
    int w = window->width() > 0 ? window->width() : 640;
    int h = window->height() > 0 ? window->height() : 420;

    QVariant roleProp = window->property("px_flags");
    uint32_t rflags = roleProp.isValid() ? roleProp.toUInt() : 0u;
    if (m_integ) {
        rflags |= m_integ->consumeNextWindowFlags();
    }
    Qt::WindowType wt = window->type();
    Qt::WindowFlags wf = window->flags();
    if (wt == Qt::Popup || wt == Qt::ToolTip || (wf & Qt::FramelessWindowHint)) {
        rflags |= PX_WIN_FLAG_FRAMELESS;
    }
    if (rflags & (PX_WIN_FLAG_DESKTOP | PX_WIN_FLAG_PANEL | PX_WIN_FLAG_OVERLAY)) {
        rflags |= PX_WIN_FLAG_FRAMELESS;
    }
    m_roleFlags = rflags;
    m_hasAlpha = (rflags & (PX_WIN_FLAG_OVERLAY | PX_WIN_FLAG_FRAMELESS)) != 0 ||
                 window->requestedFormat().alphaBufferSize() > 0;

    if (m_integ && m_integ->sockFd() >= 0) {
        PxProtoMsg msg{};
        msg.magic = PX_PROTO_MAGIC;
        msg.type = PX_C2S_CREATE_WINDOW;
        msg.flags = static_cast<uint16_t>(rflags);
        msg.win_id = m_winId;
        msg.x = (rflags & PX_WIN_FLAG_FRAMELESS) ? x : -1;
        msg.y = (rflags & PX_WIN_FLAG_FRAMELESS) ? y : -1;
        msg.w = w;
        msg.h = h;
        msg.param = static_cast<int32_t>(::getpid());
        QByteArray title = window->title().toUtf8();
        if (title.isEmpty()) title = QCoreApplication::applicationName().toUtf8();
        std::snprintf(msg.text, sizeof(msg.text), "%s",
                      title.isEmpty() ? "Qt 6 Application" : title.constData());
        m_integ->sendProtoMsg(msg);

        QRect createdRect(x, y, w, h);
        m_integ->waitForCreated(m_winId, createdRect);
        x = createdRect.x();
        y = createdRect.y();
        w = createdRect.width();
        h = createdRect.height();
    }

    m_syncingFromWm = true;
    QPlatformWindow::setGeometry(QRect(x, y, w, h));
    ensureSurface(w, h);
    m_syncingFromWm = false;
}

QPillarixWindow::~QPillarixWindow() {
    if (m_integ && m_integ->sockFd() >= 0) {
        PxProtoMsg msg{};
        msg.magic = PX_PROTO_MAGIC;
        msg.type = PX_C2S_DESTROY_WINDOW;
        msg.win_id = m_winId;
        m_integ->sendProtoMsg(msg);
    }
    if (m_surface) {
        if (m_mapLen > 0) {
            ::munmap(m_surface, m_mapLen);
        } else {
            delete[] m_surface;
        }
        m_surface = nullptr;
        m_mapLen = 0;
    }
    if (m_memfd >= 0) {
        ::close(m_memfd);
        m_memfd = -1;
    }
    if (m_integ) {
        m_integ->unregisterWindow(this);
    }
}

void QPillarixWindow::setGeometryFromWm(const QRect& rect) {
    m_syncingFromWm = true;
    QPlatformWindow::setGeometry(rect);
    ensureSurface(rect.width(), rect.height());
    m_syncingFromWm = false;
}

void QPillarixWindow::setGeometry(const QRect& rect) {
    QPlatformWindow::setGeometry(rect);
    ensureSurface(rect.width(), rect.height());
    if (m_integ && m_integ->sockFd() >= 0 && !m_syncingFromWm) {
        PxProtoMsg msg{};
        msg.magic = PX_PROTO_MAGIC;
        msg.type = PX_C2S_SET_GEOMETRY;
        msg.win_id = m_winId;
        msg.x = rect.x();
        msg.y = rect.y();
        msg.w = rect.width() > 0 ? rect.width() : 64;
        msg.h = rect.height() > 0 ? rect.height() : 40;
        m_integ->sendProtoMsg(msg);
    }
}

void QPillarixWindow::setVisible(bool visible) {
    QPlatformWindow::setVisible(visible);
    if (m_integ && m_integ->sockFd() >= 0) {
        PxProtoMsg msg{};
        msg.magic = PX_PROTO_MAGIC;
        msg.type = PX_C2S_SHOW_LAYER;
        msg.win_id = m_winId;
        msg.param = visible ? 1 : 0;
        m_integ->sendProtoMsg(msg);
    }
    if (visible) {
        if ((m_roleFlags & (PX_WIN_FLAG_DESKTOP | PX_WIN_FLAG_PANEL)) == 0) {
            QWindowSystemInterface::handleFocusWindowChanged(window(), Qt::ActiveWindowFocusReason);
        }
        QWindowSystemInterface::handleExposeEvent(window(), QRect(0, 0, geometry().width(), geometry().height()));
    }
}

void QPillarixWindow::setWindowTitle(const QString& title) {
    QPlatformWindow::setWindowTitle(title);
    if (m_integ && m_integ->sockFd() >= 0) {
        PxProtoMsg msg{};
        msg.magic = PX_PROTO_MAGIC;
        msg.type = PX_C2S_SET_TITLE;
        msg.win_id = m_winId;
        QByteArray utf8 = title.toUtf8();
        std::snprintf(msg.text, sizeof(msg.text), "%s", utf8.constData());
        m_integ->sendProtoMsg(msg);
    }
}

void QPillarixWindow::setWindowState(Qt::WindowStates state) {
    QPlatformWindow::setWindowState(state);
    if (m_integ && m_integ->sockFd() >= 0 && !m_syncingFromWm) {
        PxProtoMsg msg{};
        msg.magic = PX_PROTO_MAGIC;
        msg.type = PX_C2S_WINDOW_STATE;
        msg.win_id = m_winId;
        if (state & Qt::WindowMinimized) msg.param = 1;
        else if (state & Qt::WindowMaximized) msg.param = 2;
        else msg.param = 0;
        m_integ->sendProtoMsg(msg);
    }
}

void QPillarixWindow::raise() {
    if (m_integ && m_integ->sockFd() >= 0 && (m_roleFlags & PX_WIN_FLAG_DESKTOP) == 0) {
        PxProtoMsg msg{};
        msg.magic = PX_PROTO_MAGIC;
        msg.type = PX_C2S_WIN_ACTION;
        msg.win_id = m_winId;
        msg.param = PX_WIN_ACT_FOCUS;
        m_integ->sendProtoMsg(msg);
    }
}

void QPillarixWindow::lower() {}

void QPillarixWindow::ensureSurface(int w, int h) {
    if (w <= 0) w = 64;
    if (h <= 0) h = 40;
    if (w > 4096) w = 4096;
    if (h > 4096) h = 4096;
    if (m_surface && m_surfW == w && m_surfH == h) return;

    if (!m_integ || m_integ->sockFd() < 0) {
        if (m_surface && m_mapLen == 0) {
            delete[] m_surface;
        }
        m_surfW = w;
        m_surfH = h;
        m_mapLen = 0;
        m_surface = new uint32_t[static_cast<size_t>(w) * static_cast<size_t>(h)]();
        return;
    }

    uint64_t needed = static_cast<uint64_t>(w) * static_cast<uint64_t>(h) * 4ULL;
    if (needed > 16ULL * 1024ULL * 1024ULL) return;

    if (!m_surface || needed > m_mapLen) {
        if (m_surface && m_mapLen > 0) {
            ::munmap(m_surface, m_mapLen);
            m_surface = nullptr;
        }
        if (m_memfd >= 0) {
            ::close(m_memfd);
            m_memfd = -1;
        }
        uint64_t allocSz = (needed + 4095ULL) & ~4095ULL;
        int fd = createMemfd("pillarix-surface", allocSz);
        if (fd >= 0) {
            void* ptr = ::mmap(nullptr, allocSz, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
            if (ptr != MAP_FAILED && ptr != nullptr) {
                m_memfd = fd;
                m_mapLen = allocSz;
                m_surface = static_cast<uint32_t*>(ptr);
            } else {
                ::close(fd);
            }
        }
    }

    m_surfW = w;
    m_surfH = h;
    if (m_surface && m_memfd >= 0) {
        PxProtoMsg msg{};
        msg.magic = PX_PROTO_MAGIC;
        msg.type = PX_C2S_ATTACH_BUFFER;
        msg.flags = m_hasAlpha ? 1u : 0u;
        msg.win_id = m_winId;
        msg.w = w;
        msg.h = h;
        msg.param = w * 4;
        m_integ->sendProtoMsg(msg, m_memfd);
    }
}

void QPillarixWindow::commitSurface(const QRect& dirty) {
    if (m_integ && m_integ->sockFd() >= 0) {
        PxProtoMsg msg{};
        msg.magic = PX_PROTO_MAGIC;
        msg.type = PX_C2S_COMMIT;
        msg.win_id = m_winId;
        msg.x = dirty.x();
        msg.y = dirty.y();
        msg.w = dirty.width();
        msg.h = dirty.height();
        m_integ->sendProtoMsg(msg);
    }
}

/* QPillarixBackingStore */

QPillarixBackingStore::QPillarixBackingStore(QWindow* window)
    : QPlatformBackingStore(window) {
    resize(window->size(), QRegion());
}

QPaintDevice* QPillarixBackingStore::paintDevice() {
    return &m_image;
}

void QPillarixBackingStore::resize(const QSize& size, const QRegion&) {
    auto* pw = static_cast<QPillarixWindow*>(window()->handle());
    if (!pw) return;
    int w = size.width() > 0 ? size.width() : 640;
    int h = size.height() > 0 ? size.height() : 420;
    pw->ensureSurface(w, h);
    if (pw->surfacePtr()) {
        QImage::Format fmt = pw->hasAlpha() ? QImage::Format_ARGB32_Premultiplied : QImage::Format_RGB32;
        m_image = QImage(reinterpret_cast<uchar*>(pw->surfacePtr()),
                         pw->surfaceWidth(), pw->surfaceHeight(),
                         pw->surfaceWidth() * 4, fmt);
    }
}

void QPillarixBackingStore::flush(QWindow* window, const QRegion& region, const QPoint&) {
    auto* pw = static_cast<QPillarixWindow*>(window->handle());
    if (!pw || !pw->surfacePtr()) return;

    constexpr int kMaxCommitRects = 8;
    const QRect surfRect(0, 0, pw->surfaceWidth(), pw->surfaceHeight());
    QRegion clipped = region.intersected(surfRect);
    if (clipped.isEmpty()) {
        pw->commitSurface(surfRect);
        return;
    }
    if (clipped.rectCount() > kMaxCommitRects) {
        pw->commitSurface(clipped.boundingRect());
        return;
    }
    for (const QRect& r : clipped) {
        if (!r.isEmpty()) {
            pw->commitSurface(r);
        }
    }
}

/* QPillarixIntegration */

QPillarixIntegration::QPillarixIntegration() {
    g_instance = this;
    m_sockFd = connectToCompositor();
    int sw = 1920, sh = 1080;
    PillarixSys::screenInfo(sw, sh);
    m_screen = new QPillarixScreen(sw, sh);
    m_cursor = new QPillarixCursor(this);
    m_screen->setCursor(m_cursor);
    m_fontDb = new QFreeTypeFontDatabase();
    m_clipboard = new QPillarixClipboard(this);
}

QPillarixIntegration::~QPillarixIntegration() {
    if (g_instance == this) g_instance = nullptr;
    delete m_notifier;
    if (m_sockFd >= 0) {
        ::close(m_sockFd);
        m_sockFd = -1;
    }
    delete m_clipboard;
    delete m_fontDb;
    delete m_cursor;
}

QPillarixIntegration* QPillarixIntegration::instance() {
    return g_instance;
}

void QPillarixIntegration::setShellEventHandler(ShellEventHandler handler) {
    m_shellHandler = std::move(handler);
}

void QPillarixIntegration::initialize() {
    QWindowSystemInterface::handleScreenAdded(m_screen);

    if (m_sockFd >= 0) {
        m_notifier = new QSocketNotifier(m_sockFd, QSocketNotifier::Read);
        QObject::connect(m_notifier, &QSocketNotifier::activated, [this]() {
            onSocketReadable();
        });
    }
}

bool QPillarixIntegration::hasCapability(QPlatformIntegration::Capability cap) const {
    switch (cap) {
    case ThreadedPixmaps:
    case WindowManagement:
        return true;
    default:
        return false;
    }
}

QStringList QPillarixIntegration::themeNames() const {
    return QStringList{QStringLiteral("pillarix")};
}

QPlatformTheme* QPillarixIntegration::createPlatformTheme(const QString& name) const {
    if (name.compare(QLatin1String("pillarix"), Qt::CaseInsensitive) == 0) {
        return new QPillarixTheme();
    }
    return QPlatformIntegration::createPlatformTheme(name);
}

bool QPillarixIntegration::sendProtoMsg(const PxProtoMsg& msg, int passFd) const {
    if (m_sockFd < 0) return false;

    iovec iov{};
    iov.iov_base = const_cast<PxProtoMsg*>(&msg);
    iov.iov_len = sizeof(msg);

    alignas(cmsghdr) char cbuf[CMSG_SPACE(sizeof(int))]{};
    msghdr hdr{};
    hdr.msg_iov = &iov;
    hdr.msg_iovlen = 1;
    if (passFd >= 0) {
        hdr.msg_control = cbuf;
        hdr.msg_controllen = sizeof(cbuf);
        cmsghdr* ch = CMSG_FIRSTHDR(&hdr);
        ch->cmsg_level = SOL_SOCKET;
        ch->cmsg_type = SCM_RIGHTS;
        ch->cmsg_len = CMSG_LEN(sizeof(int));
        std::memcpy(CMSG_DATA(ch), &passFd, sizeof(int));
    }

    for (int retry = 0; retry < 50; ++retry) {
        ssize_t w = ::sendmsg(m_sockFd, &hdr, MSG_DONTWAIT);
        if (w == static_cast<ssize_t>(sizeof(msg))) return true;
        if (w < 0 && errno == EAGAIN) {
            pollfd pfd{ m_sockFd, POLLOUT, 0 };
            ::poll(&pfd, 1, 5);
            continue;
        }
        break;
    }
    return false;
}

bool QPillarixIntegration::readNextMsg(PxProtoMsg& outMsg) const {
    if (m_sockFd < 0) return false;
    while (m_rxLen < sizeof(PxProtoMsg)) {
        ssize_t r = ::recv(m_sockFd, m_rxBuf + m_rxLen, sizeof(PxProtoMsg) - m_rxLen, MSG_DONTWAIT);
        if (r > 0) {
            m_rxLen += static_cast<size_t>(r);
            continue;
        }
        if (r == 0) {
            QCoreApplication::quit();
            return false;
        }
        return false;
    }
    std::memcpy(&outMsg, m_rxBuf, sizeof(PxProtoMsg));
    m_rxLen = 0;
    return outMsg.magic == PX_PROTO_MAGIC;
}

bool QPillarixIntegration::waitForShellAck(const QString& token, bool& outAuthenticated) {
    outAuthenticated = false;
    if (m_sockFd < 0) return false;

    PxProtoMsg hello{};
    hello.magic = PX_PROTO_MAGIC;
    hello.type = PX_C2S_SHELL_HELLO;
    QByteArray utf8 = token.toUtf8();
    std::snprintf(hello.text, sizeof(hello.text), "%s", utf8.constData());
    if (!sendProtoMsg(hello)) return false;

    for (int tries = 0; tries < 200; ++tries) {
        PxProtoMsg msg{};
        if (readNextMsg(msg)) {
            if (msg.type == PX_S2C_SHELL_ACK) {
                outAuthenticated = (msg.flags != 0);
                return msg.param == 1;
            }
            dispatchServerMsg(msg);
            continue;
        }
        pollfd pfd{ m_sockFd, POLLIN, 0 };
        ::poll(&pfd, 1, 5);
    }
    return false;
}

void QPillarixIntegration::waitForCreated(uint32_t winId, QRect& outRect) const {
    if (m_sockFd < 0) return;
    for (int tries = 0; tries < 200; ++tries) {
        PxProtoMsg msg{};
        if (readNextMsg(msg)) {
            if (msg.type == PX_S2C_CREATED && msg.win_id == winId) {
                outRect = QRect(msg.x, msg.y, msg.w, msg.h);
                m_themeId = static_cast<uint32_t>(msg.param);
                return;
            }
            dispatchServerMsg(msg);
            continue;
        }
        pollfd pfd{ m_sockFd, POLLIN, 0 };
        ::poll(&pfd, 1, 5);
    }
    qpa_serial("[qpillarix] waitForCreated TIMEOUT\n");
}

QPlatformWindow* QPillarixIntegration::createPlatformWindow(QWindow* window) const {
    uint32_t wid = m_nextWinId++;
    auto* w = new QPillarixWindow(window, wid, const_cast<QPillarixIntegration*>(this));
    m_windows.append(w);
    return w;
}

void QPillarixIntegration::unregisterWindow(QPillarixWindow* win) const {
    if (win && m_hoveredWindow == win->window()) {
        m_hoveredWindow = nullptr;
    }
    m_windows.removeAll(win);
}

QPlatformBackingStore* QPillarixIntegration::createPlatformBackingStore(QWindow* window) const {
    return new QPillarixBackingStore(window);
}

QAbstractEventDispatcher* QPillarixIntegration::createEventDispatcher() const {
    return createUnixEventDispatcher();
}

QPlatformFontDatabase* QPillarixIntegration::fontDatabase() const {
    return m_fontDb;
}

QPlatformClipboard* QPillarixIntegration::clipboard() const {
    return m_clipboard;
}

QPillarixWindow* QPillarixIntegration::findWindowById(uint32_t winId) const {
    for (QPillarixWindow* pw : m_windows) {
        if (pw && pw->protoWinId() == winId) return pw;
    }
    return nullptr;
}

static Qt::MouseButtons toQtButtons(uint8_t mask) {
    Qt::MouseButtons b = Qt::NoButton;
    if (mask & 1) b |= Qt::LeftButton;
    if (mask & 2) b |= Qt::RightButton;
    if (mask & 4) b |= Qt::MiddleButton;
    return b;
}

static Qt::MouseButton toQtChangedButton(int32_t mask) {
    if (mask & 1) return Qt::LeftButton;
    if (mask & 2) return Qt::RightButton;
    if (mask & 4) return Qt::MiddleButton;
    return Qt::NoButton;
}

void QPillarixIntegration::dispatchServerMsg(const PxProtoMsg& msg) const {
    if (msg.type == PX_S2C_THEME) {
        m_themeId = static_cast<uint32_t>(msg.param);
        return;
    }
    if (msg.type == PX_S2C_CLIPBOARD) {
        if (m_clipboard) m_clipboard->updateFromServer(QString::fromUtf8(msg.text));
        return;
    }
    if (msg.type == PX_S2C_WIN_EVENT || msg.type == PX_S2C_AUTH_RESULT || msg.type == PX_S2C_OVERLAY_DISMISS) {
        if (m_shellHandler) {
            m_shellHandler(msg);
        }
        return;
    }

    QPillarixWindow* pw = findWindowById(msg.win_id);
    if (!pw || !pw->window()) return;
    QWindow* qwin = pw->window();

    if (msg.type == PX_S2C_CLOSE) {
        QWindowSystemInterface::handleCloseEvent(qwin);
    } else if (msg.type == PX_S2C_CONFIGURE) {
        if (msg.w > 0 && msg.h > 0) {
            QRect ng(msg.x, msg.y, msg.w, msg.h);
            bool resized = (msg.w != pw->surfaceWidth() || msg.h != pw->surfaceHeight());
            pw->setGeometryFromWm(ng);
            QWindowSystemInterface::handleGeometryChange(qwin, ng);
            if (resized) {
                QWindowSystemInterface::handleExposeEvent(qwin, QRect(0, 0, msg.w, msg.h));
            }
        }
    } else if (msg.type == PX_S2C_FOCUS) {
        if (msg.param != 0) {
            QWindowSystemInterface::handleFocusWindowChanged(qwin, Qt::ActiveWindowFocusReason);
        } else {
            m_keymap.resetModifiers();
            if (QGuiApplication::focusWindow() == qwin) {
                QWindowSystemInterface::handleFocusWindowChanged(nullptr, Qt::ActiveWindowFocusReason);
            }
        }
    } else if (msg.type == PX_S2C_LEAVE) {
        if (m_hoveredWindow == qwin) {
            QWindowSystemInterface::handleLeaveEvent(qwin);
            m_hoveredWindow = nullptr;
        }
    } else if (msg.type == PX_S2C_MOUSE) {
        uint8_t evType = static_cast<uint8_t>(msg.flags);
        QPointF pos(msg.x, msg.y);
        QPointF gpos(pw->geometry().x() + msg.x, pw->geometry().y() + msg.y);
        if (m_hoveredWindow != qwin) {
            if (m_hoveredWindow) {
                QWindowSystemInterface::handleLeaveEvent(m_hoveredWindow);
            }
            QWindowSystemInterface::handleEnterEvent(qwin, pos, gpos);
            m_hoveredWindow = qwin;
        }
        if (evType == 5) {
            QWindowSystemInterface::handleWheelEvent(qwin, pos, gpos, QPoint(),
                                                     QPoint(0, -msg.param * 120));
        } else {
            Qt::MouseButtons btns = toQtButtons(static_cast<uint8_t>(msg.w));
            Qt::MouseButton changed = (evType == 3) ? Qt::NoButton : toQtChangedButton(msg.param);
            if (evType != 3 && changed == Qt::NoButton) changed = Qt::LeftButton;
            QEvent::Type et = (evType == 1) ? QEvent::MouseButtonPress
                             : (evType == 2) ? QEvent::MouseButtonRelease
                             : QEvent::MouseMove;
            if (evType == 1 && (pw->roleFlags() & (PX_WIN_FLAG_DESKTOP | PX_WIN_FLAG_PANEL)) == 0) {
                QWindowSystemInterface::handleFocusWindowChanged(qwin, Qt::ActiveWindowFocusReason);
            }
            QWindowSystemInterface::handleMouseEvent(qwin, pos, gpos, btns, changed, et);
        }
    } else if (msg.type == PX_S2C_KEY) {
        handleScancode(qwin, msg.param);
    }
}

void QPillarixIntegration::onSocketReadable() {
    if (m_sockFd < 0) return;
    PxProtoMsg msg{};
    while (readNextMsg(msg)) {
        dispatchServerMsg(msg);
    }
    QWindowSystemInterface::flushWindowSystemEvents();
    QCoreApplication::sendPostedEvents();
}

void QPillarixIntegration::handleScancode(QWindow* qwin, int sc) const {
    if (!qwin) return;
    PxKeyEventDecoded ev = m_keymap.decode(sc);
    if (!ev.emitEvent) return;
    QWindowSystemInterface::handleKeyEvent(
        qwin,
        ev.release ? QEvent::KeyRelease : QEvent::KeyPress,
        ev.key,
        ev.mods,
        ev.text);
}

/* Фабрика плагинов */

QPlatformIntegration* QPillarixIntegrationPlugin::create(const QString& system, const QStringList&) {
    if (system.compare(QLatin1String("pillarix"), Qt::CaseInsensitive) == 0) {
        return new QPillarixIntegration();
    }
    return nullptr;
}
