#pragma once

#include <qpa/qplatformbackingstore.h>
#include <qpa/qplatformintegration.h>
#include <qpa/qplatformintegrationplugin.h>
#include <qpa/qplatformscreen.h>
#include <qpa/qplatformwindow.h>

#include <QImage>
#include <QObject>
#include <atomic>
#include <cstdint>
#include <functional>
#include <thread>

#include "../proto/px_keymap.h"

class QPlatformFontDatabase;
class QPillarixFbIntegration;

class QPillarixFbScreen : public QPlatformScreen {
public:
    QPillarixFbScreen(int w, int h, uint32_t* fb);
    QRect geometry() const override { return QRect(0, 0, m_w, m_h); }
    int depth() const override { return 32; }
    QImage::Format format() const override { return QImage::Format_RGB32; }
    QDpi logicalDpi() const override { return QDpi(96, 96); }
    uint32_t* fb() const { return m_fb; }
    int width() const { return m_w; }
    int height() const { return m_h; }

private:
    int m_w = 1920;
    int m_h = 1080;
    uint32_t* m_fb = nullptr;
};

class QPillarixFbWindow : public QPlatformWindow {
public:
    QPillarixFbWindow(QWindow* window, QPillarixFbScreen* screen);
    void setGeometry(const QRect& rect) override;
    void setVisible(bool visible) override;
    WId winId() const override { return 1; }

private:
    QPillarixFbScreen* m_screen = nullptr;
};

class QPillarixFbBackingStore : public QPlatformBackingStore {
public:
    QPillarixFbBackingStore(QWindow* window, QPillarixFbScreen* screen);
    QPaintDevice* paintDevice() override;
    void flush(QWindow* window, const QRegion& region, const QPoint& offset) override;
    void resize(const QSize& size, const QRegion& staticContents) override;

private:
    QPillarixFbScreen* m_screen = nullptr;
    QImage m_image;
};

class QPillarixFbIntegration : public QPlatformIntegration {
public:
    /* Сырой обработчик сканкодов для композитора (возвращает true, если событие перехвачено). */
    using RawScancodeHandler = std::function<bool(int)>;
    /* Сырой обработчик событий мыши для композитора: (type, btns, changedBtnMask, x, y, wheel). */
    using RawMouseHandler = std::function<void(uint32_t, uint32_t, uint32_t, int32_t, int32_t, int32_t)>;

    QPillarixFbIntegration();
    ~QPillarixFbIntegration() override;

    static QPillarixFbIntegration* instance();

    void initialize() override;
    bool hasCapability(QPlatformIntegration::Capability cap) const override;
    QPlatformWindow* createPlatformWindow(QWindow* window) const override;
    QPlatformBackingStore* createPlatformBackingStore(QWindow* window) const override;
    QAbstractEventDispatcher* createEventDispatcher() const override;
    QPlatformFontDatabase* fontDatabase() const override;

    void setRawScancodeHandler(RawScancodeHandler h) { m_rawKey = std::move(h); }
    void setRawMouseHandler(RawMouseHandler h) { m_rawMouse = std::move(h); }
    void registerRootWindow(QWindow* w) const { m_rootWindow = w; }
    QPillarixFbScreen* screen() const { return m_screen; }

private:
    void pollInput();

    QPillarixFbScreen* m_screen = nullptr;
    QPlatformFontDatabase* m_fontDb = nullptr;
    QObject* m_inputProxy = nullptr;
    std::atomic<bool> m_inputRunning{false};
    std::thread m_inputThread;
    mutable QWindow* m_rootWindow = nullptr;
    PxKeymapDecoder m_keymap;
    RawScancodeHandler m_rawKey;
    RawMouseHandler m_rawMouse;
};

class QPillarixFbIntegrationPlugin : public QPlatformIntegrationPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID QPlatformIntegrationFactoryInterface_iid FILE "pillarixfb.json")
public:
    QPlatformIntegration* create(const QString& system, const QStringList& paramList) override;
};
