#include "app_catalog.h"
#include "desktop_window.h"
#include "login_window.h"
#include "shell_theme.h"
#include "start_menu_window.h"
#include "taskbar_window.h"
#include "../qpa_pillarix/qpillarixintegration.h"
#include "../qpa_pillarix/pillarix_sys.h"

#include <QApplication>
#include <QtPlugin>
#include <cstdio>

Q_IMPORT_PLUGIN(QPillarixIntegrationPlugin)

static void sh_log(const char* s) {
    while (s && *s) {
        PillarixSys::syscall3(SYS_IO_OUT, 0x3F8, 1, static_cast<uint64_t>(static_cast<uint8_t>(*s++)));
    }
}

static void sendSpawn(QPillarixIntegration* qpa, const AppEntry& app) {
    if (!qpa) return;
    PxProtoMsg m{};
    m.magic = PX_PROTO_MAGIC;
    m.type = PX_C2S_SPAWN_APP;
    m.param = app.appMode;
    QByteArray utf8 = app.execPath.toUtf8();
    std::snprintf(m.text, sizeof(m.text), "%s", utf8.constData());
    qpa->sendProtoMsg(m);
}

static void showLayer(QPillarixIntegration* qpa, QWidget& w, uint32_t roleFlags) {
    qpa->setNextWindowFlags(roleFlags);
    w.show();
}

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);

    auto* qpa = QPillarixIntegration::instance();
    if (!qpa) return 1;

    bool authenticated = false;
    QString token = (argc >= 2 && argv[1]) ? QString::fromLatin1(argv[1]) : QString();
    if (!qpa->waitForShellAck(token, authenticated)) {
        return 1;
    }

    const QSize screenSz = qpa->primaryScreenSize();
    sh_log("[px_shell] loading catalog\n");
    const QList<AppEntry> apps = AppCatalog::load();

    sh_log("[px_shell] rendering wallpaper\n");
    const QPixmap wallpaper = ShellTheme::renderWallpaper(screenSz);

    sh_log("[px_shell] creating desktop\n");
    DesktopWindow desktop(screenSz, wallpaper, apps);
    sh_log("[px_shell] creating taskbar\n");
    TaskbarWindow taskbar(screenSz);
    sh_log("[px_shell] creating startMenu\n");
    StartMenuWindow startMenu(screenSz, apps);
    sh_log("[px_shell] creating login\n");
    LoginWindow login(screenSz, wallpaper);
    sh_log("[px_shell] windows created\n");

    auto toggleStartMenu = [&]() {
        bool next = !startMenu.isVisible();
        if (next) {
            if (!startMenu.windowHandle()) qpa->setNextWindowFlags(PX_WIN_FLAG_OVERLAY);
            startMenu.show();
        } else {
            startMenu.hide();
        }
        taskbar.setMenuOpen(next);
    };

    auto hideStartMenu = [&]() {
        if (startMenu.isVisible()) {
            startMenu.hide();
            taskbar.setMenuOpen(false);
        }
    };

    QObject::connect(&desktop, &DesktopWindow::launchRequested, [&](const AppEntry& e) {
        hideStartMenu();
        sendSpawn(qpa, e);
    });

    QObject::connect(&startMenu, &StartMenuWindow::launchRequested, [&](const AppEntry& e) {
        hideStartMenu();
        sendSpawn(qpa, e);
    });

    QObject::connect(&taskbar, &TaskbarWindow::startClicked, toggleStartMenu);

    QObject::connect(&taskbar, &TaskbarWindow::windowClicked, [&](uint32_t serverWinId) {
        hideStartMenu();
        PxProtoMsg m{};
        m.magic = PX_PROTO_MAGIC;
        m.type = PX_C2S_WIN_ACTION;
        m.win_id = serverWinId;
        m.param = PX_WIN_ACT_FOCUS;
        qpa->sendProtoMsg(m);
    });

    QObject::connect(&login, &LoginWindow::authSubmitted, [&](const QString& user, const QString& pass) {
        PxProtoMsg m{};
        m.magic = PX_PROTO_MAGIC;
        m.type = PX_C2S_AUTH_SESSION;
        QByteArray payload = user.toUtf8() + '\n' + pass.toUtf8();
        std::snprintf(m.text, sizeof(m.text), "%s", payload.constData());
        qpa->sendProtoMsg(m);
    });

    qpa->setShellEventHandler([&](const PxProtoMsg& msg) {
        if (msg.type == PX_S2C_WIN_EVENT) {
            taskbar.onWindowEvent(msg.flags, msg.win_id, msg.param, QString::fromUtf8(msg.text));
        } else if (msg.type == PX_S2C_AUTH_RESULT) {
            if (msg.param == 1) {
                login.clearPassword();
                login.hide();
                if (!desktop.windowHandle()) showLayer(qpa, desktop, PX_WIN_FLAG_DESKTOP);
                else desktop.show();
                if (!taskbar.windowHandle()) showLayer(qpa, taskbar, PX_WIN_FLAG_PANEL);
                else taskbar.show();
            } else {
                login.showAuthError(msg.param);
            }
        } else if (msg.type == PX_S2C_OVERLAY_DISMISS) {
            if (startMenu.windowHandle() && static_cast<uint32_t>(startMenu.windowHandle()->winId()) == msg.win_id) {
                hideStartMenu();
            }
        }
    });

    if (authenticated) {
        sh_log("[px_shell] showing desktop+taskbar\n");
        showLayer(qpa, desktop, PX_WIN_FLAG_DESKTOP);
        showLayer(qpa, taskbar, PX_WIN_FLAG_PANEL);
    } else {
        sh_log("[px_shell] showing desktop+login\n");
        showLayer(qpa, desktop, PX_WIN_FLAG_DESKTOP);
        showLayer(qpa, login, PX_WIN_FLAG_OVERLAY);
    }
    sh_log("[px_shell] entering exec()\n");

    return app.exec();
}
