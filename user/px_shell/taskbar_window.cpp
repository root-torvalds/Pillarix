#include "taskbar_window.h"
#include "shell_theme.h"
#include "../proto/px_proto.h"

#include <QIcon>
#include <QPainter>
#include <QPixmap>

static QIcon makeStartIcon() {
    QPixmap pm(24, 24);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    ShellTheme::drawVectorIcon(p, QStringLiteral("start"), QRect(0, 0, 24, 24));
    return QIcon(pm);
}

TaskbarWindow::TaskbarWindow(const QSize& screenSize, QWidget* parent)
    : QWidget(parent) {
    setWindowFlags(Qt::FramelessWindowHint);
    setAttribute(Qt::WA_OpaquePaintEvent, true);
    setGeometry(0, screenSize.height() - ShellTheme::kPanelHeight,
                screenSize.width(), ShellTheme::kPanelHeight);

    auto* root = new QHBoxLayout(this);
    root->setContentsMargins(8, 5, 10, 5);
    root->setSpacing(6);

    m_startBtn = new QPushButton(this);
    m_startBtn->setIcon(makeStartIcon());
    m_startBtn->setIconSize(QSize(22, 22));
    m_startBtn->setFixedSize(40, 34);
    m_startBtn->setCursor(Qt::PointingHandCursor);
    connect(m_startBtn, &QPushButton::clicked, this, &TaskbarWindow::startClicked);
    root->addWidget(m_startBtn);

    auto* sep = new QWidget(this);
    sep->setFixedSize(1, 22);
    sep->setStyleSheet(QStringLiteral("background: #3a424e;"));
    root->addWidget(sep);

    m_tasksLayout = new QHBoxLayout();
    m_tasksLayout->setContentsMargins(0, 0, 0, 0);
    m_tasksLayout->setSpacing(4);
    root->addLayout(m_tasksLayout);
    root->addStretch(1);

    setMenuOpen(false);
}

void TaskbarWindow::setMenuOpen(bool open) {
    m_menuOpen = open;
    QString bg = open ? QStringLiteral("rgba(61,174,233,70)") : QStringLiteral("rgba(255,255,255,14)");
    QString brd = open ? QStringLiteral("#3daee9") : QStringLiteral("transparent");
    m_startBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background: %1; border: 1px solid %2; border-radius: 6px; }"
        "QPushButton:hover { background: rgba(61,174,233,55); }"
    ).arg(bg, brd));
}

void TaskbarWindow::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), ShellTheme::panelBg());
    p.fillRect(0, 0, width(), 1, ShellTheme::panelBorder());
}

void TaskbarWindow::updateButtonStyle(const TaskbarWinInfo& info) {
    if (!info.button) return;
    if (info.focused && !info.minimized) {
        info.button->setStyleSheet(QStringLiteral(
            "QPushButton { background: rgba(61,174,233,48); color: #eff0f1;"
            " border: none; border-bottom: 2px solid #3daee9; border-radius: 5px;"
            " padding: 4px 12px; font-size: 12px; font-weight: bold; text-align: left; }"
            "QPushButton:hover { background: rgba(61,174,233,70); }"
        ));
    } else if (info.minimized) {
        info.button->setStyleSheet(QStringLiteral(
            "QPushButton { background: rgba(255,255,255,8); color: #9aa3af;"
            " border: none; border-radius: 5px;"
            " padding: 4px 12px; font-size: 12px; text-align: left; }"
            "QPushButton:hover { background: rgba(255,255,255,20); color: #eff0f1; }"
        ));
    } else {
        info.button->setStyleSheet(QStringLiteral(
            "QPushButton { background: rgba(255,255,255,14); color: #dce0e6;"
            " border: none; border-bottom: 2px solid rgba(154,163,175,90); border-radius: 5px;"
            " padding: 4px 12px; font-size: 12px; text-align: left; }"
            "QPushButton:hover { background: rgba(255,255,255,26); color: #ffffff; }"
        ));
    }
}

void TaskbarWindow::onWindowEvent(uint16_t evType, uint32_t winId, int32_t stateFlags, const QString& title) {
    if (evType == PX_WEV_REMOVE) {
        if (m_wins.contains(winId)) {
            TaskbarWinInfo info = m_wins.take(winId);
            if (info.button) {
                m_tasksLayout->removeWidget(info.button);
                info.button->deleteLater();
            }
        }
        return;
    }

    if (!m_wins.contains(winId)) {
        auto* btn = new QPushButton(this);
        btn->setMinimumWidth(110);
        btn->setMaximumWidth(210);
        btn->setFixedHeight(32);
        btn->setCursor(Qt::PointingHandCursor);
        connect(btn, &QPushButton::clicked, this, [this, winId]() {
            emit windowClicked(winId);
        });
        m_tasksLayout->addWidget(btn);
        m_wins.insert(winId, TaskbarWinInfo{winId, title, false, false, btn});
    }

    TaskbarWinInfo& info = m_wins[winId];
    if (evType == PX_WEV_ADD || evType == PX_WEV_TITLE || info.title.isEmpty()) {
        info.title = title.isEmpty() ? QStringLiteral("Window") : title;
        info.button->setText(info.title);
    }
    info.focused = (stateFlags & PX_WSTATE_FOCUSED) != 0;
    info.minimized = (stateFlags & PX_WSTATE_MINIMIZED) != 0;
    updateButtonStyle(info);
}
