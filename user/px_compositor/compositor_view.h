#pragma once

#include <QElapsedTimer>
#include <QTimer>
#include <QWidget>
#include <cstdint>

class CompositorServer;
struct ClientWindow;

class CompositorView : public QWidget {
    Q_OBJECT
public:
    explicit CompositorView(CompositorServer* server, QWidget* parent = nullptr);

    void onRawMouse(uint32_t type, uint32_t buttons, uint32_t changedMask,
                    int32_t x, int32_t y, int32_t wheel);
    bool onRawScancode(int sc);

protected:
    void paintEvent(QPaintEvent* ev) override;

private:
    enum ResizeEdge {
        EdgeNone   = 0,
        EdgeLeft   = 1,
        EdgeRight  = 2,
        EdgeBottom = 4
    };

    enum TitleBtn {
        BtnNone  = 0,
        BtnMin   = 1,
        BtnMax   = 2,
        BtnClose = 3
    };

    void drawFallbackWallpaper(QPainter& p, const QRect& clip);
    void drawLoadingIndicator(QPainter& p);
    bool isShellReady() const;
    void drawManagedWindow(QPainter& p, ClientWindow* win, bool focused);
    ClientWindow* hitTestWindow(const QPoint& pt) const;
    TitleBtn hitTitleButton(const ClientWindow* win, const QPoint& pt) const;
    int hitResizeEdge(const ClientWindow* win, const QPoint& pt) const;
    QRect titleButtonRect(const ClientWindow* win, TitleBtn btn) const;
    void updateHover(const QPoint& pt, ClientWindow* hit);

    CompositorServer* m_server = nullptr;
    QPoint m_mousePos;
    ClientWindow* m_hoverWin = nullptr;
    TitleBtn m_hoverBtn = BtnNone;

    ClientWindow* m_dragWin = nullptr;
    int m_resizeEdges = EdgeNone;
    QPoint m_dragStartMouse;
    QRect m_dragStartGeom;
    QElapsedTimer m_titleClickTimer;
    ClientWindow* m_lastTitleClickWin = nullptr;
    bool m_altDown = false;
    bool m_virglActive = false;
    QTimer* m_spinTimer = nullptr;
    QElapsedTimer m_spinClock;
    qreal m_spinTimeSec = 0.0;
};
