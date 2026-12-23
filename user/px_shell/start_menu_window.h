#pragma once

#include "app_catalog.h"
#include <QList>
#include <QWidget>

class StartMenuWindow : public QWidget {
    Q_OBJECT
public:
    explicit StartMenuWindow(const QSize& screenSize, const QList<AppEntry>& apps, QWidget* parent = nullptr);

signals:
    void launchRequested(const AppEntry& app);

protected:
    void paintEvent(QPaintEvent* ev) override;
};
