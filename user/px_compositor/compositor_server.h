#pragma once

#include <QHash>
#include <QImage>
#include <QList>
#include <QObject>
#include <QRect>
#include <QSocketNotifier>
#include <QString>
#include <cstdint>

extern "C" {
#include "../proto/px_proto.h"
}

struct ClientWindow {
    uint64_t key = 0;        /* (uint64_t(fd) << 32) | clientWinId */
    int sockFd = -1;
    uint32_t clientWinId = 0;
    uint32_t serverWinId = 0;
    uint32_t flags = 0;
    QString title;

    QRect geom;              /* внешняя геометрия (с учётом titlebar) */
    QRect savedGeom;
    bool visible = true;
    bool minimized = false;
    bool maximized = false;
    bool hasAlpha = false;
    int cursorShape = 0;

    int memfd = -1;
    uint64_t mapLen = 0;
    uint8_t* mapped = nullptr;
    QImage surface;

    bool isDesktop() const { return (flags & PX_WIN_FLAG_DESKTOP) != 0; }
    bool isPanel() const   { return (flags & PX_WIN_FLAG_PANEL) != 0; }
    bool isOverlay() const { return (flags & PX_WIN_FLAG_OVERLAY) != 0; }
    bool isFrameless() const { return (flags & PX_WIN_FLAG_FRAMELESS) != 0 || isDesktop() || isPanel() || isOverlay(); }
    bool isManaged() const { return !isDesktop() && !isPanel() && !isOverlay(); }
    int titleHeight() const;
    QRect clientRect() const;
};

struct ClientConn {
    int fd = -1;
    QSocketNotifier* notifier = nullptr;
    uint8_t rxBuf[sizeof(PxProtoMsg)]{};
    size_t rxLen = 0;
    int pendingFd = -1;
    bool isShell = false;
};

class CompositorServer : public QObject {
    Q_OBJECT
public:
    explicit CompositorServer(const QSize& screenSize, QObject* parent = nullptr);
    ~CompositorServer() override;

    bool startListening();
    void launchShell();

    QRect workArea() const;
    QSize screenSize() const { return m_screenSize; }
    bool isAuthenticated() const { return m_authenticated; }

    const QList<ClientWindow*>& zOrder() const { return m_zOrder; }
    ClientWindow* focusedWindow() const { return m_focused; }
    ClientWindow* desktopWindow() const;
    ClientWindow* panelWindow() const;
    ClientWindow* activeOverlay() const;

    void focusWindow(ClientWindow* win);
    void minimizeWindow(ClientWindow* win);
    void toggleMaximize(ClientWindow* win);
    void requestCloseWindow(ClientWindow* win);
    void moveOrResizeWindow(ClientWindow* win, const QRect& newOuterGeom);
    void dismissOverlays(ClientWindow* except = nullptr);

    void sendMouse(ClientWindow* win, uint8_t evType, int x, int y, uint8_t btnsMask, int32_t param);
    void sendLeave(ClientWindow* win);
    void sendKey(ClientWindow* win, int scancode);

signals:
    void damage(const QRect& rect);
    void fullRepaint();

private:
    static uint64_t makeKey(int fd, uint32_t clientWinId);
    void onAccept();
    void onClientReadable(int fd);
    void closeClient(int fd);
    void handleMsg(ClientConn& conn, const PxProtoMsg& msg, int attachedFd);
    void sendMsg(int fd, const PxProtoMsg& msg) const;
    void notifyShellWinEvent(uint16_t evType, const ClientWindow* win) const;
    void handleShellAuth(ClientConn& conn, const PxProtoMsg& msg);
    void handleShellWinAction(const PxProtoMsg& msg);
    void handleSpawnApp(const PxProtoMsg& msg);
    void destroyWindow(ClientWindow* win);
    void detachBuffer(ClientWindow* win);
    QString generateShellToken() const;
    bool constantTimeEq(const QString& a, const QString& b) const;

    QSize m_screenSize;
    int m_listenFd = -1;
    QSocketNotifier* m_acceptNotifier = nullptr;
    QHash<int, ClientConn*> m_conns;
    QHash<uint64_t, ClientWindow*> m_windows;
    QHash<uint32_t, ClientWindow*> m_byServerId;
    QList<ClientWindow*> m_zOrder;
    ClientWindow* m_focused = nullptr;
    uint32_t m_nextServerWinId = 1;
    int m_shellFd = -1;
    QString m_shellToken;
    int m_shellRestarts = 0;

    void* m_authDb = nullptr;
    bool m_authenticated = false;
    uint32_t m_sessionUid = 1000;
    uint32_t m_sessionGid = 1000;
    int m_authFailures = 0;
    uint64_t m_authLockoutUntil = 0;
    QString m_clipboard;
};
