#pragma once

#include "app_catalog.h"
#include <QElapsedTimer>
#include <QList>
#include <QPixmap>
#include <QWidget>

class DesktopWindow : public QWidget {
    Q_OBJECT
public:
    explicit DesktopWindow(const QSize& screenSize, const QPixmap& wallpaper,
                           const QList<AppEntry>& apps, QWidget* parent = nullptr);

signals:
    void launchRequested(const AppEntry& app);

protected:
    void paintEvent(QPaintEvent* ev) override;
    void mousePressEvent(QMouseEvent* ev) override;
    void mouseMoveEvent(QMouseEvent* ev) override;
    void leaveEvent(QEvent* ev) override;

private:
    QRect iconRect(int idx) const;
    int hitTestIcon(const QPoint& pt) const;

    QPixmap m_wallpaper;
    QList<AppEntry> m_apps;
    int m_selected = -1;
    int m_hovered = -1;
    int m_lastClickIdx = -1;
    QElapsedTimer m_dblTimer;
};
