#pragma once

#include <qpa/qplatformbackingstore.h>
#include <qpa/qplatformclipboard.h>
#include <qpa/qplatformcursor.h>
#include <qpa/qplatformintegration.h>
#include <qpa/qplatformintegrationplugin.h>
#include <qpa/qplatformscreen.h>
#include <qpa/qplatformtheme.h>
#include <qpa/qplatformwindow.h>

#include <QImage>
#include <QList>
#include <QMimeData>
#include <QPalette>
#include <QSocketNotifier>
#include <cstdint>
#include <functional>

extern "C" {
#include "../proto/px_proto.h"
}
#include "../proto/px_keymap.h"

class QPlatformFontDatabase;
class QPillarixWindow;
class QPillarixIntegration;

class QPillarixCursor : public QPlatformCursor {
public:
    explicit QPillarixCursor(QPillarixIntegration* integ);
    void changeCursor(QCursor* windowCursor, QWindow* window) override;

private:
    QPillarixIntegration* m_integ = nullptr;
    int m_lastShape = -1;
};

class QPillarixTheme : public QPlatformTheme {
public:
    QPillarixTheme();
    const QPalette* palette(Palette type = SystemPalette) const override;
    QVariant themeHint(ThemeHint hint) const override;

private:
    QPalette m_palette;
};

class QPillarixScreen : public QPlatformScreen {
public:
    QPillarixScreen(int w, int h);
    QRect geometry() const override { return QRect(0, 0, m_w, m_h); }
    QRect availableGeometry() const override { return QRect(0, 0, m_w, qMax(100, m_h - m_panelH)); }
    int depth() const override { return 32; }
    QImage::Format format() const override { return QImage::Format_RGB32; }
    QDpi logicalDpi() const override { return QDpi(96, 96); }
    QPlatformCursor* cursor() const override { return m_cursor; }
    void setSize(int w, int h) { m_w = w; m_h = h; }
    void setPanelHeight(int h) { m_panelH = h; }
    void setCursor(QPlatformCursor* c) { m_cursor = c; }

private:
    int m_w;
    int m_h;
    int m_panelH = 44;
    QPlatformCursor* m_cursor = nullptr;
};

class QPillarixClipboard : public QPlatformClipboard {
public:
    explicit QPillarixClipboard(QPillarixIntegration* integ);
    ~QPillarixClipboard() override;

    QMimeData* mimeData(QClipboard::Mode mode = QClipboard::Clipboard) override;
    void setMimeData(QMimeData* data, QClipboard::Mode mode = QClipboard::Clipboard) override;
    bool supportsMode(QClipboard::Mode mode) const override;
    void updateFromServer(const QString& text);

private:
    QPillarixIntegration* m_integ = nullptr;
    QMimeData* m_mime = nullptr;
};

class QPillarixWindow : public QPlatformWindow {
public:
    QPillarixWindow(QWindow* window, uint32_t winId, QPillarixIntegration* integ);
    ~QPillarixWindow() override;

    void setGeometry(const QRect& rect) override;
    void setGeometryFromWm(const QRect& rect);
    void setVisible(bool visible) override;
    void setWindowTitle(const QString& title) override;
    void setWindowState(Qt::WindowStates state) override;
    void propagateSizeHints() override {}
    void raise() override;
    void lower() override;
    bool setKeyboardGrabEnabled(bool) override { return true; }
    bool setMouseGrabEnabled(bool) override { return true; }
    WId winId() const override { return static_cast<WId>(m_winId); }

    void ensureSurface(int w, int h);
    void commitSurface(const QRect& dirty);

    uint32_t protoWinId() const { return m_winId; }
    uint32_t roleFlags() const { return m_roleFlags; }
    bool hasAlpha() const { return m_hasAlpha; }
    uint32_t* surfacePtr() const { return m_surface; }
    int surfaceWidth() const { return m_surfW; }
    int surfaceHeight() const { return m_surfH; }

private:
    QPillarixIntegration* m_integ = nullptr;
    uint32_t m_winId = 0;
    uint32_t m_roleFlags = 0;
    bool m_hasAlpha = false;
    int m_memfd = -1;
    uint64_t m_mapLen = 0;
    uint32_t* m_surface = nullptr;
    int m_surfW = 0;
    int m_surfH = 0;
    bool m_syncingFromWm = false;
};

class QPillarixBackingStore : public QPlatformBackingStore {
public:
    explicit QPillarixBackingStore(QWindow* window);
    QPaintDevice* paintDevice() override;
    void flush(QWindow* window, const QRegion& region, const QPoint& offset) override;
    void resize(const QSize& size, const QRegion& staticContents) override;

private:
    QImage m_image;
};

class QPillarixIntegration : public QPlatformIntegration {
public:
    using ShellEventHandler = std::function<void(const PxProtoMsg&)>;

    QPillarixIntegration();
    ~QPillarixIntegration() override;

    static QPillarixIntegration* instance();

    void initialize() override;
    bool hasCapability(QPlatformIntegration::Capability cap) const override;
    QPlatformWindow* createPlatformWindow(QWindow* window) const override;
    QPlatformBackingStore* createPlatformBackingStore(QWindow* window) const override;
    QAbstractEventDispatcher* createEventDispatcher() const override;
    QPlatformFontDatabase* fontDatabase() const override;
    QPlatformClipboard* clipboard() const override;
    QStringList themeNames() const override;
    QPlatformTheme* createPlatformTheme(const QString& name) const override;

    void unregisterWindow(QPillarixWindow* win) const;
    int sockFd() const { return m_sockFd; }
    bool sendProtoMsg(const PxProtoMsg& msg, int passFd = -1) const;
    void waitForCreated(uint32_t winId, QRect& outRect) const;
    uint32_t currentTheme() const { return m_themeId; }

    void setShellEventHandler(ShellEventHandler handler);
    bool waitForShellAck(const QString& token, bool& outAuthenticated);
    void setNextWindowFlags(uint32_t flags) const { m_nextWinFlags = flags; }
    uint32_t consumeNextWindowFlags() const { uint32_t f = m_nextWinFlags; m_nextWinFlags = 0; return f; }
    QSize primaryScreenSize() const { return m_screen ? m_screen->geometry().size() : QSize(1920, 1080); }

private:
    void onSocketReadable();
    bool readNextMsg(PxProtoMsg& outMsg) const;
    void dispatchServerMsg(const PxProtoMsg& msg) const;
    QPillarixWindow* findWindowById(uint32_t winId) const;
    void handleScancode(QWindow* qwin, int sc) const;

    QPillarixScreen* m_screen = nullptr;
    QPillarixCursor* m_cursor = nullptr;
    QPlatformFontDatabase* m_fontDb = nullptr;
    QPillarixClipboard* m_clipboard = nullptr;
    int m_sockFd = -1;
    QSocketNotifier* m_notifier = nullptr;
    mutable uint32_t m_nextWinId = 1;
    mutable uint32_t m_nextWinFlags = 0;
    mutable uint32_t m_themeId = 0;
    mutable QList<QPillarixWindow*> m_windows;
    mutable QWindow* m_hoveredWindow = nullptr;
    mutable PxKeymapDecoder m_keymap;
    mutable uint8_t m_rxBuf[sizeof(PxProtoMsg)]{};
    mutable size_t m_rxLen = 0;
    ShellEventHandler m_shellHandler;
};

class QPillarixIntegrationPlugin : public QPlatformIntegrationPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID QPlatformIntegrationFactoryInterface_iid FILE "pillarix.json")
public:
    QPlatformIntegration* create(const QString& system, const QStringList& paramList) override;
};
