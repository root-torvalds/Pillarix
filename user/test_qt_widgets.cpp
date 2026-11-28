#include <QApplication>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QPushButton>
#include <QVBoxLayout>
#include <QWidget>
#include <QtPlugin>

Q_IMPORT_PLUGIN(QPillarixIntegrationPlugin)

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);

    QMainWindow win;
    win.setWindowTitle("Pillarix Qt 6 Widgets");
    win.resize(520, 320);

    auto* central = new QWidget(&win);
    auto* layout = new QVBoxLayout(central);

    auto* title = new QLabel("Qt 6 + QPillarixIntegration работает!", central);
    title->setStyleSheet("font-size: 18px; font-weight: bold; color: #cdd6f4;");

    auto* input = new QLineEdit(central);
    input->setPlaceholderText("Введите текст...");

    auto* btn = new QPushButton("Нажми меня (счётчик: 0)", central);
    int clicks = 0;
    QObject::connect(btn, &QPushButton::clicked, [btn, &clicks]() mutable {
        clicks++;
        btn->setText(QString("Нажми меня (счётчик: %1)").arg(clicks));
    });

    auto* quitBtn = new QPushButton("Выход", central);
    QObject::connect(quitBtn, &QPushButton::clicked, &app, &QApplication::quit);

    layout->addWidget(title);
    layout->addWidget(input);
    layout->addWidget(btn);
    layout->addWidget(quitBtn);

    central->setStyleSheet("background-color: #1e1e2e; color: #cdd6f4; padding: 16px;");
    win.setCentralWidget(central);
    win.show();

    return app.exec();
}
