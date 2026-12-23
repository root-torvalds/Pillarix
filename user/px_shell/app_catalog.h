#pragma once

#include <QList>
#include <QString>

struct AppEntry {
    QString name;
    QString execPath;
    QString iconId;
    int appMode = 0; /* 0 = default, 1 = :mon, 2 = :info */
};

class AppCatalog {
public:
    static QList<AppEntry> load();
};
