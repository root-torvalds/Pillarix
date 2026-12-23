#pragma once

#include <QHash>
#include <QHBoxLayout>
#include <QPushButton>
#include <QString>
#include <QWidget>
#include <cstdint>

struct TaskbarWinInfo {
    uint32_t winId = 0;
    QString title;
    bool focused = false;
    bool minimized = false;
    QPushButton* button = nullptr;
};

class TaskbarWindow : public QWidget {
    Q_OBJECT
public:
    explicit TaskbarWindow(const QSize& screenSize, QWidget* parent = nullptr);

    void onWindowEvent(uint16_t evType, uint32_t winId, int32_t stateFlags, const QString& title);
    void setMenuOpen(bool open);

signals:
    void startClicked();
    void windowClicked(uint32_t winId);

protected:
    void paintEvent(QPaintEvent* ev) override;

private:
    void updateButtonStyle(const TaskbarWinInfo& info);

    QPushButton* m_startBtn = nullptr;
    QHBoxLayout* m_tasksLayout = nullptr;
    QHash<uint32_t, TaskbarWinInfo> m_wins;
    bool m_menuOpen = false;
};
