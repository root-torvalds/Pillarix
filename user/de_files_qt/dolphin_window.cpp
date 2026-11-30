#include "dolphin_window.h"

#include <QApplication>
#include <QDialog>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QShortcut>
#include <QStatusBar>
#include <QTimer>
#include <QToolBar>
#include <QVBoxLayout>

DolphinWindow::DolphinWindow(DeWindowIpc* ipc, QWidget* parent)
    : QMainWindow(parent), m_ipc(ipc)
{
    setWindowTitle("Dolphin - Files");
    setMinimumSize(460, 300);
    resize(840, 520);

    setupToolbar();

    m_mainSplit = new QSplitter(Qt::Horizontal, this);
    setupPlaces();

    m_centerSplit = new QSplitter(Qt::Horizontal, m_mainSplit);
    m_tabs = new QTabWidget(m_centerSplit);
    m_tabs->setTabsClosable(true);
    m_tabs->setMovable(true);

    auto* addTabBtn = new QPushButton("+", m_tabs);
    addTabBtn->setFixedSize(24, 22);
    addTabBtn->setToolTip("New Tab (Ctrl+T)");
    connect(addTabBtn, &QPushButton::clicked, this, [this]() {
        onNewTab(activePane() ? activePane()->cwd() : "/");
    });
    m_tabs->setCornerWidget(addTabBtn, Qt::TopRightCorner);

    connect(m_tabs, &QTabWidget::currentChanged, this, &DolphinWindow::onTabChanged);
    connect(m_tabs, &QTabWidget::tabCloseRequested, this, &DolphinWindow::onTabClose);

    m_centerSplit->addWidget(m_tabs);
    m_centerSplit->setStretchFactor(0, 1);

    setupInfoPanel();

    m_mainSplit->addWidget(m_places);
    m_mainSplit->addWidget(m_centerSplit);
    m_mainSplit->addWidget(m_infoPanel);
    m_mainSplit->setSizes({ 170, 470, 200 });
    m_mainSplit->setStretchFactor(1, 1);

    setCentralWidget(m_mainSplit);

    m_statusLeft = new QLabel(this);
    m_statusClip = new QLabel(this);
    m_statusClip->setStyleSheet("color: #3daee9; padding-right: 8px;");
    statusBar()->addWidget(m_statusLeft, 1);
    statusBar()->addPermanentWidget(m_statusClip);

    onNewTab("/");
    setupShortcuts();

    uint32_t tid = m_ipc ? m_ipc->theme_id : 0;
    applyBreezeStyle(tid);

    auto* timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, &DolphinWindow::onThemeTick);
    timer->start(350);
}

void DolphinWindow::setupToolbar() {
    auto* tb = addToolBar("Main");
    tb->setMovable(false);

    m_actBack = tb->addAction("< Back", this, [this]() { if (activePane()) activePane()->goBack(); });
    m_actFwd  = tb->addAction("Fwd >", this, [this]() { if (activePane()) activePane()->goForward(); });
    tb->addAction("^ Up", this, [this]() { if (activePane()) activePane()->goUp(); });
    tb->addAction("Home", this, [this]() { if (activePane()) activePane()->navigateTo("/"); });
    tb->addSeparator();

    m_actSplit = tb->addAction("Split", this, &DolphinWindow::onToggleSplit);
    m_actSplit->setCheckable(true);

    m_actView = tb->addAction("Icons", this, &DolphinWindow::onToggleViewMode);
    m_actView->setCheckable(true);

    m_actHidden = tb->addAction("Hidden", this, &DolphinWindow::onToggleHidden);
    m_actHidden->setCheckable(true);

    m_actInfo = tb->addAction("Info", this, &DolphinWindow::onToggleInfo);
    m_actInfo->setCheckable(true);
    m_actInfo->setChecked(true);
    tb->addSeparator();

    tb->addAction("+Folder", this, &DolphinWindow::onNewFolder);
    tb->addAction("+File", this, &DolphinWindow::onNewFile);
    tb->addAction("Terminal", this, &DolphinWindow::onOpenTerminal);
    tb->addAction("Refresh", this, &DolphinWindow::onRefreshAll);
    tb->addSeparator();

    m_filterEdit = new QLineEdit(this);
    m_filterEdit->setPlaceholderText("Filter (Ctrl+F)...");
    m_filterEdit->setMaximumWidth(190);
    m_filterEdit->setClearButtonEnabled(true);
    connect(m_filterEdit, &QLineEdit::textChanged, this, &DolphinWindow::onFilterChanged);
    tb->addWidget(m_filterEdit);
}

void DolphinWindow::setupPlaces() {
    m_places = new QListWidget(m_mainSplit);
    m_places->setMinimumWidth(100);
    m_places->setMaximumWidth(230);

    struct Place { const char* label; const char* path; bool isDev; };
    static const Place items[] = {
        { "Root (/)",        "/",         false },
        { "Applications",    "/apps",     false },
        { "GUI Apps",        "/apps/GUI", false },
        { "System",          "/system",   false },
        { "Drivers",         "/drivers",  false },
        { "Config",          "/config",   false },
        { "User",            "/user",     false },
        { "Ext4 Root Disk",  "/",         true  },
    };

    for (const auto& p : items) {
        PxFsEntry fake;
        fake.name = p.label;
        fake.isDir = !p.isDev;
        auto* li = new QListWidgetItem(PxFs::iconForEntry(fake), p.label);
        li->setData(Qt::UserRole, QString(p.path));
        m_places->addItem(li);
    }
    connect(m_places, &QListWidget::itemClicked, this, &DolphinWindow::onPlaceClicked);
}

void DolphinWindow::setupInfoPanel() {
    m_infoPanel = new QFrame(m_mainSplit);
    m_infoPanel->setObjectName("infoPanel");
    m_infoPanel->setMinimumWidth(130);
    m_infoPanel->setMaximumWidth(270);

    auto* vbox = new QVBoxLayout(m_infoPanel);
    vbox->setContentsMargins(12, 12, 12, 12);
    vbox->setSpacing(6);

    auto* hdr = new QLabel("INFORMATION", m_infoPanel);
    hdr->setStyleSheet("color: #95a5a6; font-weight: bold; font-size: 11px;");
    vbox->addWidget(hdr);

    m_infoIcon = new QLabel(m_infoPanel);
    m_infoIcon->setAlignment(Qt::AlignCenter);
    m_infoIcon->setFixedHeight(52);
    vbox->addWidget(m_infoIcon);

    m_infoName = new QLabel("No selection", m_infoPanel);
    m_infoName->setWordWrap(true);
    m_infoName->setAlignment(Qt::AlignCenter);
    m_infoName->setStyleSheet("font-weight: bold; font-size: 14px;");
    vbox->addWidget(m_infoName);

    m_infoType = new QLabel("", m_infoPanel);
    m_infoType->setAlignment(Qt::AlignCenter);
    m_infoType->setStyleSheet("color: #3daee9;");
    vbox->addWidget(m_infoType);

    m_infoSize = new QLabel("", m_infoPanel);
    m_infoSize->setAlignment(Qt::AlignCenter);
    m_infoSize->setStyleSheet("color: #bdc3c7;");
    vbox->addWidget(m_infoSize);

    m_infoMeta = new QLabel("", m_infoPanel);
    m_infoMeta->setAlignment(Qt::AlignCenter);
    m_infoMeta->setStyleSheet("color: #7f8c8d; font-size: 11px;");
    vbox->addWidget(m_infoMeta);

    m_infoPreview = new QLabel(m_infoPanel);
    m_infoPreview->setObjectName("infoPreview");
    m_infoPreview->setWordWrap(true);
    m_infoPreview->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    m_infoPreview->setStyleSheet("background: #1b1e20; border: 1px solid #42484f; border-radius: 4px; padding: 6px; color: #bdc3c7;");
    vbox->addWidget(m_infoPreview, 1);
}

void DolphinWindow::setupShortcuts() {
    new QShortcut(QKeySequence("Ctrl+T"), this, [this]() {
        onNewTab(activePane() ? activePane()->cwd() : "/");
    });
    new QShortcut(QKeySequence("Ctrl+W"), this, [this]() {
        if (m_tabs->count() > 1) onTabClose(m_tabs->currentIndex());
    });
    new QShortcut(QKeySequence("Ctrl+F"), this, [this]() {
        m_filterEdit->setFocus();
        m_filterEdit->selectAll();
    });
    new QShortcut(QKeySequence("Ctrl+L"), this, [this]() {
        if (activePane()) activePane()->focusAddressEdit();
    });
    new QShortcut(QKeySequence("Ctrl+A"), this, [this]() {
        if (activePane()) activePane()->selectAll();
    });
    new QShortcut(QKeySequence("Ctrl+Shift+N"), this, [this]() { onNewFolder(); });
    new QShortcut(QKeySequence("F3"), this, [this]() { onToggleSplit(); });
    new QShortcut(QKeySequence("F5"), this, [this]() { onRefreshAll(); });
    new QShortcut(QKeySequence("F2"), this, [this]() {
        if (activePane() && !activePane()->selectedPath().isEmpty())
            onPaneAction("rename", activePane()->selectedPath());
    });
    new QShortcut(QKeySequence("Delete"), this, [this]() {
        if (activePane() && !activePane()->selectedPaths().isEmpty())
            onPaneAction("delete", activePane()->selectedPath());
    });
    new QShortcut(QKeySequence("Ctrl+C"), this, [this]() {
        if (activePane() && !activePane()->selectedPaths().isEmpty())
            onPaneAction("copy", activePane()->selectedPath());
    });
    new QShortcut(QKeySequence("Ctrl+X"), this, [this]() {
        if (activePane() && !activePane()->selectedPaths().isEmpty())
            onPaneAction("cut", activePane()->selectedPath());
    });
    new QShortcut(QKeySequence("Ctrl+V"), this, [this]() {
        if (activePane()) onPaneAction("paste", activePane()->cwd());
    });
}

DolphinPane* DolphinWindow::currentTabPane() const {
    return qobject_cast<DolphinPane*>(m_tabs->currentWidget());
}

DolphinPane* DolphinWindow::activePane() const {
    if (m_splitMode && m_activePane == m_rightPane) return m_rightPane;
    return currentTabPane();
}

void DolphinWindow::onPlaceClicked(QListWidgetItem* item) {
    if (!item || !activePane()) return;
    activePane()->navigateTo(item->data(Qt::UserRole).toString(), true);
}

void DolphinWindow::onNewTab(const QString& path) {
    auto* pane = new DolphinPane(path, m_tabs);
    pane->setShowHidden(m_showHidden);
    pane->setViewMode(m_iconsMode ? DolphinPane::IconsMode : DolphinPane::DetailsMode);
    if (!m_filterEdit->text().isEmpty()) pane->setFilter(m_filterEdit->text());

    int idx = m_tabs->addTab(pane, PxFs::baseName(path));
    m_tabs->setCurrentIndex(idx);
    m_activePane = pane;
    pane->setFocusedStyle(true);
    if (m_splitMode && m_rightPane) m_rightPane->setFocusedStyle(false);

    connect(pane, &DolphinPane::pathChanged, this, [this, pane](const QString& p) {
        int ti = m_tabs->indexOf(pane);
        if (ti >= 0) m_tabs->setTabText(ti, PxFs::baseName(p));
        onUpdateInfoAndStatus();
    });
    connect(pane, &DolphinPane::activated, this, [this, pane]() {
        m_activePane = pane;
        pane->setFocusedStyle(true);
        if (m_splitMode && m_rightPane) m_rightPane->setFocusedStyle(false);
        onUpdateInfoAndStatus();
    });
    connect(pane, &DolphinPane::selectionChanged, this, &DolphinWindow::onUpdateInfoAndStatus);
    connect(pane, &DolphinPane::openInNewTabRequested, this, &DolphinWindow::onNewTab);
    connect(pane, &DolphinPane::contextActionRequested, this, &DolphinWindow::onPaneAction);
    connect(pane, &DolphinPane::statusMessage, this, [this](const QString& m) {
        statusBar()->showMessage(m, 3000);
    });
    onUpdateInfoAndStatus();
}

void DolphinWindow::onTabChanged(int) {
    m_activePane = currentTabPane();
    if (m_activePane) m_activePane->setFocusedStyle(true);
    if (m_splitMode && m_rightPane) m_rightPane->setFocusedStyle(false);
    onUpdateInfoAndStatus();
}

void DolphinWindow::onTabClose(int index) {
    if (m_tabs->count() <= 1) return;
    QWidget* w = m_tabs->widget(index);
    m_tabs->removeTab(index);
    delete w;
    m_activePane = currentTabPane();
    onUpdateInfoAndStatus();
}

void DolphinWindow::onToggleSplit() {
    m_splitMode = !m_splitMode;
    m_actSplit->setChecked(m_splitMode);
    if (m_splitMode) {
        if (!m_rightPane) {
            m_rightPane = new DolphinPane(currentTabPane() ? currentTabPane()->cwd() : "/", m_centerSplit);
            connect(m_rightPane, &DolphinPane::activated, this, [this]() {
                m_activePane = m_rightPane;
                if (currentTabPane()) currentTabPane()->setFocusedStyle(false);
                m_rightPane->setFocusedStyle(true);
                onUpdateInfoAndStatus();
            });
            connect(m_rightPane, &DolphinPane::selectionChanged, this, &DolphinWindow::onUpdateInfoAndStatus);
            connect(m_rightPane, &DolphinPane::pathChanged, this, &DolphinWindow::onUpdateInfoAndStatus);
            connect(m_rightPane, &DolphinPane::openInNewTabRequested, this, &DolphinWindow::onNewTab);
            connect(m_rightPane, &DolphinPane::contextActionRequested, this, &DolphinWindow::onPaneAction);
            connect(m_rightPane, &DolphinPane::statusMessage, this, [this](const QString& m) {
                statusBar()->showMessage(m, 3000);
            });
            m_centerSplit->addWidget(m_rightPane);
            m_centerSplit->setStretchFactor(1, 1);
        } else if (currentTabPane()) {
            m_rightPane->navigateTo(currentTabPane()->cwd(), false);
        }
        m_rightPane->setVisible(true);
        m_rightPane->setShowHidden(m_showHidden);
        m_rightPane->setViewMode(m_iconsMode ? DolphinPane::IconsMode : DolphinPane::DetailsMode);
        m_rightPane->setFilter(m_filterEdit->text());
    } else {
        if (m_rightPane) m_rightPane->setVisible(false);
        m_activePane = currentTabPane();
        if (m_activePane) m_activePane->setFocusedStyle(true);
    }
    onUpdateInfoAndStatus();
}

void DolphinWindow::onToggleViewMode() {
    m_iconsMode = !m_iconsMode;
    m_actView->setChecked(m_iconsMode);
    auto mode = m_iconsMode ? DolphinPane::IconsMode : DolphinPane::DetailsMode;
    for (int i = 0; i < m_tabs->count(); i++) {
        if (auto* p = qobject_cast<DolphinPane*>(m_tabs->widget(i))) p->setViewMode(mode);
    }
    if (m_rightPane) m_rightPane->setViewMode(mode);
}

void DolphinWindow::onToggleHidden(bool checked) {
    m_showHidden = checked;
    for (int i = 0; i < m_tabs->count(); i++) {
        if (auto* p = qobject_cast<DolphinPane*>(m_tabs->widget(i))) p->setShowHidden(checked);
    }
    if (m_rightPane) m_rightPane->setShowHidden(checked);
    onUpdateInfoAndStatus();
}

void DolphinWindow::onToggleInfo(bool checked) {
    m_infoPanel->setVisible(checked);
}

void DolphinWindow::onFilterChanged(const QString& text) {
    for (int i = 0; i < m_tabs->count(); i++) {
        if (auto* p = qobject_cast<DolphinPane*>(m_tabs->widget(i))) p->setFilter(text);
    }
    if (m_splitMode && m_rightPane) m_rightPane->setFilter(text);
    onUpdateInfoAndStatus();
}

void DolphinWindow::onNewFolder() {
    DolphinPane* p = activePane();
    if (!p) return;
    bool ok = false;
    QString name = QInputDialog::getText(this, "New Folder", "Folder name:", QLineEdit::Normal, "", &ok);
    if (!ok || name.trimmed().isEmpty()) return;
    bool created = PxFs::mkdir(PxFs::joinPath(p->cwd(), name.trimmed()));
    statusBar()->showMessage(created ? "Folder created" : "Failed to create folder", 3000);
    onRefreshAll();
}

void DolphinWindow::onNewFile() {
    DolphinPane* p = activePane();
    if (!p) return;
    bool ok = false;
    QString name = QInputDialog::getText(this, "New File", "File name:", QLineEdit::Normal, "", &ok);
    if (!ok || name.trimmed().isEmpty()) return;
    bool created = PxFs::writeFile(PxFs::joinPath(p->cwd(), name.trimmed()), QByteArray());
    statusBar()->showMessage(created ? "File created" : "Failed to create file", 3000);
    onRefreshAll();
}

void DolphinWindow::onRefreshAll() {
    for (int i = 0; i < m_tabs->count(); i++) {
        if (auto* p = qobject_cast<DolphinPane*>(m_tabs->widget(i))) p->refresh();
    }
    if (m_splitMode && m_rightPane) m_rightPane->refresh();
    onUpdateInfoAndStatus();
}

void DolphinWindow::onOpenTerminal() {
    int tid = PxFs::launchApp("/apps/GUI/de_term");
    statusBar()->showMessage(tid >= 0 ? "Terminal launched" : "Failed to launch terminal", 3000);
}

void DolphinWindow::doPaste(const QString& destDir) {
    if (m_clipOp == ClipNone || m_clipPaths.isEmpty()) return;
    int okCount = 0;
    for (const QString& src : m_clipPaths) {
        QString dst = PxFs::joinPath(destDir, PxFs::baseName(src));
        bool ok = (m_clipOp == ClipCut) ? PxFs::moveItem(src, dst) : PxFs::copyRecursive(src, dst);
        if (ok) okCount++;
    }
    if (okCount == m_clipPaths.size() && m_clipOp == ClipCut) {
        m_clipOp = ClipNone;
        m_clipPaths.clear();
    }
    statusBar()->showMessage(okCount > 0 ? QString("Pasted %1 item(s)").arg(okCount) : "Paste failed", 3000);
    onRefreshAll();
}

void DolphinWindow::onPaneAction(const QString& action, const QString& targetPath) {
    DolphinPane* p = activePane();
    if (!p) return;

    if (action == "terminal") {
        onOpenTerminal();
    } else if (action == "copy") {
        m_clipOp = ClipCopy;
        m_clipPaths = p->selectedPaths();
        if (m_clipPaths.isEmpty() && !targetPath.isEmpty()) m_clipPaths << targetPath;
        onUpdateInfoAndStatus();
    } else if (action == "cut") {
        m_clipOp = ClipCut;
        m_clipPaths = p->selectedPaths();
        if (m_clipPaths.isEmpty() && !targetPath.isEmpty()) m_clipPaths << targetPath;
        onUpdateInfoAndStatus();
    } else if (action == "paste") {
        doPaste(p->cwd());
    } else if (action == "duplicate") {
        bool ok = PxFs::duplicateItem(targetPath);
        statusBar()->showMessage(ok ? "Duplicated" : "Duplicate failed", 3000);
        onRefreshAll();
    } else if (action == "rename") {
        bool ok = false;
        QString curName = PxFs::baseName(targetPath);
        QString next = QInputDialog::getText(this, "Rename", "New name:", QLineEdit::Normal, curName, &ok);
        if (ok && !next.trimmed().isEmpty() && next.trimmed() != curName) {
            QString dst = PxFs::joinPath(PxFs::parentPath(targetPath), next.trimmed());
            bool moved = PxFs::moveItem(targetPath, dst);
            statusBar()->showMessage(moved ? "Renamed" : "Rename failed", 3000);
            onRefreshAll();
        }
    } else if (action == "delete") {
        QStringList targets = p->selectedPaths();
        if (targets.isEmpty() && !targetPath.isEmpty()) targets << targetPath;
        if (targets.isEmpty()) return;

        QString prompt = (targets.size() == 1)
            ? ("Delete \"" + PxFs::baseName(targets.first()) + "\"?")
            : QString("Delete %1 selected items?").arg(targets.size());
        auto ans = QMessageBox::question(this, "Confirm Delete", prompt, QMessageBox::Yes | QMessageBox::No);
        if (ans == QMessageBox::Yes) {
            int okCount = 0;
            for (const QString& t : targets) {
                if (PxFs::removeRecursive(t)) okCount++;
            }
            statusBar()->showMessage(okCount > 0 ? QString("Deleted %1 item(s)").arg(okCount) : "Delete failed", 3000);
            onRefreshAll();
        }
    } else if (action == "properties") {
        showPropertiesDialog(targetPath);
    } else if (action == "preview") {
        showPreviewDialog(targetPath);
    }
}

void DolphinWindow::showPreviewDialog(const QString& path) {
    QDialog dlg(this);
    dlg.setWindowTitle(PxFs::baseName(path));
    dlg.resize(580, 400);
    auto* lay = new QVBoxLayout(&dlg);
    auto* edit = new QPlainTextEdit(&dlg);
    edit->setReadOnly(true);
    edit->setPlainText(QString::fromUtf8(PxFs::readFile(path, 65536)));
    lay->addWidget(edit);
    auto* closeBtn = new QPushButton("Close", &dlg);
    connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
    lay->addWidget(closeBtn, 0, Qt::AlignRight);
    dlg.exec();
}

void DolphinWindow::showPropertiesDialog(const QString& path) {
    PxFsEntry ent;
    bool ok = PxFs::statEntry(path, ent);
    bool isD = ok ? ent.isDir : PxFs::isDir(path);
    QString details = "Name: " + PxFs::baseName(path) +
                      "\nPath: " + path +
                      "\nType: " + (ok ? PxFs::fileTypeLabel(ent) : (isD ? "Folder" : "File"));
    if (ok) {
        details += "\nPermissions: " + PxFs::formatPermissions(ent.mode, isD);
        details += "\nModified: " + PxFs::formatTime(ent.mtime);
    }
    if (!isD) {
        details += "\nSize: " + PxFs::formatSize(ent.size) +
                   " (" + QString::number(ent.size) + " bytes)";
    } else {
        details += "\nItems: " + QString::number(PxFs::listDir(path).size());
    }
    QMessageBox::information(this, "Properties", details);
}

void DolphinWindow::onUpdateInfoAndStatus() {
    DolphinPane* p = activePane();
    if (!p) return;

    m_actBack->setEnabled(p->canGoBack());
    m_actFwd->setEnabled(p->canGoForward());

    int selCount = p->selectedPaths().size();
    QString st = QString("%1 folders, %2 files (%3)")
        .arg(p->folderCount()).arg(p->fileCount()).arg(PxFs::formatSize(p->totalBytes()));
    if (selCount > 1) {
        st += QString("  |  %1 selected").arg(selCount);
    }
    m_statusLeft->setText(st);

    if (m_clipOp == ClipCopy && !m_clipPaths.isEmpty()) {
        m_statusClip->setText(m_clipPaths.size() == 1
            ? ("Clipboard: Copy (" + PxFs::baseName(m_clipPaths.first()) + ")")
            : QString("Clipboard: Copy (%1 items)").arg(m_clipPaths.size()));
    } else if (m_clipOp == ClipCut && !m_clipPaths.isEmpty()) {
        m_statusClip->setText(m_clipPaths.size() == 1
            ? ("Clipboard: Cut (" + PxFs::baseName(m_clipPaths.first()) + ")")
            : QString("Clipboard: Cut (%1 items)").arg(m_clipPaths.size()));
    } else {
        m_statusClip->clear();
    }

    const PxFsEntry* ent = p->selectedEntry();
    if (!ent) {
        m_infoIcon->clear();
        m_infoName->setText(PxFs::baseName(p->cwd()));
        m_infoType->setText("Current Folder");
        m_infoSize->setText(QString::number(p->itemCount()) + " items");
        m_infoMeta->clear();
        m_infoPreview->clear();
        return;
    }

    m_infoIcon->setPixmap(PxFs::iconForEntry(*ent).pixmap(48, 48));
    m_infoName->setText(ent->name);
    m_infoType->setText(PxFs::fileTypeLabel(*ent));
    m_infoMeta->setText(PxFs::formatPermissions(ent->mode, ent->isDir) + "  " + PxFs::formatTime(ent->mtime));

    if (ent->isDir) {
        m_infoSize->setText("Folder");
        m_infoPreview->clear();
    } else if (ent->name.endsWith(".plx") || ent->name.endsWith(".elf") || ent->name.endsWith(".bin")) {
        m_infoSize->setText(PxFs::formatSize(ent->size));
        m_infoPreview->clear();
    } else {
        m_infoSize->setText(PxFs::formatSize(ent->size));
        QByteArray head = PxFs::readFile(PxFs::joinPath(p->cwd(), ent->name), 1024);
        m_infoPreview->setText(QString::fromUtf8(head));
    }
}

void DolphinWindow::applyBreezeStyle(uint32_t themeId) {
    m_lastTheme = themeId;
    QString accent = "#3daee9";
    QString bg = "#232629";
    QString view = "#1b1e20";
    QString side = "#1e2124";
    QString border = "#42484f";

    if (themeId == 1) { accent = "#4094f5"; bg = "#1c212b"; view = "#171b23"; side = "#1a1f29"; border = "#384050"; }
    else if (themeId == 2) { accent = "#da4453"; bg = "#1d181c"; view = "#161215"; side = "#1a1519"; border = "#44343c"; }

    qApp->setStyleSheet(QString(
        "QMainWindow, QWidget { background: %1; color: #eff0f1; font-size: 13px; }"
        "QToolBar { background: #2a2e32; border-bottom: 1px solid %5; spacing: 4px; padding: 4px; }"
        "QToolButton { background: #31363b; color: #eff0f1; border: 1px solid %5; border-radius: 4px; padding: 4px 8px; }"
        "QToolButton:hover { border-color: %4; }"
        "QToolButton:checked { background: #2e5676; border-color: %4; }"
        "QListWidget, QTreeWidget { background: %2; color: #eff0f1; border: 1px solid %5; alternate-background-color: #1f2225; }"
        "QHeaderView::section { background: #2a2e32; color: #bdc3c7; padding: 4px 8px; border: none; border-bottom: 1px solid %5; }"
        "QListWidget::item:selected, QTreeWidget::item:selected { background: %4; color: #ffffff; }"
        "QLineEdit { background: %2; color: #eff0f1; border: 1px solid %5; border-radius: 4px; padding: 4px 8px; }"
        "QLineEdit:focus { border-color: %4; }"
        "QPushButton#crumbBtn { padding: 2px 6px; border-radius: 3px; color: #eff0f1; border: none; background: transparent; }"
        "QPushButton#crumbBtn:hover { background: %4; color: #ffffff; }"
        "QLabel#crumbSep { color: #7f8c8d; padding: 0 2px; }"
        "QTabWidget::pane { border: none; }"
        "QTabBar::tab { background: #2a2e32; color: #bdc3c7; padding: 6px 14px; border-top-left-radius: 4px; border-top-right-radius: 4px; margin-right: 2px; }"
        "QTabBar::tab:selected { background: %1; color: #ffffff; border-top: 2px solid %4; }"
        "QFrame#infoPanel { background: %3; border-left: 1px solid %5; }"
        "QStatusBar { background: #2a2e32; color: #bdc3c7; border-top: 1px solid %5; }"
        "QMenu { background: #2a2e32; color: #eff0f1; border: 1px solid %4; }"
        "QMenu::item:selected { background: %4; }"
    ).arg(bg, view, side, accent, border));
}

void DolphinWindow::onThemeTick() {
    if (m_ipc && m_ipc->theme_id != m_lastTheme) {
        applyBreezeStyle(m_ipc->theme_id);
    }
}
