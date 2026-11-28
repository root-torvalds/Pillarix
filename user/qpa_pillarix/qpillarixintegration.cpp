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

static DeWindowIpc* findDeIpc() {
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
    // Авто-регистрация окна в композиторе de_wm через поиск DeWmRegistry в SHM
    for (int regId = 0; regId < 64; ++regId) {
        auto* reg = static_cast<DeWmRegistry*>(PillarixSys::shmMap(regId));
        if (reg && reg->magic == DE_WM_REG_MAGIC) {
            uint32_t seq = reg->req_seq + 1;
            reg->req_w = 600;
            reg->req_h = 380;
            reg->req_pid = static_cast<int32_t>(::getpid());
            std::snprintf(reg->req_title, sizeof(reg->req_title), "%s",
                          QCoreApplication::applicationName().isEmpty()
                              ? "Qt 6 Application"
                              : QCoreApplication::applicationName().toUtf8().constData());
            __sync_synchronize();
            reg->req_seq = seq;
            for (int t = 0; t < 200 && reg->ack_seq != seq; ++t) {
                ::usleep(5000);
            }
            if (reg->ack_seq == seq && reg->resp_shm_id >= 0) {
                auto* p = static_cast<DeWindowIpc*>(PillarixSys::shmMap(reg->resp_shm_id));
                if (p && p->magic == DE_IPC_MAGIC) return p;
            }
            break;
        }
    }
    return nullptr;
}

/* ======================== QPillarixScreen ======================== */

QPillarixScreen::QPillarixScreen(int w, int h) : m_w(w), m_h(h) {}

/* ======================== QPillarixWindow ======================== */

QPillarixWindow::QPillarixWindow(QWindow* window, DeWindowIpc* ipc)
    : QPlatformWindow(window), m_ipc(ipc) {
    int w = window->width() > 0 ? window->width() : 800;
    int h = window->height() > 0 ? window->height() : 600;
    if (m_ipc && m_ipc->win_w > 0 && m_ipc->win_h > 0) {
        w = m_ipc->win_w;
        h = m_ipc->win_h;
    }
    setGeometry(QRect(0, 0, w, h));
    ensureSurface(w, h);
}

QPillarixWindow::~QPillarixWindow() = default;

void QPillarixWindow::setGeometry(const QRect& rect) {
    QPlatformWindow::setGeometry(rect);
    ensureSurface(rect.width(), rect.height());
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
    if (m_surface && m_surfW == w && m_surfH == h) return;

    if (!m_ipc) {
        m_surface = PillarixSys::mapFramebuffer();
        if (m_surface) {
            m_surfW = 1920;
            m_surfH = 1080;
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
        int id = PillarixSys::shmAlloc(16ULL * 1024ULL * 1024ULL);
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
    int w = size.width() > 0 ? size.width() : 800;
    int h = size.height() > 0 ? size.height() : 600;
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
    m_ipc = findDeIpc();
    int w = (m_ipc && m_ipc->win_w > 0) ? m_ipc->win_w : 1920;
    int h = (m_ipc && m_ipc->win_h > 0) ? m_ipc->win_h : 1080;
    m_screen = new QPillarixScreen(w, h);
    m_fontDb = new QFreeTypeFontDatabase();
}

QPillarixIntegration::~QPillarixIntegration() {
    delete m_pollTimer;
    delete m_fontDb;
}

void QPillarixIntegration::initialize() {
    QWindowSystemInterface::handleScreenAdded(m_screen);

    if (m_ipc) {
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
    auto* w = new QPillarixWindow(window, m_ipc);
    registerWindow(w);
    return w;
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

void QPillarixIntegration::pollIpcEvents() {
    if (!m_ipc || !m_primaryWin || !m_primaryWin->window()) return;
    QWindow* qwin = m_primaryWin->window();

    if (m_ipc->close_req) {
        QWindowSystemInterface::handleCloseEvent(qwin);
        QCoreApplication::quit();
        _exit(0);
    }

    if (m_ipc->win_w > 0 && m_ipc->win_h > 0 &&
        (m_ipc->win_w != m_primaryWin->surfaceWidth() || m_ipc->win_h != m_primaryWin->surfaceHeight())) {
        QRect ng(0, 0, m_ipc->win_w, m_ipc->win_h);
        m_screen->setSize(m_ipc->win_w, m_ipc->win_h);
        m_primaryWin->setGeometry(ng);
        QWindowSystemInterface::handleGeometryChange(qwin, ng);
        QWindowSystemInterface::handleExposeEvent(qwin, ng);
    }

    while (m_ipc->ev_read_idx != m_ipc->ev_write_idx) {
        uint32_t ri = m_ipc->ev_read_idx & 63u;
        auto ev = m_ipc->ev_ring[ri];
        m_ipc->ev_read_idx++;

        if (ev.type == 1 || ev.type == 2 || ev.type == 3) {
            QPointF pos(ev.x, ev.y);
            Qt::MouseButtons btns = (ev.buttons & 1) ? Qt::LeftButton : Qt::NoButton;
            Qt::MouseButton changed = (ev.type == 1 || ev.type == 2) ? Qt::LeftButton : Qt::NoButton;
            QEvent::Type et = (ev.type == 1) ? QEvent::MouseButtonPress
                             : (ev.type == 2) ? QEvent::MouseButtonRelease
                             : QEvent::MouseMove;
            if (ev.type == 1) {
                QWindowSystemInterface::handleFocusWindowChanged(qwin, Qt::ActiveWindowFocusReason);
            }
            QWindowSystemInterface::handleMouseEvent(qwin, pos, pos, btns, changed, et);
        } else if (ev.type == 4) {
            handleScancode(ev.scancode);
        }
    }
    QWindowSystemInterface::flushWindowSystemEvents();
    QCoreApplication::sendPostedEvents();
}

void QPillarixIntegration::handleScancode(int sc) {
    if (!m_primaryWin || !m_primaryWin->window()) return;
    QWindow* qwin = m_primaryWin->window();

    if (sc == 0xE0) { m_e0 = true; return; }
    bool was_e0 = m_e0;
    m_e0 = false;

    if (sc == 0x2A || sc == 0x36) { m_shift = true; return; }
    if (sc == 0xAA || sc == 0xB6) { m_shift = false; return; }
    if (sc == 0x1D) { m_ctrl = true; return; }
    if (sc == 0x9D) { m_ctrl = false; return; }
    if (sc == 0x38) { m_alt = true; return; }
    if (sc == 0xB8) { m_alt = false; return; }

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
        else if (code == 0x53) key = Qt::Key_Delete;
    } else if (code == 0x0E) key = Qt::Key_Backspace;
    else if (code == 0x1C) { key = Qt::Key_Return; text = "\r"; }
    else if (code == 0x01) key = Qt::Key_Escape;
    else if (code == 0x0F) { key = Qt::Key_Tab; text = "\t"; }
    else if (code < 128 && norm[code]) {
        char ch = m_shift ? shft[code] : norm[code];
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
