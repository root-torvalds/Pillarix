#include "dolphin_window.h"
#include "pillarix_sys.h"

#include <QApplication>
#include <QtPlugin>
#include <cstdio>
#include <exception>

Q_IMPORT_PLUGIN(QPillarixIntegrationPlugin)

static DeWindowIpc* connectIpc(int argc, char* argv[]) {
    if (argc >= 2 && argv[1]) {
        int id = de_atoi(argv[1]);
        if (id >= 0) {
            auto* p = static_cast<DeWindowIpc*>(PillarixSys::shmMap(id));
            if (p && p->magic == DE_IPC_MAGIC) return p;
        }
    }
    return nullptr;
}

int main(int argc, char* argv[]) {
    try {
        std::fprintf(stderr, "[de_files] 1: QApplication\n");
        QApplication app(argc, argv);
        std::fprintf(stderr, "[de_files] 2: connectIpc\n");
        DeWindowIpc* ipc = connectIpc(argc, argv);
        std::fprintf(stderr, "[de_files] 3: DolphinWindow\n");
        DolphinWindow win(ipc);
        std::fprintf(stderr, "[de_files] 4: show\n");
        win.show();
        std::fprintf(stderr, "[de_files] 5: exec\n");
        return app.exec();
    } catch (const std::exception& e) {
        std::fprintf(stderr, "[de_files] EXC: %s\n", e.what());
        return 1;
    }
}
