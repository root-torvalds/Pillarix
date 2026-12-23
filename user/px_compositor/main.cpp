#include "compositor_server.h"
#include "compositor_view.h"
#include "../qpa_pillarix_fb/qpillarixfb.h"

#include <QApplication>
#include <QTimer>
#include <QtPlugin>

Q_IMPORT_PLUGIN(QPillarixFbIntegrationPlugin)

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);

    auto* fb = QPillarixFbIntegration::instance();
    QSize screenSz = (fb && fb->screen()) ? fb->screen()->geometry().size() : QSize(1920, 1080);

    CompositorServer server(screenSz);
    if (!server.startListening()) {
        return 1;
    }

    CompositorView view(&server);
    view.setGeometry(QRect(QPoint(0, 0), screenSz));
    view.show();

    if (fb) {
        fb->registerRootWindow(view.windowHandle());
        fb->setRawMouseHandler([&view](uint32_t type, uint32_t btns, uint32_t changed,
                                       int32_t x, int32_t y, int32_t wheel) {
            view.onRawMouse(type, btns, changed, x, y, wheel);
        });
        fb->setRawScancodeHandler([&view](int sc) {
            return view.onRawScancode(sc);
        });
    }

    QTimer::singleShot(50, &server, &CompositorServer::launchShell);
    return app.exec();
}
