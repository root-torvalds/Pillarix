#pragma once

#include <qpa/qplatformbackingstore.h>
#include <qpa/qplatformclipboard.h>
#include <qpa/qplatformintegration.h>
#include <qpa/qplatformintegrationplugin.h>
#include <qpa/qplatformscreen.h>
#include <qpa/qplatformwindow.h>

#include <QImage>
#include <QList>
#include <QMimeData>
#include <QTimer>
#include <cstdint>

extern "C" {
#include "../de/de_ipc.h"
}

class QPlatformFontDatabase;
class QPillarixWindow;
class QPillarixIntegration;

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

class QPillarixClipboard : public QPlatformClipboard {
public:
    explicit QPillarixClipboard(DeWmRegistry* reg);
    ~QPillarixClipboard() override;

    QMimeData* mimeData(QClipboard::Mode mode = QClipboard::Clipboard) override;
    void setMimeData(QMimeData* data, QClipboard::Mode mode = QClipboard::Clipboard) override;
    bool supportsMode(QClipboard::Mode mode) const override;

private:
    DeWmRegistry* m_reg = nullptr;
    QMimeData* m_mime = nullptr;
    uint32_t m_lastSeq = 0;
};

class QPillarixWindow : public QPlatformWindow {
public:
    QPillarixWindow(QWindow* window, DeWindowIpc* ipc, bool isPrimary, const QPillarixIntegration* integ);
    ~QPillarixWindow() override;

    void setGeometry(const QRect& rect) override;
    void setVisible(bool visible) override;
    void propagateSizeHints() override {}
    void raise() override {}
    void lower() override {}
    bool setKeyboardGrabEnabled(bool) override { return true; }
    bool setMouseGrabEnabled(bool) override { return true; }
    WId winId() const override { return reinterpret_cast<WId>(this); }

    void ensureSurface(int w, int h);
    uint32_t* surfacePtr() const { return m_surface; }
    int surfaceWidth() const { return m_surfW; }
    int surfaceHeight() const { return m_surfH; }
    DeWindowIpc* ipc() const { return m_ipc; }
    bool isFallbackFb() const { return m_fallbackFb; }
    bool isPrimary() const { return m_isPrimary; }

private:
    const QPillarixIntegration* m_integ = nullptr;
    DeWindowIpc* m_ipc = nullptr;
    uint32_t* m_surface = nullptr;
    int m_surfShmId = -1;
    int m_surfW = 0;
    int m_surfH = 0;
    bool m_fallbackFb = false;
    bool m_isPrimary = false;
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
    QPlatformClipboard* clipboard() const override;

    void unregisterWindow(QPillarixWindow* win) const;

private:
    void pollIpcEvents();
    void handleScancode(QWindow* qwin, int sc);

    QPillarixScreen* m_screen = nullptr;
    QPlatformFontDatabase* m_fontDb = nullptr;
    QPillarixClipboard* m_clipboard = nullptr;
    DeWmRegistry* m_reg = nullptr;
    mutable DeWindowIpc* m_initialIpc = nullptr;
    mutable QList<QPillarixWindow*> m_windows;
    QTimer* m_pollTimer = nullptr;

    bool m_shift = false;
    bool m_ctrl = false;
    bool m_alt = false;
    bool m_caps = false;
    bool m_e0 = false;
};

class QPillarixIntegrationPlugin : public QPlatformIntegrationPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID QPlatformIntegrationFactoryInterface_iid FILE "pillarix.json")
public:
    QPlatformIntegration* create(const QString& system, const QStringList& paramList) override;
};
