#include <QApplication>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMainWindow>
#include <QPushButton>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>
#include <QtPlugin>

#include <cstdint>
#include <cstring>

#include "de_ipc.h"
#include "pillarix_sys.h"

Q_IMPORT_PLUGIN(QPillarixIntegrationPlugin)

namespace {
struct TaskInfo {
    int id;
    int cpu_id;
    int is_user;
    int state;
    uint64_t rsp, kstack_top, user_mem_base, user_mem_size, exit_code, ticks_used;
    char name[32];
};

inline int64_t sc3(uint64_t n, uint64_t a1, uint64_t a2, uint64_t a3) {
    int64_t ret;
    uint64_t d1, d2, d3;
    __asm__ volatile("int $0x80"
        : "=a"(ret), "=D"(d1), "=S"(d2), "=d"(d3)
        : "a"(n), "1"(a1), "2"(a2), "3"(a3)
        : "rcx", "r8", "r9", "r10", "r11", "memory");
    return ret;
}

uint64_t sysTicks() { return static_cast<uint64_t>(sc3(18, 0, 0, 0)); }
int sysPs(TaskInfo* out, int maxItems) {
    return static_cast<int>(sc3(28, reinterpret_cast<uint64_t>(out), static_cast<uint64_t>(maxItems), 0));
}
int sysCores() { return static_cast<int>(sc3(29, 0, 0, 0)); }

DeWindowIpc* getIpcFromArg(int argc, char* argv[]) {
    if (argc >= 2 && argv[1]) {
        int id = de_atoi(argv[1]);
        if (id >= 0) {
            auto* p = static_cast<DeWindowIpc*>(PillarixSys::shmMap(id));
            if (p && p->magic == DE_IPC_MAGIC) return p;
        }
    }
    return nullptr;
}

QString getAppMode(int argc, char* argv[]) {
    if (argc >= 2 && argv[1]) {
        const char* colon = std::strchr(argv[1], ':');
        if (colon && colon[1]) return QString::fromUtf8(colon + 1);
    }
    return "info";
}

QString breezeStyleSheet(uint32_t themeId) {
    QString accent = "#3daee9";
    QString bg = "#232629";
    QString card = "#2a2e32";
    QString border = "#4d545d";
    if (themeId == 1) { accent = "#4094f5"; bg = "#1c212b"; card = "#262d3a"; border = "#384050"; }
    else if (themeId == 2) { accent = "#da4453"; bg = "#1d181c"; card = "#2a2026"; border = "#44343c"; }

    return QString(
        "QMainWindow, QWidget { background: %1; color: #eff0f1; font-size: 13px; }"
        "QTableWidget { background: %2; color: #eff0f1; border: 1px solid %3; border-radius: 4px; gridline-color: %3; }"
        "QHeaderView::section { background: #31363b; color: #eff0f1; padding: 5px 8px; border: none; border-bottom: 2px solid %4; font-weight: bold; }"
        "QPushButton { background: %4; color: #ffffff; border: none; border-radius: 4px; padding: 6px 14px; font-weight: bold; }"
        "QPushButton:hover { background: #52b8ec; }"
        "QFrame#card { background: %2; border: 1px solid %3; border-radius: 6px; }"
    ).arg(bg, card, border, accent);
}

QWidget* buildInfoApp(QWidget* parent, DeWindowIpc* ipc, QApplication* app) {
    auto* root = new QWidget(parent);
    auto* vbox = new QVBoxLayout(root);
    vbox->setContentsMargins(18, 18, 18, 18);
    vbox->setSpacing(12);

    auto* title = new QLabel("Pillarix OS - KDE Plasma Qt 6", root);
    title->setStyleSheet("font-size: 18px; font-weight: bold; color: #3daee9;");
    vbox->addWidget(title);

    auto* card = new QFrame(root);
    card->setObjectName("card");
    auto* cbox = new QVBoxLayout(card);
    cbox->setContentsMargins(14, 14, 14, 14);
    cbox->setSpacing(8);

    cbox->addWidget(new QLabel(QString("Architecture: x86_64 UEFI | SMP %1 CPU").arg(sysCores() > 0 ? sysCores() : 1), card));
    cbox->addWidget(new QLabel("Kernel: C + Rust (EEVDF, ext4, POSIX, Per-Process CR3)", card));
    cbox->addWidget(new QLabel("Graphics: Qt 6.8.2 Static QPA (QPillarixIntegration + FreeType 2)", card));
    cbox->addWidget(new QLabel("Display: 1920x1080 | Dirty-Rect Partial Flush", card));
    vbox->addWidget(card);

    auto* themeLbl = new QLabel("Plasma Theme:", root);
    themeLbl->setStyleSheet("font-weight: bold;");
    vbox->addWidget(themeLbl);

    auto* row = new QHBoxLayout();
    auto* b0 = new QPushButton("KDE Breeze", root);
    auto* b1 = new QPushButton("Plasma Ocean", root);
    auto* b2 = new QPushButton("Red Eclipse", root);
    row->addWidget(b0);
    row->addWidget(b1);
    row->addWidget(b2);
    vbox->addLayout(row);
    vbox->addStretch(1);

    auto setTheme = [=](uint32_t id) {
        if (ipc) {
            ipc->req_theme_id = id;
            __sync_synchronize();
            ipc->theme_req_seq = ipc->theme_req_seq + 1;
        }
        app->setStyleSheet(breezeStyleSheet(id));
    };
    QObject::connect(b0, &QPushButton::clicked, [=]() { setTheme(0); });
    QObject::connect(b1, &QPushButton::clicked, [=]() { setTheme(1); });
    QObject::connect(b2, &QPushButton::clicked, [=]() { setTheme(2); });
    return root;
}

QWidget* buildMonitorApp(QWidget* parent) {
    auto* root = new QWidget(parent);
    auto* vbox = new QVBoxLayout(root);
    vbox->setContentsMargins(12, 12, 12, 12);
    vbox->setSpacing(10);

    auto* kpiRow = new QHBoxLayout();
    auto* coresLbl = new QLabel("CPU Cores: ...", root);
    auto* tasksLbl = new QLabel("Tasks: ...", root);
    auto* ticksLbl = new QLabel("Ticks: ...", root);
    for (auto* l : {coresLbl, tasksLbl, ticksLbl}) {
        l->setStyleSheet("background: #2a2e32; border: 1px solid #4d545d; border-radius: 4px; padding: 8px 12px; font-weight: bold;");
        kpiRow->addWidget(l);
    }
    vbox->addLayout(kpiRow);

    auto* table = new QTableWidget(0, 6, root);
    table->setHorizontalHeaderLabels({"TID", "Process", "State", "CPU", "Ticks", "Memory"});
    table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->verticalHeader()->setVisible(false);
    vbox->addWidget(table, 1);

    auto refresh = [=]() {
        TaskInfo list[32];
        int cnt = sysPs(list, 32);
        int cores = sysCores();
        uint64_t ticks = sysTicks();

        coresLbl->setText(QString("CPU Cores: %1").arg(cores > 0 ? cores : 1));
        tasksLbl->setText(QString("Tasks: %1").arg(cnt));
        ticksLbl->setText(QString("Ticks: %1").arg(ticks));

        table->setRowCount(0);
        for (int i = 0; i < cnt; i++) {
            int r = table->rowCount();
            table->insertRow(r);
            const char* st = (list[i].state == 1) ? "RUNNABLE"
                           : (list[i].state == 2) ? "ZOMBIE"
                           : (list[i].state == 3) ? "BLOCKED"
                           : (list[i].state == 4) ? "DYING" : "FREE";
            table->setItem(r, 0, new QTableWidgetItem(QString::number(list[i].id)));
            table->setItem(r, 1, new QTableWidgetItem(QString::fromUtf8(list[i].name)));
            table->setItem(r, 2, new QTableWidgetItem(st));
            table->setItem(r, 3, new QTableWidgetItem(QString::number(list[i].cpu_id)));
            table->setItem(r, 4, new QTableWidgetItem(QString::number(list[i].ticks_used)));
            table->setItem(r, 5, new QTableWidgetItem(QString("%1 KB").arg(list[i].user_mem_size / 1024)));
        }
    };

    auto* timer = new QTimer(root);
    QObject::connect(timer, &QTimer::timeout, refresh);
    timer->start(1000);
    refresh();
    return root;
}
} // пространство имён

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    DeWindowIpc* ipc = getIpcFromArg(argc, argv);
    QString mode = getAppMode(argc, argv);

    app.setStyleSheet(breezeStyleSheet(ipc ? ipc->theme_id : 0));

    QMainWindow win;
    if (mode == "mon") {
        win.setWindowTitle("System Monitor");
        win.resize(640, 430);
        win.setCentralWidget(buildMonitorApp(&win));
    } else {
        win.setWindowTitle("System Info");
        win.resize(560, 350);
        win.setCentralWidget(buildInfoApp(&win, ipc, &app));
    }

    win.show();
    return app.exec();
}
