#include "qpillarixintegration.h"
#include "pillarix_sys.h"

#include <QCoreApplication>
#include <QWindow>
#include <qpa/qwindowsysteminterface.h>
#include <QtGui/private/qfreetypefontdatabase_p.h>
#include <QtGui/private/qgenericunixeventdispatcher_p.h>

#include <cctype>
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

#ifndef SYS_memfd_create
#define SYS_memfd_create 319
#endif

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
        PillarixSys::syscall3(44, 0x3F8, 1, static_cast<uint64_t>(static_cast<uint8_t>(*s++)));
    }
}

static int connectToCompositor() {
    int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::memcpy(addr.sun_path, PX_SOCK_ABSTRACT, PX_SOCK_ABSTRACT_LEN);
    socklen_t alen = static_cast<socklen_t>(offsetof(sockaddr_un, sun_path) + PX_SOCK_ABSTRACT_LEN);

    for (int attempt = 0; attempt < 40; ++attempt) {
        if (::connect(fd, reinterpret_cast<sockaddr*>(&addr), alen) == 0) {
            int fl = ::fcntl(fd, F_GETFL, 0);
            if (fl >= 0) ::fcntl(fd, F_SETFL, fl | O_NONBLOCK);
            qpa_serial("[qpillarix] AF_UNIX connected\n");
            return fd;
        }
        ::usleep(10000);
    }
    { char buf[64]; std::snprintf(buf, sizeof(buf), "[qpillarix] connect FAILED errno=%d\n", errno); qpa_serial(buf); }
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
    : QPlatformWindow(window), m_integ(integ), m_winId(winId), m_isPrimary(winId == 1) {
    int x = window->x();
    int y = window->y();
    int w = window->width() > 0 ? window->width() : 640;
    int h = window->height() > 0 ? window->height() : 420;

    if (m_integ && m_integ->sockFd() >= 0) {
        Qt::WindowType wt = window->type();
        Qt::WindowFlags wf = window->flags();
        uint16_t rflags = (wt == Qt::Popup || wt == Qt::ToolTip || (wf & Qt::FramelessWindowHint))
                              ? PX_WIN_FLAG_FRAMELESS
                              : 0u;
        PxProtoMsg msg{};
        msg.magic = PX_PROTO_MAGIC;
        msg.type = PX_C2S_CREATE_WINDOW;
        msg.flags = rflags;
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
        { char buf[96]; std::snprintf(buf, sizeof(buf), "[qpillarix] win=%u rect=(%d,%d %dx%d)\n", m_winId, createdRect.x(), createdRect.y(), createdRect.width(), createdRect.height()); qpa_serial(buf); }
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
    if (m_surface && !m_fallbackFb) {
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
        msg.w = rect.width() > 0 ? rect.width() : 120;
        msg.h = rect.height() > 0 ? rect.height() : 80;
        m_integ->sendProtoMsg(msg);
    }
}

void QPillarixWindow::setVisible(bool visible) {
    QPlatformWindow::setVisible(visible);
    if (visible) {
        QWindowSystemInterface::handleFocusWindowChanged(window(), Qt::ActiveWindowFocusReason);
        QWindowSystemInterface::handleExposeEvent(window(), QRect(0, 0, geometry().width(), geometry().height()));
    }
}

void QPillarixWindow::ensureSurface(int w, int h) {
    if (w <= 0) w = 100;
    if (h <= 0) h = 80;
    if (w > 4096) w = 4096;
    if (h > 4096) h = 4096;
    if (m_surface && m_surfW == w && m_surfH == h) return;

    if (!m_integ || m_integ->sockFd() < 0) {
        /* Never map physical framebuffer directly from unprivileged client */
        if (m_surface && m_mapLen == 0 && !m_fallbackFb) {
            delete[] m_surface;
            m_surface = nullptr;
        }
        m_surfW = w;
        m_surfH = h;
        m_surface = new uint32_t[static_cast<size_t>(w) * static_cast<size_t>(h)]();
        m_fallbackFb = false;
        m_mapLen = 0;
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
        msg.win_id = m_winId;
        msg.w = w;
        msg.h = h;
        msg.param = w * 4;
        m_integ->sendProtoMsg(msg, m_memfd);
    }
}

void QPillarixWindow::commitSurface(const QRect& dirty) {
    if (m_fallbackFb) {
        PillarixSys::fbFlushRect(static_cast<uint32_t>(dirty.x()), static_cast<uint32_t>(dirty.y()),
                                 static_cast<uint32_t>(dirty.width()), static_cast<uint32_t>(dirty.height()));
    } else if (m_integ && m_integ->sockFd() >= 0) {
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
        m_image = QImage(reinterpret_cast<uchar*>(pw->surfacePtr()),
                         pw->surfaceWidth(), pw->surfaceHeight(),
                         pw->surfaceWidth() * 4, QImage::Format_RGB32);
    }
}

void QPillarixBackingStore::flush(QWindow* window, const QRegion& region, const QPoint&) {
    auto* pw = static_cast<QPillarixWindow*>(window->handle());
    if (!pw || !pw->surfacePtr()) return;

    QRect br = region.boundingRect();
    if (br.isEmpty()) br = QRect(0, 0, pw->surfaceWidth(), pw->surfaceHeight());
    pw->commitSurface(br);
}

/* QPillarixIntegration */

QPillarixIntegration::QPillarixIntegration() {
    m_sockFd = connectToCompositor();
    int sw = 1920, sh = 1080;
    PillarixSys::screenInfo(sw, sh);
    m_screen = new QPillarixScreen(sw, sh);
    m_fontDb = new QFreeTypeFontDatabase();
    m_clipboard = new QPillarixClipboard(this);
}

QPillarixIntegration::~QPillarixIntegration() {
    delete m_notifier;
    if (m_sockFd >= 0) {
        ::close(m_sockFd);
        m_sockFd = -1;
    }
    delete m_clipboard;
    delete m_fontDb;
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

void QPillarixIntegration::waitForCreated(uint32_t winId, QRect& outRect) const {
    if (m_sockFd < 0) return;
    for (int tries = 0; tries < 200; ++tries) {
        PxProtoMsg msg{};
        iovec iov{ &msg, sizeof(msg) };
        msghdr hdr{};
        hdr.msg_iov = &iov;
        hdr.msg_iovlen = 1;
        ssize_t r = ::recvmsg(m_sockFd, &hdr, MSG_DONTWAIT);
        if (r == static_cast<ssize_t>(sizeof(msg)) && msg.magic == PX_PROTO_MAGIC) {
            if (msg.type == PX_S2C_CREATED && msg.win_id == winId) {
                outRect = QRect(msg.x, msg.y, msg.w, msg.h);
                m_themeId = static_cast<uint32_t>(msg.param);
                return;
            }
            dispatchServerMsg(msg);
            continue;
        }
        if (r < 0 && errno != EAGAIN) { char b[64]; std::snprintf(b, sizeof(b), "[qpillarix] waitForCreated err=%d\n", errno); qpa_serial(b); return; }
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

    QPillarixWindow* pw = findWindowById(msg.win_id);
    if (!pw || !pw->window()) return;
    QWindow* qwin = pw->window();

    if (msg.type == PX_S2C_CLOSE) {
        QWindowSystemInterface::handleCloseEvent(qwin);
        if (pw->isPrimary()) {
            QCoreApplication::quit();
            _exit(0);
        }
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
        }
    } else if (msg.type == PX_S2C_MOUSE) {
        uint8_t evType = static_cast<uint8_t>(msg.flags);
        QPointF pos(msg.x, msg.y);
        QPointF gpos(pw->geometry().x() + msg.x, pw->geometry().y() + msg.y);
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
            if (evType == 1) {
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
    for (;;) {
        PxProtoMsg msg{};
        iovec iov{ &msg, sizeof(msg) };
        msghdr hdr{};
        hdr.msg_iov = &iov;
        hdr.msg_iovlen = 1;
        ssize_t r = ::recvmsg(m_sockFd, &hdr, MSG_DONTWAIT);
        if (r == static_cast<ssize_t>(sizeof(msg)) && msg.magic == PX_PROTO_MAGIC) {
            dispatchServerMsg(msg);
            continue;
        }
        if (r == 0) {
            QCoreApplication::quit();
            return;
        }
        break;
    }
    QWindowSystemInterface::flushWindowSystemEvents();
    QCoreApplication::sendPostedEvents();
}

void QPillarixIntegration::handleScancode(QWindow* qwin, int sc) const {
    if (!qwin) return;

    if (sc == 0xE0) { m_e0 = true; return; }
    bool was_e0 = m_e0;
    m_e0 = false;

    if (sc == 0x2A || sc == 0x36) { m_shift = true; return; }
    if (sc == 0xAA || sc == 0xB6) { m_shift = false; return; }
    if (sc == 0x1D) { m_ctrl = true; return; }
    if (sc == 0x9D) { m_ctrl = false; return; }
    if (sc == 0x38) { m_alt = true; return; }
    if (sc == 0xB8) { m_alt = false; return; }
    if (sc == 0x3A) { m_caps = !m_caps; return; }

    bool release = (sc & 0x80) != 0;
    int code = sc & 0x7F;
    Qt::KeyboardModifiers mods = Qt::NoModifier;
    if (m_shift) mods |= Qt::ShiftModifier;
    if (m_ctrl)  mods |= Qt::ControlModifier;
    if (m_alt)   mods |= Qt::AltModifier;

    int key = 0;
    QString text;
    static const char norm[128] = {
        0, 0, '1','2','3','4','5','6','7','8','9','0','-','=', 0, '\t',
        'q','w','e','r','t','y','u','i','o','p','[',']', 0, 0,
        'a','s','d','f','g','h','j','k','l',';','\'','`', 0, '\\',
        'z','x','c','v','b','n','m',',','.','/', 0, '*', 0, ' '
    };
    static const char shft[128] = {
        0, 0, '!','@','#','$','%','^','&','*','(',')','_','+', 0, '\t',
        'Q','W','E','R','T','Y','U','I','O','P','{','}', 0, 0,
        'A','S','D','F','G','H','J','K','L',':','"','~', 0, '|',
        'Z','X','C','V','B','N','M','<','>','?', 0, '*', 0, ' '
    };

    if (was_e0) {
        if (code == 0x4B) key = Qt::Key_Left;
        else if (code == 0x4D) key = Qt::Key_Right;
        else if (code == 0x48) key = Qt::Key_Up;
        else if (code == 0x50) key = Qt::Key_Down;
        else if (code == 0x47) key = Qt::Key_Home;
        else if (code == 0x4F) key = Qt::Key_End;
        else if (code == 0x49) key = Qt::Key_PageUp;
        else if (code == 0x51) key = Qt::Key_PageDown;
        else if (code == 0x52) key = Qt::Key_Insert;
        else if (code == 0x53) key = Qt::Key_Delete;
        else if (code == 0x1C) { key = Qt::Key_Enter; text = "\r"; }
    } else if (code == 0x0E) key = Qt::Key_Backspace;
    else if (code == 0x1C) { key = Qt::Key_Return; text = "\r"; }
    else if (code == 0x01) key = Qt::Key_Escape;
    else if (code == 0x0F) { key = Qt::Key_Tab; text = "\t"; }
    else if (code >= 0x3B && code <= 0x44) key = Qt::Key_F1 + (code - 0x3B);
    else if (code == 0x57) key = Qt::Key_F11;
    else if (code == 0x58) key = Qt::Key_F12;
    else if (code < 128 && norm[code]) {
        bool upper = m_shift;
        if (m_caps && norm[code] >= 'a' && norm[code] <= 'z') upper = !upper;
        char ch = upper ? shft[code] : norm[code];
        key = static_cast<unsigned char>(std::toupper(static_cast<unsigned char>(norm[code])));
        text = QChar(ch);
    }
    if (key != 0) {
        QWindowSystemInterface::handleKeyEvent(qwin, release ? QEvent::KeyRelease : QEvent::KeyPress,
                                               key, mods, release ? QString() : text);
    }
}

/* Фабрика плагинов */

QPlatformIntegration* QPillarixIntegrationPlugin::create(const QString& system, const QStringList&) {
    if (system.compare(QLatin1String("pillarix"), Qt::CaseInsensitive) == 0) {
        return new QPillarixIntegration();
    }
    return nullptr;
}
