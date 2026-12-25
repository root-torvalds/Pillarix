#include "dolphin_pane.h"

#include <QAbstractItemView>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QVBoxLayout>
#include <algorithm>

namespace {

class SizeTreeItem : public QTreeWidgetItem {
public:
    using QTreeWidgetItem::QTreeWidgetItem;
    bool operator<(const QTreeWidgetItem& other) const override {
        auto* tw = treeWidget();
        int col = tw ? tw->sortColumn() : 0;
        Qt::SortOrder order = tw ? tw->header()->sortIndicatorOrder() : Qt::AscendingOrder;

        bool dirA = data(0, Qt::UserRole + 1).toBool();
        bool dirB = other.data(0, Qt::UserRole + 1).toBool();
        if (dirA != dirB) {
            return (order == Qt::AscendingOrder) ? dirA : !dirA;
        }
        if (col == 1) {
            return data(1, Qt::UserRole).toULongLong() < other.data(1, Qt::UserRole).toULongLong();
        }
        if (col == 3) {
            return data(3, Qt::UserRole).toLongLong() < other.data(3, Qt::UserRole).toLongLong();
        }
        return text(col).compare(other.text(col), Qt::CaseInsensitive) < 0;
    }
};

} // пространство имён

DolphinPane::DolphinPane(const QString& initialPath, QWidget* parent)
    : QWidget(parent)
{
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(4);

    auto* navRow = new QWidget(this);
    auto* navLay = new QHBoxLayout(navRow);
    navLay->setContentsMargins(0, 0, 0, 0);
    navLay->setSpacing(4);

    m_crumbBar = new QWidget(navRow);
    m_crumbBar->setObjectName("crumbBar");
    m_crumbLayout = new QHBoxLayout(m_crumbBar);
    m_crumbLayout->setContentsMargins(4, 2, 4, 2);
    m_crumbLayout->setSpacing(2);

    m_addrEdit = new QLineEdit(navRow);
    m_addrEdit->setVisible(false);
    m_addrEdit->setPlaceholderText("Enter path (e.g. /apps/GUI)...");
    connect(m_addrEdit, &QLineEdit::returnPressed, this, &DolphinPane::onAddressEntered);

    m_editBtn = new QPushButton("Path", navRow);
    m_editBtn->setFixedWidth(48);
    m_editBtn->setToolTip("Edit path (Ctrl+L)");
    connect(m_editBtn, &QPushButton::clicked, this, &DolphinPane::toggleAddressEdit);

    navLay->addWidget(m_crumbBar, 1);
    navLay->addWidget(m_addrEdit, 1);
    navLay->addWidget(m_editBtn);
    root->addWidget(navRow);

    m_stack = new QStackedWidget(this);

    m_tree = new QTreeWidget(m_stack);
    m_tree->setColumnCount(4);
    m_tree->setHeaderLabels({ "Name", "Size", "Type", "Modified" });
    m_tree->setRootIsDecorated(false);
    m_tree->setAlternatingRowColors(true);
    m_tree->setSortingEnabled(true);
    m_tree->sortByColumn(0, Qt::AscendingOrder);
    m_tree->setIconSize(QSize(20, 20));
    m_tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_tree->setUniformRowHeights(true);
    m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_tree->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_tree->header()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
    m_tree->installEventFilter(this);

    m_stack->addWidget(m_tree);
    root->addWidget(m_stack, 1);

    connect(m_tree, &QTreeWidget::itemDoubleClicked, this, &DolphinPane::onTreeActivated);
    connect(m_tree, &QTreeWidget::itemSelectionChanged, this, &DolphinPane::onSelectionSync);
    connect(m_tree, &QTreeWidget::customContextMenuRequested, this, &DolphinPane::onContextMenu);

    navigateTo(initialPath, true);
}

bool DolphinPane::eventFilter(QObject* obj, QEvent* ev) {
    if ((obj == m_tree || obj == m_icons) && ev->type() == QEvent::KeyPress) {
        auto* ke = static_cast<QKeyEvent*>(ev);
        if (ke->key() == Qt::Key_Backspace) {
            goUp();
            return true;
        }
        if (ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter) {
            if (const PxFsEntry* ent = selectedEntry()) {
                openEntry(*ent);
                return true;
            }
        }
        if ((ke->modifiers() & Qt::AltModifier) && ke->key() == Qt::Key_Left) {
            goBack();
            return true;
        }
        if ((ke->modifiers() & Qt::AltModifier) && ke->key() == Qt::Key_Right) {
            goForward();
            return true;
        }
    }
    return QWidget::eventFilter(obj, ev);
}

void DolphinPane::navigateTo(const QString& path, bool recordHistory) {
    QString target = path.isEmpty() ? "/" : path;
    if (target.size() > 1 && target.endsWith('/')) target.chop(1);

    m_cwd = target;
    m_addrEdit->setText(m_cwd);
    if (recordHistory) {
        while (m_history.size() > m_histPos + 1) m_history.removeLast();
        m_history.push_back(m_cwd);
        m_histPos = m_history.size() - 1;
    }
    rebuildBreadcrumbs();
    refresh();
    emit pathChanged(m_cwd);
}

void DolphinPane::goBack() {
    if (!canGoBack()) return;
    m_histPos--;
    navigateTo(m_history[m_histPos], false);
}

void DolphinPane::goForward() {
    if (!canGoForward()) return;
    m_histPos++;
    navigateTo(m_history[m_histPos], false);
}

void DolphinPane::goUp() {
    QString p = PxFs::parentPath(m_cwd);
    if (p != m_cwd) navigateTo(p, true);
}

void DolphinPane::refresh() {
    m_entries = PxFs::listDir(m_cwd);
    std::sort(m_entries.begin(), m_entries.end(), [](const PxFsEntry& a, const PxFsEntry& b) {
        if (a.isDir != b.isDir) return a.isDir;
        return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });
    populateViews();
}

void DolphinPane::setFilter(const QString& text) {
    m_filter = text;
    populateViews();
}

void DolphinPane::setShowHidden(bool show) {
    m_showHidden = show;
    populateViews();
}

void DolphinPane::setViewMode(ViewMode mode) {
    m_viewMode = mode;
    if (mode == IconsMode && !m_icons) {
        m_icons = new QListWidget(m_stack);
        m_icons->setViewMode(QListView::IconMode);
        m_icons->setResizeMode(QListView::Adjust);
        m_icons->setMovement(QListView::Static);
        m_icons->setSelectionMode(QAbstractItemView::ExtendedSelection);
        m_icons->setIconSize(QSize(40, 40));
        m_icons->setGridSize(QSize(96, 78));
        m_icons->setWordWrap(true);
        m_icons->setContextMenuPolicy(Qt::CustomContextMenu);
        m_icons->installEventFilter(this);
        m_stack->addWidget(m_icons);
        connect(m_icons, &QListWidget::itemDoubleClicked, this, &DolphinPane::onListActivated);
        connect(m_icons, &QListWidget::itemSelectionChanged, this, &DolphinPane::onSelectionSync);
        connect(m_icons, &QListWidget::customContextMenuRequested, this, &DolphinPane::onContextMenu);
    }
    m_stack->setCurrentIndex(mode == DetailsMode ? 0 : 1);
    populateViews();
}

void DolphinPane::setFocusedStyle(bool active) {
    m_stack->setStyleSheet(active
        ? "QTreeWidget, QListWidget { border: 1px solid #3daee9; }"
        : "QTreeWidget, QListWidget { border: 1px solid #4d545d; }");
}

void DolphinPane::toggleAddressEdit() {
    bool editing = !m_addrEdit->isVisible();
    m_addrEdit->setVisible(editing);
    m_crumbBar->setVisible(!editing);
    if (editing) {
        m_addrEdit->setText(m_cwd);
        m_addrEdit->setFocus();
        m_addrEdit->selectAll();
    }
}

void DolphinPane::focusAddressEdit() {
    m_addrEdit->setVisible(true);
    m_crumbBar->setVisible(false);
    m_addrEdit->setText(m_cwd);
    m_addrEdit->setFocus();
    m_addrEdit->selectAll();
}

void DolphinPane::selectAll() {
    if (m_viewMode == DetailsMode && m_tree) {
        m_tree->selectAll();
    } else if (m_icons) {
        m_icons->selectAll();
    }
}

void DolphinPane::onAddressEntered() {
    QString target = m_addrEdit->text().trimmed();
    m_addrEdit->setVisible(false);
    m_crumbBar->setVisible(true);
    if (!target.isEmpty() && PxFs::isDir(target)) {
        navigateTo(target, true);
    } else {
        emit statusMessage("Directory not found: " + target);
    }
}

void DolphinPane::rebuildBreadcrumbs() {
    while (QLayoutItem* item = m_crumbLayout->takeAt(0)) {
        if (item->widget()) item->widget()->deleteLater();
        delete item;
    }

    auto addCrumb = [this](const QString& label, const QString& fullPath) {
        auto* btn = new QPushButton(label, m_crumbBar);
        btn->setFlat(true);
        btn->setObjectName("crumbBtn");
        connect(btn, &QPushButton::clicked, this, [this, fullPath]() {
            navigateTo(fullPath, true);
        });
        m_crumbLayout->addWidget(btn);
    };

    addCrumb("/", "/");
    if (m_cwd != "/") {
        const QStringList parts = m_cwd.split('/', Qt::SkipEmptyParts);
        QString accum;
        for (const QString& seg : parts) {
            accum += "/" + seg;
            auto* sep = new QLabel(">", m_crumbBar);
            sep->setObjectName("crumbSep");
            m_crumbLayout->addWidget(sep);
            addCrumb(seg, accum);
        }
    }
    m_crumbLayout->addStretch(1);
}

void DolphinPane::populateViews() {
    m_tree->setSortingEnabled(false);
    m_tree->clear();
    if (m_icons) m_icons->clear();
    m_folders = 0;
    m_files = 0;
    m_totalBytes = 0;

    for (int i = 0; i < m_entries.size(); i++) {
        const PxFsEntry& ent = m_entries[i];
        if (!m_showHidden && ent.name.startsWith('.')) continue;
        if (!m_filter.isEmpty() && !ent.name.contains(m_filter, Qt::CaseInsensitive)) continue;

        if (ent.isDir) m_folders++;
        else { m_files++; m_totalBytes += ent.size; }

        QIcon ic = PxFs::iconForEntry(ent);

        if (m_viewMode == DetailsMode) {
            auto* ti = new SizeTreeItem();
            ti->setText(0, ent.name);
            ti->setIcon(0, ic);
            ti->setData(0, Qt::UserRole, i);
            ti->setData(0, Qt::UserRole + 1, ent.isDir);
            ti->setText(1, ent.isDir ? "<DIR>" : PxFs::formatSize(ent.size));
            ti->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
            ti->setData(1, Qt::UserRole, static_cast<qulonglong>(ent.size));
            ti->setText(2, PxFs::fileTypeLabel(ent));
            ti->setText(3, PxFs::formatTime(ent.mtime));
            ti->setData(3, Qt::UserRole, static_cast<qlonglong>(ent.mtime));
            m_tree->addTopLevelItem(ti);
        } else if (m_icons) {
            auto* li = new QListWidgetItem(ic, ent.name);
            li->setData(Qt::UserRole, i);
            m_icons->addItem(li);
        }
    }
    m_tree->setSortingEnabled(true);
    emit selectionChanged();
}

const PxFsEntry* DolphinPane::selectedEntry() const {
    int idx = -1;
    if (m_viewMode == DetailsMode) {
        auto* item = m_tree->currentItem();
        if (item) idx = item->data(0, Qt::UserRole).toInt();
    } else if (m_icons) {
        auto* item = m_icons->currentItem();
        if (item) idx = item->data(Qt::UserRole).toInt();
    }
    if (idx >= 0 && idx < m_entries.size()) return &m_entries[idx];
    return nullptr;
}

QString DolphinPane::selectedPath() const {
    const PxFsEntry* ent = selectedEntry();
    return ent ? PxFs::joinPath(m_cwd, ent->name) : QString();
}

QStringList DolphinPane::selectedPaths() const {
    QStringList res;
    if (m_viewMode == DetailsMode && m_tree) {
        const auto items = m_tree->selectedItems();
        for (QTreeWidgetItem* item : items) {
            int idx = item->data(0, Qt::UserRole).toInt();
            if (idx >= 0 && idx < m_entries.size()) {
                res.append(PxFs::joinPath(m_cwd, m_entries[idx].name));
            }
        }
    } else if (m_icons) {
        const auto items = m_icons->selectedItems();
        for (QListWidgetItem* item : items) {
            int idx = item->data(Qt::UserRole).toInt();
            if (idx >= 0 && idx < m_entries.size()) {
                res.append(PxFs::joinPath(m_cwd, m_entries[idx].name));
            }
        }
    }
    if (res.isEmpty()) {
        QString single = selectedPath();
        if (!single.isEmpty()) res.append(single);
    }
    return res;
}

void DolphinPane::openEntry(const PxFsEntry& ent) {
    QString full = PxFs::joinPath(m_cwd, ent.name);
    if (ent.isDir || PxFs::isDir(full)) {
        navigateTo(full, true);
        return;
    }
    if (ent.name.endsWith(".plx") || ent.name.endsWith(".elf") || (ent.mode & 0111)) {
        int tid = PxFs::launchApp(full);
        emit statusMessage(tid >= 0 ? ("Launched " + ent.name) : ("Failed to launch " + ent.name));
        return;
    }
    emit contextActionRequested("preview", full);
}

void DolphinPane::onTreeActivated(QTreeWidgetItem* item, int) {
    if (!item) return;
    int idx = item->data(0, Qt::UserRole).toInt();
    if (idx >= 0 && idx < m_entries.size()) openEntry(m_entries[idx]);
}

void DolphinPane::onListActivated(QListWidgetItem* item) {
    if (!item) return;
    int idx = item->data(Qt::UserRole).toInt();
    if (idx >= 0 && idx < m_entries.size()) openEntry(m_entries[idx]);
}

void DolphinPane::onSelectionSync() {
    emit activated();
    emit selectionChanged();
}

void DolphinPane::onContextMenu(const QPoint& pos) {
    emit activated();
    QString sel = selectedPath();
    const PxFsEntry* ent = selectedEntry();
    int selCount = selectedPaths().size();

    QMenu menu(this);
    QAction* aOpen   = menu.addAction("Open");
    QAction* aNewTab = (ent && ent->isDir) ? menu.addAction("Open in New Tab") : nullptr;
    QAction* aTerm   = menu.addAction("Open Terminal Here");
    menu.addSeparator();
    QAction* aCopy   = menu.addAction(selCount > 1 ? QString("Copy (%1 items)").arg(selCount) : "Copy");
    QAction* aCut    = menu.addAction(selCount > 1 ? QString("Cut (%1 items)").arg(selCount) : "Cut");
    QAction* aPaste  = menu.addAction("Paste");
    menu.addSeparator();
    QAction* aRename = menu.addAction("Rename");
    QAction* aDup    = menu.addAction("Duplicate");
    QAction* aProps  = menu.addAction("Properties");
    menu.addSeparator();
    QAction* aDel    = menu.addAction(selCount > 1 ? QString("Delete (%1 items)").arg(selCount) : "Delete");

    if (sel.isEmpty()) {
        aOpen->setEnabled(false);
        aCopy->setEnabled(false);
        aCut->setEnabled(false);
        aRename->setEnabled(false);
        aDup->setEnabled(false);
        aProps->setEnabled(false);
        aDel->setEnabled(false);
    } else if (selCount > 1) {
        aOpen->setEnabled(false);
        aRename->setEnabled(false);
        aDup->setEnabled(false);
    }

    QWidget* src = (m_viewMode == DetailsMode) ? static_cast<QWidget*>(m_tree)
                                               : static_cast<QWidget*>(m_icons);
    QAction* chosen = menu.exec(src->mapToGlobal(pos));
    if (!chosen) return;

    if (chosen == aOpen && ent) openEntry(*ent);
    else if (chosen == aNewTab && !sel.isEmpty()) emit openInNewTabRequested(sel);
    else if (chosen == aTerm)   emit contextActionRequested("terminal", m_cwd);
    else if (chosen == aCopy)   emit contextActionRequested("copy", sel);
    else if (chosen == aCut)    emit contextActionRequested("cut", sel);
    else if (chosen == aPaste)  emit contextActionRequested("paste", m_cwd);
    else if (chosen == aRename) emit contextActionRequested("rename", sel);
    else if (chosen == aDup)    emit contextActionRequested("duplicate", sel);
    else if (chosen == aProps)  emit contextActionRequested("properties", sel);
    else if (chosen == aDel)    emit contextActionRequested("delete", sel);
}
