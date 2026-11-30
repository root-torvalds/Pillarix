#pragma once

#include "px_fs.h"

#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QStackedWidget>
#include <QStringList>
#include <QTreeWidget>
#include <QWidget>

class DolphinPane : public QWidget {
    Q_OBJECT
public:
    enum ViewMode { DetailsMode = 0, IconsMode = 1 };

    explicit DolphinPane(const QString& initialPath = "/", QWidget* parent = nullptr);

    QString cwd() const { return m_cwd; }
    bool canGoBack() const { return m_histPos > 0; }
    bool canGoForward() const { return m_histPos + 1 < m_history.size(); }
    ViewMode viewMode() const { return m_viewMode; }
    int itemCount() const { return m_entries.size(); }
    int folderCount() const { return m_folders; }
    int fileCount() const { return m_files; }
    uint64_t totalBytes() const { return m_totalBytes; }
    const PxFsEntry* selectedEntry() const;
    QString selectedPath() const;
    QStringList selectedPaths() const;

    void navigateTo(const QString& path, bool recordHistory = true);
    void goBack();
    void goForward();
    void goUp();
    void refresh();
    void setFilter(const QString& text);
    void setShowHidden(bool show);
    void setViewMode(ViewMode mode);
    void setFocusedStyle(bool active);
    void toggleAddressEdit();
    void focusAddressEdit();
    void selectAll();

signals:
    void pathChanged(const QString& newPath);
    void selectionChanged();
    void activated();
    void openInNewTabRequested(const QString& path);
    void contextActionRequested(const QString& action, const QString& targetPath);
    void statusMessage(const QString& msg);

protected:
    bool eventFilter(QObject* obj, QEvent* ev) override;

private slots:
    void onTreeActivated(QTreeWidgetItem* item, int column);
    void onListActivated(QListWidgetItem* item);
    void onSelectionSync();
    void onContextMenu(const QPoint& pos);
    void onAddressEntered();

private:
    void rebuildBreadcrumbs();
    void populateViews();
    void openEntry(const PxFsEntry& ent);

    QString        m_cwd;
    QStringList    m_history;
    int            m_histPos = -1;
    QString        m_filter;
    bool           m_showHidden = false;
    ViewMode       m_viewMode = DetailsMode;

    QVector<PxFsEntry> m_entries;
    int            m_folders = 0;
    int            m_files = 0;
    uint64_t       m_totalBytes = 0;

    QWidget*       m_crumbBar = nullptr;
    QHBoxLayout*   m_crumbLayout = nullptr;
    QLineEdit*     m_addrEdit = nullptr;
    QPushButton*   m_editBtn = nullptr;
    QStackedWidget* m_stack = nullptr;
    QTreeWidget*   m_tree = nullptr;
    QListWidget*   m_icons = nullptr;
};
