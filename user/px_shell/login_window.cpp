#include "login_window.h"
#include "shell_theme.h"

#include <QFile>
#include <QFrame>
#include <QPaintEvent>
#include <QPainter>
#include <QTextStream>
#include <QVBoxLayout>

LoginWindow::LoginWindow(const QSize& screenSize, const QPixmap& wallpaper, QWidget* parent)
    : QWidget(parent), m_wallpaper(wallpaper) {
    setWindowFlags(Qt::FramelessWindowHint);
    setAttribute(Qt::WA_OpaquePaintEvent, true);
    setGeometry(QRect(QPoint(0, 0), screenSize));

    auto* outer = new QVBoxLayout(this);
    outer->setAlignment(Qt::AlignCenter);

    auto* card = new QFrame(this);
    card->setFixedSize(360, 380);
    card->setStyleSheet(QStringLiteral(
        "QFrame { background: rgba(32,37,45,238); border: 1px solid #3a424e; border-radius: 14px; }"
        "QLabel { background: transparent; border: none; color: #eff0f1; }"
        "QListWidget { background: #191d24; border: 1px solid #3a424e; border-radius: 8px; padding: 4px; color: #eff0f1; font-size: 14px; }"
        "QListWidget::item { padding: 8px 10px; border-radius: 6px; }"
        "QListWidget::item:selected { background: rgba(61,174,233,70); color: #ffffff; }"
        "QLineEdit { background: #191d24; border: 1px solid #3a424e; border-radius: 8px; padding: 9px 12px; color: #eff0f1; font-size: 14px; }"
        "QLineEdit:focus { border: 1px solid #3daee9; }"
        "QPushButton { background: #3daee9; border: none; border-radius: 8px; padding: 10px; color: #ffffff; font-size: 14px; font-weight: bold; }"
        "QPushButton:hover { background: #52bcf0; }"
        "QPushButton:pressed { background: #2c98d1; }"
    ));

    auto* cl = new QVBoxLayout(card);
    cl->setContentsMargins(28, 28, 28, 24);
    cl->setSpacing(12);

    auto* title = new QLabel(QStringLiteral("Pillarix OS"), card);
    title->setAlignment(Qt::AlignCenter);
    title->setStyleSheet(QStringLiteral("font-size: 22px; font-weight: bold; color: #eff0f1;"));
    cl->addWidget(title);

    auto* sub = new QLabel(QStringLiteral("Sign in to your session"), card);
    sub->setAlignment(Qt::AlignCenter);
    sub->setStyleSheet(QStringLiteral("font-size: 13px; color: #9aa3af; margin-bottom: 4px;"));
    cl->addWidget(sub);

    m_users = new QListWidget(card);
    m_users->setMaximumHeight(110);
    cl->addWidget(m_users);

    m_password = new QLineEdit(card);
    m_password->setPlaceholderText(QStringLiteral("Password"));
    m_password->setEchoMode(QLineEdit::Password);
    connect(m_password, &QLineEdit::returnPressed, this, &LoginWindow::submit);
    cl->addWidget(m_password);

    m_signInBtn = new QPushButton(QStringLiteral("Sign In"), card);
    m_signInBtn->setCursor(Qt::PointingHandCursor);
    connect(m_signInBtn, &QPushButton::clicked, this, &LoginWindow::submit);
    cl->addWidget(m_signInBtn);

    m_status = new QLabel(card);
    m_status->setAlignment(Qt::AlignCenter);
    m_status->setStyleSheet(QStringLiteral("font-size: 12px; color: #f06b77; min-height: 18px;"));
    cl->addWidget(m_status);

    outer->addWidget(card);

    loadUsernames();
    connect(m_users, &QListWidget::currentRowChanged, this, [this]() {
        m_status->clear();
        m_password->setFocus();
    });
    m_password->setFocus();
}

void LoginWindow::loadUsernames() {
    m_users->clear();
    QFile f(QStringLiteral("/etc/users.db"));
    if (f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        QTextStream in(&f);
        while (!in.atEnd()) {
            QString line = in.readLine().trimmed();
            if (line.isEmpty() || line.startsWith(QLatin1Char('#'))) continue;
            QString uname = line.section(QLatin1Char(':'), 0, 0).trimmed();
            if (!uname.isEmpty()) m_users->addItem(uname);
        }
    }
    if (m_users->count() == 0) {
        m_users->addItem(QStringLiteral("user"));
        m_users->addItem(QStringLiteral("root"));
    }

    auto found = m_users->findItems(QStringLiteral("user"), Qt::MatchExactly);
    if (!found.isEmpty()) m_users->setCurrentItem(found.first());
    else m_users->setCurrentRow(0);
}

void LoginWindow::submit() {
    QListWidgetItem* item = m_users->currentItem();
    if (!item) return;
    QString user = item->text();
    QString pass = m_password->text();
    m_status->setStyleSheet(QStringLiteral("font-size: 12px; color: #9aa3af; min-height: 18px;"));
    m_status->setText(QStringLiteral("Signing in..."));
    m_signInBtn->setEnabled(false);
    m_password->setEnabled(false);
    emit authSubmitted(user, pass);
}

void LoginWindow::showAuthError(int code) {
    m_signInBtn->setEnabled(true);
    m_password->setEnabled(true);
    m_password->clear();
    m_password->setFocus();
    m_status->setStyleSheet(QStringLiteral("font-size: 12px; color: #f06b77; min-height: 18px;"));
    if (code < 0) {
        m_status->setText(QStringLiteral("Too many attempts. Please wait."));
    } else {
        m_status->setText(QStringLiteral("Incorrect password"));
    }
}

void LoginWindow::clearPassword() {
    m_signInBtn->setEnabled(true);
    m_password->setEnabled(true);
    m_password->clear();
    m_status->clear();
}

void LoginWindow::paintEvent(QPaintEvent* ev) {
    QPainter p(this);
    p.drawPixmap(ev->rect(), m_wallpaper, ev->rect());
}
