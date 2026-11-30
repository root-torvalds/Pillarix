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
#include <QSocketNotifier>
#include <cstdint>

extern "C" {
#include "../de/de_proto.h"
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
    void propagateSizeHints() override {}
    void raise() override {}
    void lower() override {}
    bool setKeyboardGrabEnabled(bool) override { return true; }
    bool setMouseGrabEnabled(bool) override { return true; }
    WId winId() const override { return static_cast<WId>(m_winId); }

    void ensureSurface(int w, int h);
    void commitSurface(const QRect& dirty);

    uint32_t protoWinId() const { return m_winId; }
    uint32_t* surfacePtr() const { return m_surface; }
    int surfaceWidth() const { return m_surfW; }
    int surfaceHeight() const { return m_surfH; }
    bool isFallbackFb() const { return m_fallbackFb; }
    bool isPrimary() const { return m_isPrimary; }

private:
    QPillarixIntegration* m_integ = nullptr;
    uint32_t m_winId = 0;
    int m_memfd = -1;
    uint64_t m_mapLen = 0;
    uint32_t* m_surface = nullptr;
    int m_surfW = 0;
    int m_surfH = 0;
    bool m_fallbackFb = false;
    bool m_isPrimary = false;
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
    int sockFd() const { return m_sockFd; }
    bool sendProtoMsg(const PxProtoMsg& msg, int passFd = -1) const;
    void waitForCreated(uint32_t winId, QRect& outRect) const;
    uint32_t currentTheme() const { return m_themeId; }

private:
    void onSocketReadable();
    void dispatchServerMsg(const PxProtoMsg& msg) const;
    QPillarixWindow* findWindowById(uint32_t winId) const;
    void handleScancode(QWindow* qwin, int sc) const;

    QPillarixScreen* m_screen = nullptr;
    QPlatformFontDatabase* m_fontDb = nullptr;
    QPillarixClipboard* m_clipboard = nullptr;
    int m_sockFd = -1;
    QSocketNotifier* m_notifier = nullptr;
    mutable uint32_t m_nextWinId = 1;
    mutable uint32_t m_themeId = 0;
    mutable QList<QPillarixWindow*> m_windows;

    mutable bool m_shift = false;
    mutable bool m_ctrl = false;
    mutable bool m_alt = false;
    mutable bool m_caps = false;
    mutable bool m_e0 = false;
};

class QPillarixIntegrationPlugin : public QPlatformIntegrationPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID QPlatformIntegrationFactoryInterface_iid FILE "pillarix.json")
public:
    QPlatformIntegration* create(const QString& system, const QStringList& paramList) override;
};
