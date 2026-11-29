#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPushButton>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QWidget>
#include <QtPlugin>

Q_IMPORT_PLUGIN(QPillarixIntegrationPlugin)

class QTestWindow : public QMainWindow {
public:
    QTestWindow() {
        setWindowTitle("QTest - Input & Multi-Window Tester");
        resize(640, 480);

        auto* central = new QWidget(this);
        auto* root = new QVBoxLayout(central);

        m_mouseLbl = new QLabel("Mouse: move, click L/R/M, or scroll wheel", central);
        m_keyLbl   = new QLabel("Key: press any key (CapsLock, F1-F12, Ctrl+C/V)", central);
        m_mouseLbl->setStyleSheet("font-weight: bold; color: #89b4fa;");
        m_keyLbl->setStyleSheet("font-weight: bold; color: #a6e3a1;");
        root->addWidget(m_mouseLbl);
        root->addWidget(m_keyLbl);

        // Clipboard & keyboard input test
        auto* clipRow = new QHBoxLayout();
        m_inputA = new QLineEdit(central);
        m_inputA->setPlaceholderText("Type here, test CapsLock / Ctrl+C...");
        m_inputB = new QLineEdit(central);
        m_inputB->setPlaceholderText("Paste here with Ctrl+V or Right-Click...");
        clipRow->addWidget(m_inputA);
        clipRow->addWidget(m_inputB);
        root->addLayout(clipRow);

        auto* btnRow = new QHBoxLayout();
        auto* copyBtn = new QPushButton("Copy A -> Clipboard", central);
        auto* pasteBtn = new QPushButton("Paste Clipboard -> B", central);
        auto* childBtn = new QPushButton("Open 2nd Window", central);
        auto* msgBtn = new QPushButton("Open Dialog", central);
        btnRow->addWidget(copyBtn);
        btnRow->addWidget(pasteBtn);
        btnRow->addWidget(childBtn);
        btnRow->addWidget(msgBtn);
        root->addLayout(btnRow);

        // Popup test (QComboBox)
        auto* combo = new QComboBox(central);
        combo->addItems({"Popup Item 1", "Popup Item 2", "Popup Item 3", "Popup Item 4"});
        root->addWidget(combo);

        // Scroll wheel & PageUp/PageDown test
        auto* list = new QListWidget(central);
        for (int i = 1; i <= 35; ++i) {
            list->addItem(QString("Row #%1 - wheel & PageUp/PageDown test").arg(i));
        }
        root->addWidget(list);

        QObject::connect(copyBtn, &QPushButton::clicked, [this]() {
            QApplication::clipboard()->setText(m_inputA->text());
        });
        QObject::connect(pasteBtn, &QPushButton::clicked, [this]() {
            m_inputB->setText(QApplication::clipboard()->text());
        });
        QObject::connect(childBtn, &QPushButton::clicked, []() {
            auto* w = new QWidget();
            w->setAttribute(Qt::WA_DeleteOnClose);
            w->setWindowTitle("QTest Child Window");
            w->resize(360, 180);
            auto* lay = new QVBoxLayout(w);
            lay->addWidget(new QLabel("Independent 2nd Window (try Ctrl+V here):", w));
            lay->addWidget(new QLineEdit(w));
            w->setStyleSheet("background-color: #181825; color: #cdd6f4; padding: 12px;");
            w->show();
        });
        QObject::connect(msgBtn, &QPushButton::clicked, [this]() {
            QMessageBox::information(this, "QTest Dialog", "Multi-window dialog works!");
        });

        central->setStyleSheet("background-color: #1e1e2e; color: #cdd6f4; padding: 10px;");
        setCentralWidget(central);
        qApp->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject* obj, QEvent* ev) override {
        if (ev->type() == QEvent::MouseButtonPress || ev->type() == QEvent::MouseButtonRelease) {
            auto* me = static_cast<QMouseEvent*>(ev);
            const char* btn = (me->button() == Qt::LeftButton)   ? "Left"
                            : (me->button() == Qt::RightButton)  ? "Right"
                            : (me->button() == Qt::MiddleButton) ? "Middle"
                                                                 : "Other";
            const char* act = (ev->type() == QEvent::MouseButtonPress) ? "Press" : "Release";
            m_mouseLbl->setText(QString("Mouse: %1 %2 at (%3, %4) | Wheel total: %5")
                                    .arg(btn).arg(act)
                                    .arg(static_cast<int>(me->position().x()))
                                    .arg(static_cast<int>(me->position().y()))
                                    .arg(m_wheelTotal));
        } else if (ev->type() == QEvent::Wheel) {
            auto* we = static_cast<QWheelEvent*>(ev);
            m_wheelTotal += we->angleDelta().y();
            m_mouseLbl->setText(QString("Mouse Wheel: delta=%1 | total=%2")
                                    .arg(we->angleDelta().y())
                                    .arg(m_wheelTotal));
        } else if (ev->type() == QEvent::KeyPress) {
            auto* ke = static_cast<QKeyEvent*>(ev);
            QString mods;
            if (ke->modifiers() & Qt::ControlModifier) mods += "Ctrl+";
            if (ke->modifiers() & Qt::AltModifier)     mods += "Alt+";
            if (ke->modifiers() & Qt::ShiftModifier)   mods += "Shift+";
            m_keyLbl->setText(QString("Key: %1code=0x%2 | text='%3'")
                                  .arg(mods)
                                  .arg(ke->key(), 0, 16)
                                  .arg(ke->text()));
        }
        return QMainWindow::eventFilter(obj, ev);
    }

private:
    QLabel* m_mouseLbl = nullptr;
    QLabel* m_keyLbl = nullptr;
    QLineEdit* m_inputA = nullptr;
    QLineEdit* m_inputB = nullptr;
    int m_wheelTotal = 0;
};

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    QTestWindow win;
    win.show();
    return app.exec();
}
