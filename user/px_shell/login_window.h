#pragma once

#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPixmap>
#include <QPushButton>
#include <QWidget>

class LoginWindow : public QWidget {
    Q_OBJECT
public:
    explicit LoginWindow(const QSize& screenSize, const QPixmap& wallpaper, QWidget* parent = nullptr);

    void showAuthError(int code);
    void clearPassword();

signals:
    void authSubmitted(const QString& username, const QString& password);

protected:
    void paintEvent(QPaintEvent* ev) override;

private:
    void loadUsernames();
    void submit();

    QPixmap m_wallpaper;
    QListWidget* m_users = nullptr;
    QLineEdit* m_password = nullptr;
    QPushButton* m_signInBtn = nullptr;
    QLabel* m_status = nullptr;
};
