#include "compositor_server.h"
#include "theme.h"

extern "C" {
#define PX_USER_GFX
#define PX_NO_LIBC_CONFLICTS
#include "../auth.h"
}

#include <QByteArray>
#include <QTimer>
#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace {

static constexpr uint64_t kMaxSurfaceBytes = 16ULL * 1024ULL * 1024ULL;
static constexpr int kMaxShellRestarts = 3;

static void comp_log(const char* s) {
    while (s && *s) {
        syscall3(SYS_IO_OUT, 0x3F8, 1, static_cast<uint64_t>(static_cast<uint8_t>(*s++)));
    }
}

static bool isAllowedAppPath(const QString& path) {
    if (!path.startsWith(QLatin1String("/apps/GUI/"))) return false;
    if (path.contains(QLatin1String(".."))) return false;
    if (path.contains(QLatin1Char(' ')) || path.contains(QLatin1Char(';'))) return false;
    return true;
}

} // пространство имён

int ClientWindow::titleHeight() const {
    return isFrameless() ? 0 : PxTheme::kTitleHeight;
}

QRect ClientWindow::clientRect() const {
    int th = titleHeight();
    return QRect(geom.x(), geom.y() + th, geom.width(), qMax(1, geom.height() - th));
}

CompositorServer::CompositorServer(const QSize& screenSize, QObject* parent)
    : QObject(parent), m_screenSize(screenSize), m_authDb(new AuthDB{}) {
    auth_db_load(static_cast<AuthDB*>(m_authDb));
}

CompositorServer::~CompositorServer() {
    auto wins = m_windows.values();
    for (ClientWindow* w : wins) {
        detachBuffer(w);
        delete w;
    }
    m_windows.clear();
    m_byServerId.clear();
    m_zOrder.clear();

    auto conns = m_conns.values();
    for (ClientConn* c : conns) {
        delete c->notifier;
        if (c->pendingFd >= 0) ::close(c->pendingFd);
        if (c->fd >= 0) ::close(c->fd);
        delete c;
    }
    m_conns.clear();

    delete m_acceptNotifier;
    if (m_listenFd >= 0) ::close(m_listenFd);
    delete static_cast<AuthDB*>(m_authDb);
    m_authDb = nullptr;
}

uint64_t CompositorServer::makeKey(int fd, uint32_t clientWinId) {
    return (static_cast<uint64_t>(static_cast<uint32_t>(fd)) << 32) | clientWinId;
}

QRect CompositorServer::workArea() const {
    return QRect(0, 0, m_screenSize.width(), qMax(120, m_screenSize.height() - PxTheme::kPanelHeight));
}

bool CompositorServer::startListening() {
    int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0);
    if (fd < 0) {
        comp_log("[px_comp] socket() failed\n");
        return false;
    }

    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::memcpy(addr.sun_path, PX_SOCK_ABSTRACT, PX_SOCK_ABSTRACT_LEN);
    socklen_t alen = static_cast<socklen_t>(offsetof(sockaddr_un, sun_path) + PX_SOCK_ABSTRACT_LEN);

    if (::bind(fd, reinterpret_cast<sockaddr*>(&addr), alen) != 0 || ::listen(fd, 16) != 0) {
        comp_log("[px_comp] bind/listen failed\n");
        ::close(fd);
        return false;
    }

    m_listenFd = fd;
    m_acceptNotifier = new QSocketNotifier(m_listenFd, QSocketNotifier::Read, this);
    connect(m_acceptNotifier, &QSocketNotifier::activated, this, &CompositorServer::onAccept);
    comp_log("[px_comp] listening on \\0pillarix-de\n");
    return true;
}

QString CompositorServer::generateShellToken() const {
    uint8_t raw[16]{};
    auth_gen_salt(raw);
    char hex[33]{};
    auth_bytes_to_hex(raw, sizeof(raw), hex);
    return QString::fromLatin1(hex, 32);
}

bool CompositorServer::constantTimeEq(const QString& a, const QString& b) const {
    QByteArray ba = a.toLatin1();
    QByteArray bb = b.toLatin1();
    if (ba.size() != bb.size() || ba.isEmpty()) return false;
    return auth_const_eq(ba.constData(), bb.constData(), static_cast<size_t>(ba.size()));
}

void CompositorServer::launchShell() {
    m_shellToken = generateShellToken();
    QByteArray tok = m_shellToken.toLatin1();
    int rc = sys_spawn_async("/pillarix_shell", tok.constData());
    comp_log(rc >= 0 ? "[px_comp] spawned /pillarix_shell\n" : "[px_comp] failed to spawn /pillarix_shell\n");
}

void CompositorServer::onAccept() {
    for (;;) {
        int cfd = ::accept(m_listenFd, nullptr, nullptr);
        if (cfd < 0) break;
        int fl = ::fcntl(cfd, F_GETFL, 0);
        if (fl >= 0) ::fcntl(cfd, F_SETFL, fl | O_NONBLOCK);

        auto* conn = new ClientConn();
        conn->fd = cfd;
        conn->notifier = new QSocketNotifier(cfd, QSocketNotifier::Read, this);
        connect(conn->notifier, &QSocketNotifier::activated, this, [this, cfd]() {
            onClientReadable(cfd);
        });
        m_conns.insert(cfd, conn);
    }
}

void CompositorServer::onClientReadable(int fd) {
    ClientConn* conn = m_conns.value(fd, nullptr);
    if (!conn) return;

    for (;;) {
        size_t want = sizeof(PxProtoMsg) - conn->rxLen;
        iovec iov{ conn->rxBuf + conn->rxLen, want };
        alignas(cmsghdr) char cbuf[CMSG_SPACE(sizeof(int))]{};
        msghdr hdr{};
        hdr.msg_iov = &iov;
        hdr.msg_iovlen = 1;
        hdr.msg_control = cbuf;
        hdr.msg_controllen = sizeof(cbuf);

        ssize_t r = ::recvmsg(fd, &hdr, MSG_DONTWAIT);
        if (r < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) break;
            closeClient(fd);
            return;
        }
        if (r == 0) {
            closeClient(fd);
            return;
        }

        if (hdr.msg_controllen >= CMSG_LEN(sizeof(int))) {
            cmsghdr* ch = CMSG_FIRSTHDR(&hdr);
            if (ch && ch->cmsg_level == SOL_SOCKET && ch->cmsg_type == SCM_RIGHTS) {
                int rfd = -1;
                std::memcpy(&rfd, CMSG_DATA(ch), sizeof(int));
                if (conn->pendingFd >= 0) ::close(conn->pendingFd);
                conn->pendingFd = rfd;
            }
        }

        conn->rxLen += static_cast<size_t>(r);
        if (conn->rxLen == sizeof(PxProtoMsg)) {
            PxProtoMsg msg{};
            std::memcpy(&msg, conn->rxBuf, sizeof(PxProtoMsg));
            msg.text[sizeof(msg.text) - 1] = '\0';
            int attached = conn->pendingFd;
            conn->pendingFd = -1;
            conn->rxLen = 0;

            if (msg.magic == PX_PROTO_MAGIC) {
                handleMsg(*conn, msg, attached);
            } else if (attached >= 0) {
                ::close(attached);
            }
        }
    }
}

void CompositorServer::closeClient(int fd) {
    ClientConn* conn = m_conns.take(fd);
    if (!conn) return;

    bool wasShell = conn->isShell;
    if (wasShell && m_shellFd == fd) {
        m_shellFd = -1;
    }

    QList<ClientWindow*> toClose;
    for (ClientWindow* w : std::as_const(m_windows)) {
        if (w->sockFd == fd) toClose.append(w);
    }
    for (ClientWindow* w : toClose) {
        destroyWindow(w);
    }

    delete conn->notifier;
    if (conn->pendingFd >= 0) ::close(conn->pendingFd);
    ::close(fd);
    delete conn;

    if (wasShell && m_shellRestarts < kMaxShellRestarts) {
        m_shellRestarts++;
        comp_log("[px_comp] shell exited, restarting...\n");
        QTimer::singleShot(300, this, &CompositorServer::launchShell);
    }
    emit fullRepaint();
}

void CompositorServer::sendMsg(int fd, const PxProtoMsg& msg) const {
    if (fd < 0) return;
    iovec iov{ const_cast<PxProtoMsg*>(&msg), sizeof(msg) };
    msghdr hdr{};
    hdr.msg_iov = &iov;
    hdr.msg_iovlen = 1;
    ::sendmsg(fd, &hdr, MSG_DONTWAIT);
}

void CompositorServer::notifyShellWinEvent(uint16_t evType, const ClientWindow* win) const {
    if (m_shellFd < 0 || !win || !win->isManaged()) return;
    PxProtoMsg m{};
    m.magic = PX_PROTO_MAGIC;
    m.type = PX_S2C_WIN_EVENT;
    m.flags = evType;
    m.win_id = win->serverWinId;
    int st = 0;
    if (win == m_focused) st |= PX_WSTATE_FOCUSED;
    if (win->minimized) st |= PX_WSTATE_MINIMIZED;
    if (win->maximized) st |= PX_WSTATE_MAXIMIZED;
    m.param = st;
    QByteArray utf8 = win->title.toUtf8();
    std::snprintf(m.text, sizeof(m.text), "%s", utf8.constData());
    sendMsg(m_shellFd, m);
}

void CompositorServer::detachBuffer(ClientWindow* win) {
    if (!win) return;
    win->surface = QImage();
    if (win->mapped && win->mapLen > 0) {
        ::munmap(win->mapped, win->mapLen);
        win->mapped = nullptr;
        win->mapLen = 0;
    }
    if (win->memfd >= 0) {
        ::close(win->memfd);
        win->memfd = -1;
    }
}

void CompositorServer::destroyWindow(ClientWindow* win) {
    if (!win) return;
    if (win->isManaged()) {
        notifyShellWinEvent(PX_WEV_REMOVE, win);
    }
    QRect old = win->geom.adjusted(-16, -16, 16, 16);
    m_windows.remove(win->key);
    m_byServerId.remove(win->serverWinId);
    m_zOrder.removeAll(win);
    if (m_focused == win) {
        m_focused = nullptr;
        for (int i = m_zOrder.size() - 1; i >= 0; --i) {
            ClientWindow* cand = m_zOrder[i];
            if (cand && cand->isManaged() && cand->visible && !cand->minimized) {
                focusWindow(cand);
                break;
            }
        }
    }
    detachBuffer(win);
    delete win;
    emit damage(old);
}

ClientWindow* CompositorServer::desktopWindow() const {
    for (ClientWindow* w : m_zOrder) {
        if (w->isDesktop() && w->visible) return w;
    }
    return nullptr;
}

ClientWindow* CompositorServer::panelWindow() const {
    for (ClientWindow* w : m_zOrder) {
        if (w->isPanel() && w->visible) return w;
    }
    return nullptr;
}

ClientWindow* CompositorServer::activeOverlay() const {
    for (int i = m_zOrder.size() - 1; i >= 0; --i) {
        ClientWindow* w = m_zOrder[i];
        if (w->isOverlay() && w->visible) return w;
    }
    return nullptr;
}

void CompositorServer::focusWindow(ClientWindow* win) {
    if (!win || !win->visible) return;
    if (win->minimized) {
        win->minimized = false;
    }
    ClientWindow* prev = m_focused;
    if (win->isManaged()) {
        m_zOrder.removeAll(win);
        m_zOrder.append(win);
    }
    m_focused = win;

    if (prev && prev != win && prev->sockFd >= 0) {
        PxProtoMsg m{};
        m.magic = PX_PROTO_MAGIC;
        m.type = PX_S2C_FOCUS;
        m.win_id = prev->clientWinId;
        m.param = 0;
        sendMsg(prev->sockFd, m);
        if (prev->isManaged()) notifyShellWinEvent(PX_WEV_STATE, prev);
    }
    if (win->sockFd >= 0) {
        PxProtoMsg m{};
        m.magic = PX_PROTO_MAGIC;
        m.type = PX_S2C_FOCUS;
        m.win_id = win->clientWinId;
        m.param = 1;
        sendMsg(win->sockFd, m);
    }
    if (win->isManaged()) notifyShellWinEvent(PX_WEV_STATE, win);
    emit fullRepaint();
}

void CompositorServer::minimizeWindow(ClientWindow* win) {
    if (!win || !win->isManaged()) return;
    win->minimized = true;
    if (m_focused == win) {
        m_focused = nullptr;
        for (int i = m_zOrder.size() - 1; i >= 0; --i) {
            ClientWindow* cand = m_zOrder[i];
            if (cand != win && cand->isManaged() && cand->visible && !cand->minimized) {
                focusWindow(cand);
                break;
            }
        }
    }
    notifyShellWinEvent(PX_WEV_STATE, win);
    emit fullRepaint();
}

void CompositorServer::toggleMaximize(ClientWindow* win) {
    if (!win || !win->isManaged()) return;
    if (!win->maximized) {
        win->savedGeom = win->geom;
        win->maximized = true;
        moveOrResizeWindow(win, workArea());
    } else {
        win->maximized = false;
        moveOrResizeWindow(win, win->savedGeom.isValid() ? win->savedGeom : QRect(120, 80, 760, 500));
    }
    notifyShellWinEvent(PX_WEV_STATE, win);
}

void CompositorServer::requestCloseWindow(ClientWindow* win) {
    if (!win || win->sockFd < 0) return;
    PxProtoMsg m{};
    m.magic = PX_PROTO_MAGIC;
    m.type = PX_S2C_CLOSE;
    m.win_id = win->clientWinId;
    sendMsg(win->sockFd, m);
}

void CompositorServer::moveOrResizeWindow(ClientWindow* win, const QRect& newOuterGeom) {
    if (!win) return;
    QRect old = win->geom.adjusted(-16, -16, 16, 16);
    QRect clamped = newOuterGeom;
    if (win->isManaged()) {
        int minW = PxTheme::kMinWinW;
        int minH = PxTheme::kMinWinH;
        clamped.setWidth(qBound(minW, clamped.width(), m_screenSize.width()));
        clamped.setHeight(qBound(minH, clamped.height(), workArea().height()));
        if (clamped.y() < 0) clamped.moveTop(0);
        if (clamped.y() > workArea().bottom() - 32) clamped.moveTop(workArea().bottom() - 32);
    }
    win->geom = clamped;

    QRect cr = win->clientRect();
    PxProtoMsg cfg{};
    cfg.magic = PX_PROTO_MAGIC;
    cfg.type = PX_S2C_CONFIGURE;
    cfg.win_id = win->clientWinId;
    cfg.x = cr.x();
    cfg.y = cr.y();
    cfg.w = cr.width();
    cfg.h = cr.height();
    sendMsg(win->sockFd, cfg);

    emit damage(old);
    emit damage(win->geom.adjusted(-16, -16, 16, 16));
}

void CompositorServer::dismissOverlays(ClientWindow* except) {
    if (!m_authenticated) return;
    for (ClientWindow* w : m_zOrder) {
        if (w->isOverlay() && w->visible && w != except) {
            PxProtoMsg m{};
            m.magic = PX_PROTO_MAGIC;
            m.type = PX_S2C_OVERLAY_DISMISS;
            m.win_id = w->clientWinId;
            sendMsg(w->sockFd, m);
        }
    }
}

void CompositorServer::sendMouse(ClientWindow* win, uint8_t evType, int x, int y, uint8_t btnsMask, int32_t param) {
    if (!win || win->sockFd < 0) return;
    PxProtoMsg m{};
    m.magic = PX_PROTO_MAGIC;
    m.type = PX_S2C_MOUSE;
    m.flags = evType;
    m.win_id = win->clientWinId;
    m.x = x;
    m.y = y;
    m.w = btnsMask;
    m.param = param;
    sendMsg(win->sockFd, m);
}

void CompositorServer::sendLeave(ClientWindow* win) {
    if (!win || win->sockFd < 0) return;
    PxProtoMsg m{};
    m.magic = PX_PROTO_MAGIC;
    m.type = PX_S2C_LEAVE;
    m.win_id = win->clientWinId;
    sendMsg(win->sockFd, m);
}

void CompositorServer::sendKey(ClientWindow* win, int scancode) {
    if (!win || win->sockFd < 0) return;
    PxProtoMsg m{};
    m.magic = PX_PROTO_MAGIC;
    m.type = PX_S2C_KEY;
    m.win_id = win->clientWinId;
    m.param = scancode;
    sendMsg(win->sockFd, m);
}

void CompositorServer::handleShellAuth(ClientConn& conn, const PxProtoMsg& msg) {
    PxProtoMsg resp{};
    resp.magic = PX_PROTO_MAGIC;
    resp.type = PX_S2C_AUTH_RESULT;

    uint64_t now = sys_get_ticks();
    if (m_authLockoutUntil > now) {
        resp.param = -1;
        sendMsg(conn.fd, resp);
        return;
    }

    QByteArray payload(msg.text);
    int nl = payload.indexOf('\n');
    if (nl <= 0) {
        resp.param = 0;
        sendMsg(conn.fd, resp);
        return;
    }
    QByteArray user = payload.left(nl);
    QByteArray pass = payload.mid(nl + 1);

    auth_db_load(static_cast<AuthDB*>(m_authDb));
    AuthUser out{};
    bool ok = auth_authenticate(static_cast<AuthDB*>(m_authDb), user.constData(), pass.constData(), &out);
    auth_secure_zero(pass.data(), static_cast<size_t>(pass.size()));

    if (ok) {
        m_authFailures = 0;
        m_authLockoutUntil = 0;
        m_authenticated = true;
        m_sessionUid = out.uid;
        m_sessionGid = out.gid;
        resp.param = 1;
        resp.flags = static_cast<uint16_t>(out.uid);
        std::snprintf(resp.text, sizeof(resp.text), "%s", out.username);
        comp_log("[px_comp] session authenticated\n");
    } else {
        m_authFailures++;
        if (m_authFailures >= 5) {
            m_authLockoutUntil = now + 500;
            m_authFailures = 0;
            resp.param = -1;
        } else {
            resp.param = 0;
        }
    }
    sendMsg(conn.fd, resp);
}

void CompositorServer::handleShellWinAction(const PxProtoMsg& msg) {
    ClientWindow* w = m_byServerId.value(msg.win_id, nullptr);
    if (!w) return;
    switch (msg.param) {
    case PX_WIN_ACT_FOCUS:
    case PX_WIN_ACT_RESTORE:
        if (m_focused == w && !w->minimized && msg.param == PX_WIN_ACT_FOCUS) {
            minimizeWindow(w);
        } else {
            focusWindow(w);
        }
        break;
    case PX_WIN_ACT_MINIMIZE:
        minimizeWindow(w);
        break;
    case PX_WIN_ACT_MAXIMIZE:
        toggleMaximize(w);
        break;
    case PX_WIN_ACT_CLOSE:
        requestCloseWindow(w);
        break;
    default:
        break;
    }
}

void CompositorServer::handleSpawnApp(const PxProtoMsg& msg) {
    if (!m_authenticated) return;
    QString path = QString::fromUtf8(msg.text).trimmed();
    if (!isAllowedAppPath(path)) {
        comp_log("[px_comp] blocked unauthorized spawn path\n");
        return;
    }
    QByteArray p = path.toUtf8();
    const char* args = nullptr;
    if (msg.param == 1) args = ":mon";
    else if (msg.param == 2) args = ":info";
    sys_spawn_async_as(p.constData(), args, m_sessionUid, m_sessionGid);
}

void CompositorServer::handleMsg(ClientConn& conn, const PxProtoMsg& msg, int attachedFd) {
    if (msg.type == PX_C2S_SHELL_HELLO) {
        if (attachedFd >= 0) ::close(attachedFd);
        PxProtoMsg ack{};
        ack.magic = PX_PROTO_MAGIC;
        ack.type = PX_S2C_SHELL_ACK;
        if (!m_shellToken.isEmpty() && constantTimeEq(m_shellToken, QString::fromLatin1(msg.text))) {
            conn.isShell = true;
            m_shellFd = conn.fd;
            m_shellToken.clear();
            ack.param = 1;
            ack.flags = m_authenticated ? 1u : 0u;
            sendMsg(conn.fd, ack);
            /* Синхронизировать список уже открытых окон (если shell перезапущен). */
            for (ClientWindow* w : m_zOrder) {
                if (w->isManaged()) notifyShellWinEvent(PX_WEV_ADD, w);
            }
            comp_log("[px_comp] trusted shell connected\n");
        } else {
            ack.param = 0;
            sendMsg(conn.fd, ack);
        }
        return;
    }

    if (msg.type == PX_C2S_CREATE_WINDOW) {
        if (attachedFd >= 0) ::close(attachedFd);
        uint32_t flags = msg.flags;
        /* Только доверенная оболочка может создавать DESKTOP / PANEL / OVERLAY. */
        if (!conn.isShell) {
            flags &= ~(PX_WIN_FLAG_DESKTOP | PX_WIN_FLAG_PANEL | PX_WIN_FLAG_OVERLAY);
        }
        bool frameless = (flags & (PX_WIN_FLAG_FRAMELESS | PX_WIN_FLAG_DESKTOP | PX_WIN_FLAG_PANEL | PX_WIN_FLAG_OVERLAY)) != 0;
        int th = frameless ? 0 : PxTheme::kTitleHeight;
        QRect wa = workArea();

        int cw = msg.w > 0 ? msg.w : 640;
        int ch = msg.h > 0 ? msg.h : 420;
        cw = qBound(32, cw, m_screenSize.width());
        ch = qBound(24, ch, m_screenSize.height());

        int x = msg.x;
        int y = msg.y;
        if (x < 0 || y < 0) {
            int offset = (m_windows.size() % 8) * 32;
            x = 140 + offset;
            y = 48 + offset;
            if (x + cw > wa.right()) x = qMax(0, wa.right() - cw);
            if (y + ch + th > wa.bottom()) y = qMax(0, wa.bottom() - ch - th);
        }

        auto* win = new ClientWindow();
        win->key = makeKey(conn.fd, msg.win_id);
        win->sockFd = conn.fd;
        win->clientWinId = msg.win_id;
        win->serverWinId = m_nextServerWinId++;
        win->flags = flags;
        win->title = QString::fromUtf8(msg.text);
        win->geom = QRect(x, y, cw, ch + th);
        win->visible = true;

        m_windows.insert(win->key, win);
        m_byServerId.insert(win->serverWinId, win);
        m_zOrder.append(win);
        comp_log(win->isDesktop() ? "[px_comp] CREATE desktop\n"
               : win->isPanel()   ? "[px_comp] CREATE panel\n"
               : win->isOverlay() ? "[px_comp] CREATE overlay\n"
                                  : "[px_comp] CREATE window\n");

        PxProtoMsg resp{};
        resp.magic = PX_PROTO_MAGIC;
        resp.type = PX_S2C_CREATED;
        resp.win_id = msg.win_id;
        resp.x = x;
        resp.y = y + th;
        resp.w = cw;
        resp.h = ch;
        resp.param = 0;
        sendMsg(conn.fd, resp);

        if (win->isManaged()) {
            notifyShellWinEvent(PX_WEV_ADD, win);
            focusWindow(win);
        } else if (win->isOverlay()) {
            focusWindow(win);
        }
        emit fullRepaint();
        return;
    }

    if (msg.type == PX_C2S_AUTH_SESSION) {
        if (attachedFd >= 0) ::close(attachedFd);
        if (conn.isShell) handleShellAuth(conn, msg);
        return;
    }
    if (msg.type == PX_C2S_SPAWN_APP) {
        if (attachedFd >= 0) ::close(attachedFd);
        if (conn.isShell) handleSpawnApp(msg);
        return;
    }
    if (msg.type == PX_C2S_WIN_ACTION) {
        if (attachedFd >= 0) ::close(attachedFd);
        if (conn.isShell) handleShellWinAction(msg);
        return;
    }
    if (msg.type == PX_C2S_SET_CLIPBOARD) {
        if (attachedFd >= 0) ::close(attachedFd);
        m_clipboard = QString::fromUtf8(msg.text);
        PxProtoMsg cm{};
        cm.magic = PX_PROTO_MAGIC;
        cm.type = PX_S2C_CLIPBOARD;
        QByteArray utf8 = m_clipboard.toUtf8();
        std::snprintf(cm.text, sizeof(cm.text), "%s", utf8.constData());
        for (ClientConn* other : m_conns) {
            if (other->fd != conn.fd) sendMsg(other->fd, cm);
        }
        return;
    }

    ClientWindow* win = m_windows.value(makeKey(conn.fd, msg.win_id), nullptr);
    if (!win) {
        if (attachedFd >= 0) ::close(attachedFd);
        return;
    }

    if (msg.type == PX_C2S_ATTACH_BUFFER) {
        if (attachedFd < 0 || msg.w <= 0 || msg.h <= 0 ||
            msg.w > m_screenSize.width() || msg.h > m_screenSize.height()) {
            comp_log("[px_comp] ATTACH rejected dims/fd\n");
            if (attachedFd >= 0) ::close(attachedFd);
            return;
        }
        uint64_t len = static_cast<uint64_t>(msg.w) * static_cast<uint64_t>(msg.h) * 4ULL;
        struct stat st{};
        if (len == 0 || len > kMaxSurfaceBytes || ::fstat(attachedFd, &st) != 0 ||
            st.st_size < static_cast<off_t>(len)) {
            comp_log("[px_comp] ATTACH rejected stat\n");
            ::close(attachedFd);
            return;
        }
        void* ptr = ::mmap(nullptr, len, PROT_READ | PROT_WRITE, MAP_SHARED, attachedFd, 0);
        if (ptr == MAP_FAILED || !ptr) {
            comp_log("[px_comp] ATTACH rejected mmap\n");
            ::close(attachedFd);
            return;
        }
        comp_log("[px_comp] ATTACH ok\n");
        detachBuffer(win);
        win->memfd = attachedFd;
        win->mapLen = len;
        win->mapped = static_cast<uint8_t*>(ptr);
        win->hasAlpha = (msg.flags & 1u) != 0;
        QImage::Format fmt = win->hasAlpha ? QImage::Format_ARGB32_Premultiplied : QImage::Format_RGB32;
        win->surface = QImage(win->mapped, msg.w, msg.h, msg.w * 4, fmt);
        emit damage(win->geom.adjusted(-16, -16, 16, 16));
        return;
    }

    if (attachedFd >= 0) ::close(attachedFd);

    if (msg.type == PX_C2S_COMMIT) {
        if (!win->visible || win->minimized) return;
        QRect cr = win->clientRect();
        QRect localDmg(msg.x, msg.y, msg.w, msg.h);
        if (localDmg.isEmpty()) localDmg = QRect(0, 0, cr.width(), cr.height());
        QRect screenDmg = localDmg.translated(cr.topLeft()).intersected(cr);
        if (!screenDmg.isEmpty()) emit damage(screenDmg);
    } else if (msg.type == PX_C2S_SET_GEOMETRY) {
        int th = win->titleHeight();
        QRect ng = win->geom;
        if (win->isFrameless() && (msg.x >= 0 || msg.y >= 0)) {
            ng.moveTopLeft(QPoint(msg.x, msg.y));
        }
        if (msg.w >= 32) ng.setWidth(qMin(msg.w, m_screenSize.width()));
        if (msg.h >= 24) ng.setHeight(qMin(msg.h, m_screenSize.height()) + th);
        QRect old = win->geom.adjusted(-16, -16, 16, 16);
        win->geom = ng;
        emit damage(old);
        emit damage(win->geom.adjusted(-16, -16, 16, 16));
    } else if (msg.type == PX_C2S_SHOW_LAYER) {
        bool vis = (msg.param != 0);
        if (win->visible != vis) {
            win->visible = vis;
            if (vis && win->isOverlay()) {
                focusWindow(win);
            } else if (!vis && m_focused == win) {
                m_focused = nullptr;
            }
            emit damage(win->geom.adjusted(-16, -16, 16, 16));
        }
    } else if (msg.type == PX_C2S_SET_TITLE) {
        win->title = QString::fromUtf8(msg.text);
        if (win->isManaged()) {
            notifyShellWinEvent(PX_WEV_TITLE, win);
            emit damage(QRect(win->geom.x(), win->geom.y(), win->geom.width(), win->titleHeight() + 2));
        }
    } else if (msg.type == PX_C2S_SET_CURSOR) {
        win->cursorShape = msg.param;
    } else if (msg.type == PX_C2S_WINDOW_STATE) {
        if (msg.param == 1) minimizeWindow(win);
        else if (msg.param == 2 && !win->maximized) toggleMaximize(win);
        else if (msg.param == 0 && win->maximized) toggleMaximize(win);
    } else if (msg.type == PX_C2S_DESTROY_WINDOW) {
        destroyWindow(win);
    }
}
