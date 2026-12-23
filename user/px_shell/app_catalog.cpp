#include "app_catalog.h"

#include <QDir>
#include <QFile>
#include <QTextStream>
#include <unistd.h>

QList<AppEntry> AppCatalog::load() {
    QList<AppEntry> entries;
    QDir dir(QStringLiteral("/config/apps"));
    if (dir.exists()) {
        const QStringList files = dir.entryList({QStringLiteral("*.desktop")}, QDir::Files, QDir::Name);
        for (const QString& fname : files) {
            QFile f(dir.filePath(fname));
            if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) continue;

            AppEntry e;
            int rawAppId = -1;
            QTextStream in(&f);
            while (!in.atEnd()) {
                QString line = in.readLine().trimmed();
                if (line.isEmpty() || line.startsWith(QLatin1Char('#'))) continue;
                int eq = line.indexOf(QLatin1Char('='));
                if (eq <= 0) continue;
                QString k = line.left(eq).trimmed();
                QString v = line.mid(eq + 1).trimmed();
                if (k == QLatin1String("Name")) e.name = v;
                else if (k == QLatin1String("Exec")) e.execPath = v;
                else if (k == QLatin1String("Icon")) e.iconId = v;
                else if (k == QLatin1String("AppId")) rawAppId = v.toInt();
            }

            if (e.name.isEmpty() || e.execPath.isEmpty()) continue;
            /* Пропускаем старые freestanding-приложения, которых нет на диске. */
            if (::access(e.execPath.toUtf8().constData(), F_OK) != 0) continue;

            if (e.execPath == QLatin1String("/apps/GUI/de_qt_apps")) {
                if (rawAppId == 1) e.appMode = 1;
                else if (rawAppId == 0) e.appMode = 2;
            }
            entries.append(e);
        }
    }

    if (entries.isEmpty()) {
        entries.append({QStringLiteral("Terminal"), QStringLiteral("/apps/GUI/de_term"), QStringLiteral("term"), 0});
        entries.append({QStringLiteral("File Manager"), QStringLiteral("/apps/GUI/de_files"), QStringLiteral("files"), 0});
        entries.append({QStringLiteral("System Monitor"), QStringLiteral("/apps/GUI/de_qt_apps"), QStringLiteral("mon"), 1});
        entries.append({QStringLiteral("System Info"), QStringLiteral("/apps/GUI/de_qt_apps"), QStringLiteral("about"), 2});
        entries.append({QStringLiteral("QTest"), QStringLiteral("/apps/GUI/qtest"), QStringLiteral("about"), 0});
    }
    return entries;
}
