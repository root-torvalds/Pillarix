#include <QApplication>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMainWindow>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>
#include <QtPlugin>
#include <cstdint>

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

int sysPs(TaskInfo* out, int maxItems) {
    return static_cast<int>(sc3(28, reinterpret_cast<uint64_t>(out), static_cast<uint64_t>(maxItems), 0));
}
int sysSpawn(const char* path) {
    return static_cast<int>(sc3(26, reinterpret_cast<uint64_t>(path), 0, 0));
}
void sysReboot() { sc3(30, 0, 0, 0); }
void sysShutdown() { sc3(31, 0, 0, 0); }
} // пространство имён

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);

    QMainWindow win;
    win.setWindowTitle("Pillarix Shell (Qt 6)");
    win.resize(620, 400);

    auto* root = new QWidget(&win);
    auto* mainLayout = new QVBoxLayout(root);
    mainLayout->setContentsMargins(14, 14, 14, 14);
    mainLayout->setSpacing(10);

    auto* header = new QLabel("Pillarix Shell - Панель управления и лаунчер Qt 6", root);
    header->setStyleSheet("font-size: 16px; font-weight: bold; color: #89b4fa;");
    mainLayout->addWidget(header);

    auto* body = new QHBoxLayout();
    body->setSpacing(12);

    // Левая колонка: запуск приложений
    auto* appBox = new QFrame(root);
    appBox->setStyleSheet("QFrame { background: #181825; border-radius: 8px; padding: 8px; }");
    auto* appLayout = new QVBoxLayout(appBox);
    auto* appTitle = new QLabel("Приложения", appBox);
    appTitle->setStyleSheet("font-weight: bold; color: #cdd6f4;");
    appLayout->addWidget(appTitle);

    auto addLaunchBtn = [&](const char* title, const char* binPath) {
        auto* b = new QPushButton(title, appBox);
        b->setStyleSheet(
            "QPushButton { background: #313244; color: #cdd6f4; border-radius: 6px; padding: 8px 12px; text-align: left; }"
            "QPushButton:hover { background: #45475a; }"
            "QPushButton:pressed { background: #89b4fa; color: #11111b; }"
        );
        QObject::connect(b, &QPushButton::clicked, [binPath]() { sysSpawn(binPath); });
        appLayout->addWidget(b);
    };

    addLaunchBtn("Qt 6 Widgets Demo", "/test_qt_widgets");
    addLaunchBtn("Файлы (de_files)", "/apps/GUI/de_files");
    addLaunchBtn("Монитор (de_mon)", "/apps/GUI/de_mon");
    appLayout->addStretch();

    // Правая колонка: активные задачи (sys_ps)
    auto* procBox = new QFrame(root);
    procBox->setStyleSheet("QFrame { background: #181825; border-radius: 8px; padding: 8px; }");
    auto* procLayout = new QVBoxLayout(procBox);
    auto* procTitle = new QLabel("Активные процессы (sys_ps)", procBox);
    procTitle->setStyleSheet("font-weight: bold; color: #cdd6f4;");
    procLayout->addWidget(procTitle);

    auto* procList = new QListWidget(procBox);
    procList->setStyleSheet("QListWidget { background: #11111b; color: #a6e3a1; border: none; }");
    procLayout->addWidget(procList);

    body->addWidget(appBox, 1);
    body->addWidget(procBox, 2);
    mainLayout->addLayout(body, 1);

    // Нижняя панель: питание и выход
    auto* footer = new QHBoxLayout();
    auto* btnReboot = new QPushButton("Перезагрузка", root);
    btnReboot->setStyleSheet("QPushButton { background: #fab387; color: #11111b; padding: 6px 14px; border-radius: 6px; }");
    QObject::connect(btnReboot, &QPushButton::clicked, []() { sysReboot(); });

    auto* btnShutdown = new QPushButton("Выключение", root);
    btnShutdown->setStyleSheet("QPushButton { background: #f38ba8; color: #11111b; padding: 6px 14px; border-radius: 6px; }");
    QObject::connect(btnShutdown, &QPushButton::clicked, []() { sysShutdown(); });

    auto* btnQuit = new QPushButton("Закрыть", root);
    btnQuit->setStyleSheet("QPushButton { background: #313244; color: #cdd6f4; padding: 6px 14px; border-radius: 6px; }");
    QObject::connect(btnQuit, &QPushButton::clicked, &app, &QApplication::quit);

    footer->addWidget(btnReboot);
    footer->addWidget(btnShutdown);
    footer->addStretch();
    footer->addWidget(btnQuit);
    mainLayout->addLayout(footer);

    auto refreshProcs = [procList]() {
        TaskInfo list[32];
        int cnt = sysPs(list, 32);
        procList->clear();
        for (int i = 0; i < cnt; ++i) {
            const char* st = (list[i].state == 1) ? "RUN" : (list[i].state == 2 ? "ZMB" : "BLK");
            procList->addItem(QString("#%1 [CPU%2 %3] %4")
                .arg(list[i].id).arg(list[i].cpu_id).arg(st).arg(list[i].name));
        }
    };
    refreshProcs();

    auto* timer = new QTimer(&win);
    QObject::connect(timer, &QTimer::timeout, refreshProcs);
    timer->start(1000);

    root->setStyleSheet("background-color: #1e1e2e; color: #cdd6f4;");
    win.setCentralWidget(root);
    win.show();

    return app.exec();
}
