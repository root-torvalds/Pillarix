#include "desktop_window.h"
#include "shell_theme.h"

#include <QMouseEvent>
#include <QPainter>

DesktopWindow::DesktopWindow(const QSize& screenSize, const QPixmap& wallpaper,
                             const QList<AppEntry>& apps, QWidget* parent)
    : QWidget(parent), m_wallpaper(wallpaper), m_apps(apps) {
    setWindowFlags(Qt::FramelessWindowHint);
    setAttribute(Qt::WA_OpaquePaintEvent, true);
    setMouseTracking(true);
    setGeometry(QRect(QPoint(0, 0), screenSize));
    m_dblTimer.start();
}

QRect DesktopWindow::iconRect(int idx) const {
    constexpr int kCellW = 92;
    constexpr int kCellH = 86;
    constexpr int kGapY = 12;
    int maxRows = qMax(1, (height() - ShellTheme::kPanelHeight - 40) / (kCellH + kGapY));
    int col = idx / maxRows;
    int row = idx % maxRows;
    return QRect(20 + col * (kCellW + 10), 22 + row * (kCellH + kGapY), kCellW, kCellH);
}

int DesktopWindow::hitTestIcon(const QPoint& pt) const {
    for (int i = 0; i < m_apps.size(); ++i) {
        if (iconRect(i).contains(pt)) return i;
    }
    return -1;
}

void DesktopWindow::paintEvent(QPaintEvent* ev) {
    QPainter p(this);
    p.drawPixmap(ev->rect(), m_wallpaper, ev->rect());
    p.setRenderHint(QPainter::Antialiasing, true);

    QFont f = p.font();
    f.setPixelSize(12);
    p.setFont(f);

    for (int i = 0; i < m_apps.size(); ++i) {
        QRect r = iconRect(i);
        if (!r.intersects(ev->rect())) continue;

        bool sel = (i == m_selected);
        bool hov = (i == m_hovered);
        if (sel || hov) {
            QColor bg = sel ? QColor(0x3d, 0xae, 0xe9, 68) : QColor(255, 255, 255, 24);
            p.setBrush(bg);
            p.setPen(sel ? QPen(ShellTheme::accent(), 1.2) : Qt::NoPen);
            p.drawRoundedRect(r, 8, 8);
        }

        QRect ir(r.x() + (r.width() - 42) / 2, r.y() + 8, 42, 42);
        ShellTheme::drawVectorIcon(p, m_apps[i].iconId, ir);

        QRect tr(r.x() + 4, r.y() + 54, r.width() - 8, 28);
        /* Тонкая тень под текстом для идеальной читаемости */
        p.setPen(QColor(0, 0, 0, 170));
        p.drawText(tr.translated(0, 1), Qt::AlignTop | Qt::AlignHCenter | Qt::TextWordWrap, m_apps[i].name);
        p.setPen(ShellTheme::textPrimary());
        p.drawText(tr, Qt::AlignTop | Qt::AlignHCenter | Qt::TextWordWrap, m_apps[i].name);
    }
}

void DesktopWindow::mousePressEvent(QMouseEvent* ev) {
    if (ev->button() != Qt::LeftButton) return;
    int idx = hitTestIcon(ev->pos());
    if (idx < 0) {
        if (m_selected != -1) {
            QRect old = iconRect(m_selected);
            m_selected = -1;
            update(old);
        }
        return;
    }

    bool isDbl = (m_lastClickIdx == idx && m_dblTimer.elapsed() < 420);
    m_lastClickIdx = idx;
    m_dblTimer.restart();

    if (m_selected != idx) {
        int prev = m_selected;
        m_selected = idx;
        if (prev >= 0) update(iconRect(prev));
        update(iconRect(idx));
    }

    if (isDbl) {
        m_lastClickIdx = -1;
        emit launchRequested(m_apps[idx]);
    }
}

void DesktopWindow::mouseMoveEvent(QMouseEvent* ev) {
    int idx = hitTestIcon(ev->pos());
    if (idx != m_hovered) {
        int prev = m_hovered;
        m_hovered = idx;
        if (prev >= 0) update(iconRect(prev));
        if (idx >= 0) update(iconRect(idx));
    }
}

void DesktopWindow::leaveEvent(QEvent*) {
    if (m_hovered >= 0) {
        int prev = m_hovered;
        m_hovered = -1;
        update(iconRect(prev));
    }
}
