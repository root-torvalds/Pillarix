#pragma once

#include <qpa/qplatformbackingstore.h>
#include <qpa/qplatformintegration.h>
#include <qpa/qplatformintegrationplugin.h>
#include <qpa/qplatformscreen.h>
#include <qpa/qplatformwindow.h>

#include <QImage>
#include <QTimer>
#include <cstdint>

extern "C" {
#include "../de/de_ipc.h"
}

class QPlatformFontDatabase;
class QPillarixWindow;

class QPillarixScreen : public QPlatformScreen {
public:
    QPillarixScreen(int w, int h);
    QRect geometry() const override { return QRect(0, 0, m_w, m_h); }
    int depth() const override { return 32; }
    QImage::Format format() const override { return QImage::Format_RGB32; }
    QDpi logicalDpi() const override { return QDpi(96, 96); }
    void setSize(int w, int h) { m_w = w; m_h = h; }

private:
    int m_w;
    int m_h;
};

class QPillarixWindow : public QPlatformWindow {
public:
    QPillarixWindow(QWindow* window, DeWindowIpc* ipc);
    ~QPillarixWindow() override;

    void setGeometry(const QRect& rect) override;
    void setVisible(bool visible) override;
    void propagateSizeHints() override {}
    WId winId() const override { return reinterpret_cast<WId>(this); }

    void ensureSurface(int w, int h);
    uint32_t* surfacePtr() const { return m_surface; }
    int surfaceWidth() const { return m_surfW; }
    int surfaceHeight() const { return m_surfH; }
    DeWindowIpc* ipc() const { return m_ipc; }
    bool isFallbackFb() const { return m_fallbackFb; }

private:
    DeWindowIpc* m_ipc = nullptr;
    uint32_t* m_surface = nullptr;
    int m_surfShmId = -1;
    int m_surfW = 0;
    int m_surfH = 0;
    bool m_fallbackFb = false;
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
    QPillarixIntegration();
    ~QPillarixIntegration() override;

    void initialize() override;
    bool hasCapability(QPlatformIntegration::Capability cap) const override;
    QPlatformWindow* createPlatformWindow(QWindow* window) const override;
    QPlatformBackingStore* createPlatformBackingStore(QWindow* window) const override;
    QAbstractEventDispatcher* createEventDispatcher() const override;
    QPlatformFontDatabase* fontDatabase() const override;

    void registerWindow(QPillarixWindow* win) const { m_primaryWin = win; }

private:
    void pollIpcEvents();
    void handleScancode(int sc);

    QPillarixScreen* m_screen = nullptr;
    QPlatformFontDatabase* m_fontDb = nullptr;
    DeWindowIpc* m_ipc = nullptr;
    mutable QPillarixWindow* m_primaryWin = nullptr;
    QTimer* m_pollTimer = nullptr;

    uint32_t m_lastMouseSeq = 0;
    uint32_t m_lastMouseButtons = 0;
    uint32_t m_lastKeySeq = 0;
    bool m_shift = false;
    bool m_ctrl = false;
    bool m_alt = false;
    bool m_e0 = false;
};

class QPillarixIntegrationPlugin : public QPlatformIntegrationPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID QPlatformIntegrationFactoryInterface_iid FILE "pillarix.json")
public:
    QPlatformIntegration* create(const QString& system, const QStringList& paramList) override;
};
