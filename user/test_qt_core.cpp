#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTimer>
#include <iostream>

int main(int argc, char* argv[]) {
    QCoreApplication app(argc, argv);

    std::cout << "[Pillarix Qt6Core Test] appPath="
              << app.applicationFilePath().toStdString() << "\n";

    // Проверка QFile (запись и чтение на ext4 Pillarix)
    {
        QFile f("/qt_test.txt");
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            std::cerr << "FAIL: QFile open write\n";
            return 1;
        }
        f.write("Hello from Qt6Core on Pillarix!\n");
        f.close();
    }
    {
        QFile f("/qt_test.txt");
        if (!f.open(QIODevice::ReadOnly)) {
            std::cerr << "FAIL: QFile open read\n";
            return 2;
        }
        QByteArray data = f.readAll();
        std::cout << "QFile read: " << data.trimmed().toStdString() << "\n";
        f.close();
        QFile::remove("/qt_test.txt");
    }

    // Проверка QTimer и цикла событий QEventDispatcherUNIX (eventfd2 + poll)
    QTimer::singleShot(50, &app, [&app]() {
        std::cout << "QTimer::singleShot fired! Exiting cleanly.\n";
        app.quit();
    });

    return app.exec();
}
