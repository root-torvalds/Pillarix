#include "qpillarixintegration.h"
#include "pillarix_sys.h"

#include <QCoreApplication>
#include <QWindow>
#include <qpa/qwindowsysteminterface.h>
#include <QtGui/private/qfreetypefontdatabase_p.h>
#include <QtGui/private/qgenericunixeventdispatcher_p.h>

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>

__attribute__((constructor))
static void pillarix_force_qpa_env() {
    if (!std::getenv("QT_QPA_PLATFORM")) {
        qputenv("QT_QPA_PLATFORM", "pillarix");
    }
    if (!std::getenv("QT_QPA_FONTDIR")) {
        qputenv("QT_QPA_FONTDIR", "/system");
    }
}

static DeWmRegistry* findWmRegistry() {
    int fd = ::open(DE_WM_REG_PATH, O_RDONLY);
    if (fd >= 0) {
        char buf[16]{};
        ssize_t n = ::read(fd, buf, sizeof(buf) - 1);
        ::close(fd);
        if (n > 0) {
            int rid = de_atoi(buf);
            if (rid >= 0) {
                auto* reg = static_cast<DeWmRegistry*>(PillarixSys::shmMap(rid));
                if (reg && reg->magic == DE_WM_REG_MAGIC) return reg;
            }
        }
    }
    for (int regId = 0; regId < 64; ++regId) {
        auto* reg = static_cast<DeWmRegistry*>(PillarixSys::shmMap(regId));
        if (reg && reg->magic == DE_WM_REG_MAGIC) return reg;
    }
    return nullptr;
}

static DeWindowIpc* requestWindowFromRegistry(DeWmRegistry* reg, int w, int h, const char* title,
                                              uint32_t flags, int x, int y) {
    if (!reg) return nullptr;
    uint32_t seq = reg->req_seq + 1;
    reg->req_w = w > 0 ? w : 600;
    reg->req_h = h > 0 ? h : 380;
    reg->req_pid = (flags & DE_WIN_FLAG_FRAMELESS) ? -1 : static_cast<int32_t>(::getpid());
    reg->req_flags = flags;
    reg->req_x = x;
    reg->req_y = y;
    std::snprintf(reg->req_title, sizeof(reg->req_title), "%s",
                  (title && title[0]) ? title : "Qt 6 Application");
    __sync_synchronize();
    reg->req_seq = seq;
    for (int t = 0; t < 200 && reg->ack_seq != seq; ++t) {
        ::usleep(5000);
    }
    if (reg->ack_seq == seq && reg->resp_shm_id >= 0) {
        auto* p = static_cast<DeWindowIpc*>(PillarixSys::shmMap(reg->resp_shm_id));
        if (p && p->magic == DE_IPC_MAGIC) return p;
    }
    return nullptr;
}

static DeWindowIpc* findInitialDeIpc(DeWmRegistry* reg) {
    if (const char* envId = std::getenv("PILLARIX_SHM_ID")) {
        int id = de_atoi(envId);
        if (id >= 0) {
            auto* p = static_cast<DeWindowIpc*>(PillarixSys::shmMap(id));
            if (p && p->magic == DE_IPC_MAGIC) return p;
        }
    }
    const QStringList args = QCoreApplication::arguments();
    if (args.size() >= 2) {
        QByteArray ba = args.at(1).toLatin1();
        int id = de_atoi(ba.constData());
        if (id >= 0) {
            auto* p = static_cast<DeWindowIpc*>(PillarixSys::shmMap(id));
            if (p && p->magic == DE_IPC_MAGIC) return p;
        }
    }
    const QByteArray appName = QCoreApplication::applicationName().toUtf8();
    return requestWindowFromRegistry(reg, 600, 380,
                                     appName.isEmpty() ? "Qt 6 Application" : appName.constData(),
                                     0, -1, -1);
}

/* ======================== QPillarixScreen ======================== */

QPillarixScreen::QPillarixScreen(int w, int h) : m_w(w), m_h(h) {}

/* ======================== QPillarixClipboard ======================== */

QPillarixClipboard::QPillarixClipboard(DeWmRegistry* reg)
    : m_reg(reg), m_mime(new QMimeData()) {}

QPillarixClipboard::~QPillarixClipboard() {
    delete m_mime;
}

bool QPillarixClipboard::supportsMode(QClipboard::Mode mode) const {
    return mode == QClipboard::Clipboard;
}

QMimeData* QPillarixClipboard::mimeData(QClipboard::Mode mode) {
    if (mode != QClipboard::Clipboard) return nullptr;
    if (m_reg && m_reg->clip_seq != m_lastSeq) {
        m_lastSeq = m_reg->clip_seq;
        uint32_t len = m_reg->clip_len;
        if (len >= sizeof(m_reg->clip_text)) len = sizeof(m_reg->clip_text) - 1;
        m_mime->setText(QString::fromUtf8(m_reg->clip_text, static_cast<int>(len)));
    }
    return m_mime;
}

void QPillarixClipboard::setMimeData(QMimeData* data, QClipboard::Mode mode) {
    if (mode != QClipboard::Clipboard) return;
    if (m_mime != data) {
        delete m_mime;
        m_mime = data ? data : new QMimeData();
    }
    if (m_reg && m_mime->hasText()) {
        QByteArray utf8 = m_mime->text().toUtf8();
        uint32_t len = static_cast<uint32_t>(utf8.size());
        if (len >= sizeof(m_reg->clip_text)) len = sizeof(m_reg->clip_text) - 1;
        if (len > 0) std::memcpy(m_reg->clip_text, utf8.constData(), len);
        m_reg->clip_text[len] = '\0';
        m_reg->clip_len = len;
        __sync_synchronize();
        m_reg->clip_seq = m_reg->clip_seq + 1;
        m_lastSeq = m_reg->clip_seq;
    }
    emitChanged(mode);
}

/* ======================== QPillarixWindow ======================== */

QPillarixWindow::QPillarixWindow(QWindow* window, DeWindowIpc* ipc, bool isPrimary, const QPillarixIntegration* integ)
    : QPlatformWindow(window), m_integ(integ), m_ipc(ipc), m_isPrimary(isPrimary) {
    int x = window->x();
    int y = window->y();
    int w = window->width() > 0 ? window->width() : 640;
    int h = window->height() > 0 ? window->height() : 420;
    if (m_ipc && m_ipc->win_w > 0 && m_ipc->win_h > 0) {
        x = m_ipc->win_x;
        y = m_ipc->win_y;
        w = m_ipc->win_w;
        h = m_ipc->win_h;
    }
    QPlatformWindow::setGeometry(QRect(x, y, w, h));
    ensureSurface(w, h);
}

QPillarixWindow::~QPillarixWindow() {
    if (m_ipc && !m_isPrimary) {
        m_ipc->close_req = 2;
    }
    if (m_integ) {
        m_integ->unregisterWindow(this);
    }
}

void QPillarixWindow::setGeometry(const QRect& rect) {
    QPlatformWindow::setGeometry(rect);
    ensureSurface(rect.width(), rect.height());
    if (m_ipc && !m_isPrimary) {
        m_ipc->req_win_x = rect.x();
        m_ipc->req_win_y = rect.y();
        m_ipc->req_win_w = rect.width() > 0 ? rect.width() : 120;
        m_ipc->req_win_h = rect.height() > 0 ? rect.height() : 80;
        __sync_synchronize();
        m_ipc->geom_req_seq = m_ipc->geom_req_seq + 1;
    }
}

void QPillarixWindow::setVisible(bool visible) {
    QPlatformWindow::setVisible(visible);
    if (visible) {
        if (m_ipc && !m_isPrimary) {
            QRect r = geometry();
            m_ipc->req_win_x = r.x();
            m_ipc->req_win_y = r.y();
            m_ipc->req_win_w = r.width() > 64 ? r.width() : 180;
            m_ipc->req_win_h = r.height() > 32 ? r.height() : 120;
            __sync_synchronize();
            m_ipc->geom_req_seq = m_ipc->geom_req_seq + 1;
        }
        QWindowSystemInterface::handleFocusWindowChanged(window(), Qt::ActiveWindowFocusReason);
        QWindowSystemInterface::handleExposeEvent(window(), QRect(0, 0, geometry().width(), geometry().height()));
    }
}

void QPillarixWindow::ensureSurface(int w, int h) {
    if (w <= 0) w = 100;
    if (h <= 0) h = 80;
    if (m_surface && m_surfW == w && m_surfH == h) return;

    if (!m_ipc) {
        m_surface = PillarixSys::mapFramebuffer();
        if (m_surface) {
            int sw = 1920, sh = 1080;
            PillarixSys::screenInfo(sw, sh);
            m_surfW = sw;
            m_surfH = sh;
            m_fallbackFb = true;
        } else {
            m_surfW = w;
            m_surfH = h;
            m_surface = new uint32_t[static_cast<size_t>(w) * static_cast<size_t>(h)]();
            m_fallbackFb = false;
        }
        return;
    }

    uint64_t needed = static_cast<uint64_t>(w) * static_cast<uint64_t>(h) * 4ULL;
    if (needed > 16ULL * 1024ULL * 1024ULL) return;

    if (!m_surface || needed > static_cast<uint64_t>(m_surfW) * static_cast<uint64_t>(m_surfH) * 4ULL) {
        uint64_t allocSz = needed > (2ULL * 1024ULL * 1024ULL) ? needed : (2ULL * 1024ULL * 1024ULL);
        int id = PillarixSys::shmAlloc(allocSz);
        if (id < 0) id = PillarixSys::shmAlloc(needed);
        if (id >= 0) {
            void* ptr = PillarixSys::shmMap(id);
            if (ptr) {
                m_surfShmId = id;
                m_surface = static_cast<uint32_t*>(ptr);
            }
        }
    }
    m_surfW = w;
    m_surfH = h;
    if (m_surface && m_surfShmId >= 0) {
        m_ipc->surface_shm_id = m_surfShmId;
        m_ipc->surface_w = static_cast<uint32_t>(w);
        m_ipc->surface_h = static_cast<uint32_t>(h);
    }
}

/* ======================== QPillarixBackingStore ======================== */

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

    if (pw->isFallbackFb()) {
        PillarixSys::fbFlushRect(static_cast<uint32_t>(br.x()), static_cast<uint32_t>(br.y()),
                                 static_cast<uint32_t>(br.width()), static_cast<uint32_t>(br.height()));
    } else if (DeWindowIpc* ipc = pw->ipc()) {
        ipc->damage_x = br.x();
        ipc->damage_y = br.y();
        ipc->damage_w = br.width();
        ipc->damage_h = br.height();
        __sync_synchronize();
        ipc->frame_seq = ipc->frame_seq + 1;
    }
}

/* ======================== QPillarixIntegration ======================== */

QPillarixIntegration::QPillarixIntegration() {
    m_reg = findWmRegistry();
    m_initialIpc = findInitialDeIpc(m_reg);
    int sw = 1920, sh = 1080;
    PillarixSys::screenInfo(sw, sh);
    m_screen = new QPillarixScreen(sw, sh);
    m_fontDb = new QFreeTypeFontDatabase();
    m_clipboard = new QPillarixClipboard(m_reg);
}

QPillarixIntegration::~QPillarixIntegration() {
    delete m_pollTimer;
    delete m_clipboard;
    delete m_fontDb;
}

void QPillarixIntegration::initialize() {
    QWindowSystemInterface::handleScreenAdded(m_screen);

    if (m_initialIpc || m_reg) {
        m_pollTimer = new QTimer();
        m_pollTimer->setTimerType(Qt::PreciseTimer);
        QObject::connect(m_pollTimer, &QTimer::timeout, [this]() { pollIpcEvents(); });
        m_pollTimer->start(8);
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

QPlatformWindow* QPillarixIntegration::createPlatformWindow(QWindow* window) const {
    DeWindowIpc* ipc = nullptr;
    bool isPrimary = false;
    if (m_initialIpc) {
        ipc = m_initialIpc;
        m_initialIpc = nullptr;
        isPrimary = true;
    } else if (m_reg) {
        Qt::WindowFlags wf = window->flags();
        uint32_t rflags = ((wf & Qt::Popup) || (wf & Qt::ToolTip) || (wf & Qt::FramelessWindowHint))
                              ? DE_WIN_FLAG_FRAMELESS
                              : 0u;
        int rw = window->width() > 0 ? window->width() : 420;
        int rh = window->height() > 0 ? window->height() : 260;
        int rx = (rflags & DE_WIN_FLAG_FRAMELESS) ? window->x() : -1;
        int ry = (rflags & DE_WIN_FLAG_FRAMELESS) ? window->y() : -1;
        QByteArray title = window->title().toUtf8();
        ipc = requestWindowFromRegistry(m_reg, rw, rh,
                                        title.isEmpty() ? "Dialog" : title.constData(),
                                        rflags, rx, ry);
    }
    auto* w = new QPillarixWindow(window, ipc, isPrimary, this);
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

void QPillarixIntegration::pollIpcEvents() {
    const QList<QPillarixWindow*> snapshot = m_windows;
    for (QPillarixWindow* pw : snapshot) {
        if (!pw || !pw->ipc() || !pw->window()) continue;
        DeWindowIpc* ipc = pw->ipc();
        QWindow* qwin = pw->window();

        if (ipc->close_req == 1) {
            QWindowSystemInterface::handleCloseEvent(qwin);
            if (pw->isPrimary()) {
                QCoreApplication::quit();
                _exit(0);
            }
            continue;
        }

        if (ipc->win_w > 0 && ipc->win_h > 0 &&
            (ipc->win_w != pw->surfaceWidth() || ipc->win_h != pw->surfaceHeight() ||
             (pw->isPrimary() && (ipc->win_x != pw->geometry().x() || ipc->win_y != pw->geometry().y())))) {
            QRect ng(ipc->win_x, ipc->win_y, ipc->win_w, ipc->win_h);
            bool resized = (ipc->win_w != pw->surfaceWidth() || ipc->win_h != pw->surfaceHeight());
            if (pw->isPrimary()) {
                int sw = 1920, sh = 1080;
                PillarixSys::screenInfo(sw, sh);
                m_screen->setSize(sw, sh);
            }
            pw->setGeometry(ng);
            QWindowSystemInterface::handleGeometryChange(qwin, ng);
            if (resized) {
                QWindowSystemInterface::handleExposeEvent(qwin, QRect(0, 0, ipc->win_w, ipc->win_h));
            }
        }

        while (ipc->ev_read_idx != ipc->ev_write_idx) {
            uint32_t ri = ipc->ev_read_idx & 63u;
            auto ev = ipc->ev_ring[ri];
            ipc->ev_read_idx++;

            if (ev.type == 1 || ev.type == 2 || ev.type == 3) {
                QPointF pos(ev.x, ev.y);
                QPointF gpos(ipc->win_x + ev.x, ipc->win_y + ev.y);
                Qt::MouseButtons btns = toQtButtons(ev.buttons);
                Qt::MouseButton changed = (ev.type == 3) ? Qt::NoButton : toQtChangedButton(ev.scancode);
                if (ev.type != 3 && changed == Qt::NoButton) changed = Qt::LeftButton;
                QEvent::Type et = (ev.type == 1) ? QEvent::MouseButtonPress
                                 : (ev.type == 2) ? QEvent::MouseButtonRelease
                                 : QEvent::MouseMove;
                if (ev.type == 1) {
                    QWindowSystemInterface::handleFocusWindowChanged(qwin, Qt::ActiveWindowFocusReason);
                }
                QWindowSystemInterface::handleMouseEvent(qwin, pos, gpos, btns, changed, et);
            } else if (ev.type == 4) {
                handleScancode(qwin, ev.scancode);
            } else if (ev.type == 5) {
                QPointF pos(ev.x, ev.y);
                QPointF gpos(ipc->win_x + ev.x, ipc->win_y + ev.y);
                QWindowSystemInterface::handleWheelEvent(qwin, pos, gpos, QPoint(),
                                                         QPoint(0, -ev.scancode * 120));
            }
        }
    }
    QWindowSystemInterface::flushWindowSystemEvents();
    QCoreApplication::sendPostedEvents();
}

void QPillarixIntegration::handleScancode(QWindow* qwin, int sc) {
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

/* ======================== Plugin Factory ======================== */

QPlatformIntegration* QPillarixIntegrationPlugin::create(const QString& system, const QStringList&) {
    if (system.compare(QLatin1String("pillarix"), Qt::CaseInsensitive) == 0) {
        return new QPillarixIntegration();
    }
    return nullptr;
}
