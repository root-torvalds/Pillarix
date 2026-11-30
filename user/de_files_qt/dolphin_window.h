#pragma once

#include "dolphin_pane.h"
#include "de_ipc.h"

#include <QAction>
#include <QFrame>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QSplitter>
#include <QStringList>
#include <QTabWidget>

class DolphinWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit DolphinWindow(DeWindowIpc* ipc, QWidget* parent = nullptr);

private slots:
    void onPlaceClicked(QListWidgetItem* item);
    void onTabChanged(int index);
    void onTabClose(int index);
    void onNewTab(const QString& path = "/");
    void onToggleSplit();
    void onToggleViewMode();
    void onToggleHidden(bool checked);
    void onToggleInfo(bool checked);
    void onFilterChanged(const QString& text);
    void onNewFolder();
    void onNewFile();
    void onRefreshAll();
    void onOpenTerminal();
    void onPaneAction(const QString& action, const QString& targetPath);
    void onUpdateInfoAndStatus();
    void onThemeTick();

private:
    enum ClipOp { ClipNone = 0, ClipCopy = 1, ClipCut = 2 };

    DolphinPane* activePane() const;
    DolphinPane* currentTabPane() const;
    void setupToolbar();
    void setupPlaces();
    void setupInfoPanel();
    void setupShortcuts();
    void applyBreezeStyle(uint32_t themeId);
    void showPreviewDialog(const QString& path);
    void showPropertiesDialog(const QString& path);
    void doPaste(const QString& destDir);

    DeWindowIpc*    m_ipc = nullptr;
    uint32_t        m_lastTheme = 0xFFFFFFFFu;

    QSplitter*      m_mainSplit = nullptr;
    QListWidget*    m_places = nullptr;
    QSplitter*      m_centerSplit = nullptr;
    QTabWidget*     m_tabs = nullptr;
    DolphinPane*    m_rightPane = nullptr;
    DolphinPane*    m_activePane = nullptr;

    QFrame*         m_infoPanel = nullptr;
    QLabel*         m_infoIcon = nullptr;
    QLabel*         m_infoName = nullptr;
    QLabel*         m_infoType = nullptr;
    QLabel*         m_infoSize = nullptr;
    QLabel*         m_infoMeta = nullptr;
    QLabel*         m_infoPreview = nullptr;

    QLineEdit*      m_filterEdit = nullptr;
    QAction*        m_actBack = nullptr;
    QAction*        m_actFwd = nullptr;
    QAction*        m_actSplit = nullptr;
    QAction*        m_actView = nullptr;
    QAction*        m_actHidden = nullptr;
    QAction*        m_actInfo = nullptr;

    QLabel*         m_statusLeft = nullptr;
    QLabel*         m_statusClip = nullptr;

    ClipOp          m_clipOp = ClipNone;
    QStringList     m_clipPaths;
    bool            m_splitMode = false;
    bool            m_iconsMode = false;
    bool            m_showHidden = false;
};
