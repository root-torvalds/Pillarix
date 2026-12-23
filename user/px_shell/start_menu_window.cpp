#include "start_menu_window.h"
#include "shell_theme.h"

#include <QIcon>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPushButton>
#include <QVBoxLayout>

static QIcon makeAppIcon(const QString& iconId) {
    QPixmap pm(24, 24);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    ShellTheme::drawVectorIcon(p, iconId, QRect(0, 0, 24, 24));
    return QIcon(pm);
}

StartMenuWindow::StartMenuWindow(const QSize& screenSize, const QList<AppEntry>& apps, QWidget* parent)
    : QWidget(parent) {
    setWindowFlags(Qt::FramelessWindowHint);
    setAttribute(Qt::WA_TranslucentBackground, true);

    constexpr int kMenuW = 240;
    constexpr int kItemH = 38;
    constexpr int kPad = 8;
    int menuH = kPad * 2 + qMax(1, static_cast<int>(apps.size())) * (kItemH + 2);
    setGeometry(8, screenSize.height() - ShellTheme::kPanelHeight - menuH - 6, kMenuW, menuH);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(kPad, kPad, kPad, kPad);
    layout->setSpacing(2);

    for (const AppEntry& app : apps) {
        auto* btn = new QPushButton(app.name, this);
        btn->setIcon(makeAppIcon(app.iconId));
        btn->setIconSize(QSize(22, 22));
        btn->setFixedHeight(kItemH);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setStyleSheet(QStringLiteral(
            "QPushButton { background: transparent; color: #eff0f1; border: none;"
            " border-radius: 6px; padding: 6px 10px; font-size: 13px; text-align: left; }"
            "QPushButton:hover { background: rgba(61,174,233,60); }"
            "QPushButton:pressed { background: rgba(61,174,233,95); }"
        ));
        connect(btn, &QPushButton::clicked, this, [this, app]() {
            emit launchRequested(app);
        });
        layout->addWidget(btn);
    }
}

void StartMenuWindow::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    p.setBrush(ShellTheme::cardBg());
    p.setPen(QPen(ShellTheme::panelBorder(), 1.0));
    p.drawRoundedRect(r, 10, 10);
}
