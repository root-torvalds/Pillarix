#include "qpillarixfb.h"
#include "../qpa_pillarix/pillarix_sys.h"

#include <QMetaObject>
#include <QWindow>
#include <qpa/qwindowsysteminterface.h>
#include <QtGui/private/qfreetypefontdatabase_p.h>
#include <QtGui/private/qgenericunixeventdispatcher_p.h>

#include <cstdlib>

namespace {

static QPillarixFbIntegration* g_fbInstance = nullptr;

struct __attribute__((packed)) RawMouseEv {
    uint32_t type;    /* 1 вниз, 2 вверх, 3 движ, 5 колесо */
    uint32_t buttons;
    int32_t  x;
    int32_t  y;
    int32_t  wheel;
    uint32_t tick;
};

inline int pollMouseEv(RawMouseEv* ev) {
    return static_cast<int>(PillarixSys::syscall3(
        SYS_GET_MOUSE, reinterpret_cast<uint64_t>(ev), 4, 0));
}

inline int pollScancode() {
    return static_cast<int>(PillarixSys::syscall3(SYS_GET_SCANCODE, 0, 0, 0));
}

__attribute__((constructor))
static void pillarix_force_fb_qpa_env() {
    if (!std::getenv("QT_QPA_PLATFORM")) {
        qputenv("QT_QPA_PLATFORM", "pillarixfb");
    }
    if (!std::getenv("QT_QPA_FONTDIR")) {
        qputenv("QT_QPA_FONTDIR", "/system");
    }
}

} // namespace

/* QPillarixFbScreen */

QPillarixFbScreen::QPillarixFbScreen(int w, int h, uint32_t* fb)
    : m_w(w), m_h(h), m_fb(fb) {}

/* QPillarixFbWindow */

QPillarixFbWindow::QPillarixFbWindow(QWindow* window, QPillarixFbScreen* screen)
    : QPlatformWindow(window), m_screen(screen) {
    QRect g = m_screen ? m_screen->geometry() : QRect(0, 0, 1920, 1080);
    QPlatformWindow::setGeometry(g);
}

void QPillarixFbWindow::setGeometry(const QRect&) {
    QRect g = m_screen ? m_screen->geometry() : QRect(0, 0, 1920, 1080);
    QPlatformWindow::setGeometry(g);
}

void QPillarixFbWindow::setVisible(bool visible) {
    QPlatformWindow::setVisible(visible);
    if (visible && m_screen) {
        QWindowSystemInterface::handleFocusWindowChanged(window(), Qt::ActiveWindowFocusReason);
        QWindowSystemInterface::handleExposeEvent(window(), m_screen->geometry());
    }
}

/* QPillarixFbBackingStore */

QPillarixFbBackingStore::QPillarixFbBackingStore(QWindow* window, QPillarixFbScreen* screen)
    : QPlatformBackingStore(window), m_screen(screen) {
    resize(window->size(), QRegion());
}

QPaintDevice* QPillarixFbBackingStore::paintDevice() {
    return &m_image;
}

void QPillarixFbBackingStore::resize(const QSize&, const QRegion&) {
    if (m_screen && m_screen->fb()) {
        m_image = QImage(reinterpret_cast<uchar*>(m_screen->fb()),
                         m_screen->width(),
                         m_screen->height(),
                         m_screen->width() * 4,
                         QImage::Format_RGB32);
    } else {
        int w = m_screen ? m_screen->width() : 1920;
        int h = m_screen ? m_screen->height() : 1080;
        m_image = QImage(w, h, QImage::Format_RGB32);
        m_image.fill(Qt::black);
    }
}

void QPillarixFbBackingStore::flush(QWindow*, const QRegion& region, const QPoint&) {
    if (!m_screen || !m_screen->fb()) return;
    QRect bounds = m_screen->geometry();
    QRect dirty = region.boundingRect().intersected(bounds);
    if (dirty.isEmpty()) dirty = bounds;
    PillarixSys::fbFlushRect(
        static_cast<uint32_t>(dirty.x()),
        static_cast<uint32_t>(dirty.y()),
        static_cast<uint32_t>(dirty.width()),
        static_cast<uint32_t>(dirty.height()));
}

/* QPillarixFbIntegration */

QPillarixFbIntegration::QPillarixFbIntegration() {
    g_fbInstance = this;
    int sw = 1920, sh = 1080;
    PillarixSys::screenInfo(sw, sh);
    uint32_t* fb = PillarixSys::mapFramebuffer();
    m_screen = new QPillarixFbScreen(sw, sh, fb);
    m_fontDb = new QFreeTypeFontDatabase();
}

QPillarixFbIntegration::~QPillarixFbIntegration() {
    if (g_fbInstance == this) g_fbInstance = nullptr;
    m_inputRunning.store(false, std::memory_order_release);
    if (m_inputThread.joinable()) {
        m_inputThread.join();
    }
    delete m_inputProxy;
    delete m_fontDb;
}

QPillarixFbIntegration* QPillarixFbIntegration::instance() {
    return g_fbInstance;
}

void QPillarixFbIntegration::initialize() {
    QWindowSystemInterface::handleScreenAdded(m_screen);
    PillarixSys::setPriority(-1, 0); /* PRIO_INTERACTIVE для композитора/QPA */

    m_inputProxy = new QObject();
    m_inputRunning.store(true, std::memory_order_release);
    m_inputThread = std::thread([this]() {
        while (m_inputRunning.load(std::memory_order_acquire)) {
            int ready = PillarixSys::waitInput(250);
            if (!m_inputRunning.load(std::memory_order_acquire)) break;
            if (ready > 0 && m_inputProxy) {
                QMetaObject::invokeMethod(m_inputProxy, [this]() {
                    pollInput();
                }, Qt::QueuedConnection);
            }
        }
    });
}

bool QPillarixFbIntegration::hasCapability(QPlatformIntegration::Capability cap) const {
    return cap == ThreadedPixmaps;
}

QPlatformWindow* QPillarixFbIntegration::createPlatformWindow(QWindow* window) const {
    m_rootWindow = window;
    return new QPillarixFbWindow(window, m_screen);
}

QPlatformBackingStore* QPillarixFbIntegration::createPlatformBackingStore(QWindow* window) const {
    return new QPillarixFbBackingStore(window, m_screen);
}

QAbstractEventDispatcher* QPillarixFbIntegration::createEventDispatcher() const {
    return createUnixEventDispatcher();
}

QPlatformFontDatabase* QPillarixFbIntegration::fontDatabase() const {
    return m_fontDb;
}

void QPillarixFbIntegration::pollInput() {
    RawMouseEv ev{};
    while (pollMouseEv(&ev) > 0) {
        if (m_rawMouse) {
            m_rawMouse(ev.type, ev.buttons,
                       (ev.type == 5) ? 0u : static_cast<uint32_t>(ev.wheel),
                       ev.x, ev.y,
                       (ev.type == 5) ? ev.wheel : 0);
        }
    }

    int sc = 0;
    while ((sc = pollScancode()) > 0) {
        if (m_rawKey && m_rawKey(sc)) {
            continue;
        }
        if (m_rootWindow) {
            PxKeyEventDecoded dec = m_keymap.decode(sc);
            if (dec.emitEvent) {
                QWindowSystemInterface::handleKeyEvent(
                    m_rootWindow,
                    dec.release ? QEvent::KeyRelease : QEvent::KeyPress,
                    dec.key,
                    dec.mods,
                    dec.text);
            }
        }
    }
}

/* Фабрика плагина */

QPlatformIntegration* QPillarixFbIntegrationPlugin::create(const QString& system, const QStringList&) {
    if (system.compare(QLatin1String("pillarixfb"), Qt::CaseInsensitive) == 0) {
        return new QPillarixFbIntegration();
    }
    return nullptr;
}
