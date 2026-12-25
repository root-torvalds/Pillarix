#include "compositor_view.h"
#include "compositor_server.h"
#include "theme.h"
#include "../qpa_pillarix/pillarix_sys.h"

#include <QHash>
#include <QLinearGradient>
#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>
#include <QRegion>
#include <QtMath>
#include <cmath>

namespace {
constexpr int SC_ESC        = 0x01;
constexpr int SC_LALT_MAKE  = 0x38;
constexpr int SC_LALT_BREAK = 0xB8;
constexpr int SC_F4         = 0x3E;

constexpr int kMaxDirtyRects = 8;

struct GpuSurfCacheEntry {
    const uint8_t* ptr = nullptr;
    int w = 0;
    int h = 0;
    QRegion dirty;
    bool uploaded = false;
};

static QHash<uint32_t, GpuSurfCacheEntry> g_gpuSurfs;

static void gpuAddDirtyRect(GpuSurfCacheEntry& e, const QRect& r) {
    if (r.isEmpty()) return;
    e.dirty += r;
    if (e.dirty.rectCount() > kMaxDirtyRects) {
        e.dirty = QRegion(e.dirty.boundingRect());
    }
}

static void gpuMarkWindowDamage(CompositorServer* server, const QRegion& screenRegion) {
    if (!server || screenRegion.isEmpty()) return;
    QRegion work = (screenRegion.rectCount() > kMaxDirtyRects)
                       ? QRegion(screenRegion.boundingRect())
                       : screenRegion;
    auto markIfHit = [&](ClientWindow* w) {
        if (!w || w->surface.isNull()) return;
        const QRect cr = w->clientRect();
        const QRect bounds(0, 0, w->surface.width(), w->surface.height());
        GpuSurfCacheEntry* entry = nullptr;
        for (const QRect& sr : work) {
            QRect hit = cr.intersected(sr);
            if (hit.isEmpty()) continue;
            QRect local(hit.x() - cr.x(), hit.y() - cr.y(), hit.width(), hit.height());
            local = local.intersected(bounds);
            if (local.isEmpty()) continue;
            if (!entry) entry = &g_gpuSurfs[w->serverWinId];
            gpuAddDirtyRect(*entry, local);
        }
    };
    markIfHit(server->desktopWindow());
    markIfHit(server->panelWindow());
    for (ClientWindow* w : server->zOrder()) {
        if (w->visible && !w->minimized) {
            markIfHit(w);
        }
    }
}

static bool gpuSyncAndBlit(ClientWindow* win, const QPoint& dstPos, int maxW, int maxH) {
    if (!win || win->surface.isNull()) return false;
    const QImage& img = win->surface;
    const int sw = img.width();
    const int sh = img.height();
    if (sw <= 0 || sh <= 0) return false;
    const uint32_t stridePx = static_cast<uint32_t>(img.bytesPerLine() / 4);
    if (stridePx == 0) return false;

    GpuSurfCacheEntry& e = g_gpuSurfs[win->serverWinId];
    if (!e.uploaded || e.ptr != img.constBits() || e.w != sw || e.h != sh) {
        e.ptr = img.constBits();
        e.w = sw;
        e.h = sh;
        e.dirty = QRegion(QRect(0, 0, sw, sh));
        e.uploaded = true;
    }

    if (!e.dirty.isEmpty()) {
        QRegion clipped = e.dirty.intersected(QRect(0, 0, sw, sh));
        auto uploadRect = [&](const QRect& d) -> bool {
            if (d.isEmpty()) return true;
            return PillarixSys::virglUploadSurface(
                       win->serverWinId,
                       static_cast<uint32_t>(sw),
                       static_cast<uint32_t>(sh),
                       static_cast<uint32_t>(d.x()),
                       static_cast<uint32_t>(d.y()),
                       static_cast<uint32_t>(d.width()),
                       static_cast<uint32_t>(d.height()),
                       img.constBits(),
                       stridePx) == 0;
        };
        if (clipped.rectCount() > kMaxDirtyRects) {
            if (!uploadRect(clipped.boundingRect())) return false;
        } else {
            for (const QRect& d : clipped) {
                if (!uploadRect(d)) return false;
            }
        }
        e.dirty = QRegion();
    }

    int bw = (maxW > 0 && maxW < sw) ? maxW : sw;
    int bh = (maxH > 0 && maxH < sh) ? maxH : sh;
    return PillarixSys::virglBlitSurface(
               win->serverWinId, 0, 0, bw, bh, dstPos.x(), dstPos.y(), bw, bh) == 0;
}

static void gpuFillColorRect(const QRect& r, const QColor& c) {
    if (r.width() <= 0 || r.height() <= 0) return;
    PillarixSys::virglDrawRect(
        static_cast<uint32_t>(r.x() > 0 ? r.x() : 0),
        static_cast<uint32_t>(r.y() > 0 ? r.y() : 0),
        static_cast<uint32_t>(r.width()),
        static_cast<uint32_t>(r.height()),
        static_cast<uint8_t>(c.red()),
        static_cast<uint8_t>(c.green()),
        static_cast<uint8_t>(c.blue()),
        static_cast<uint8_t>(c.alpha()));
}

static void gpuFillRoundRect(const QRect& r, int rad, const QColor& c) {
    if (r.width() <= 0 || r.height() <= 0) return;
    PillarixSys::virglFillRoundRect(
        static_cast<uint32_t>(r.x() > 0 ? r.x() : 0),
        static_cast<uint32_t>(r.y() > 0 ? r.y() : 0),
        static_cast<uint32_t>(r.width()),
        static_cast<uint32_t>(r.height()),
        static_cast<uint32_t>(rad > 0 ? rad : 0),
        static_cast<uint8_t>(c.red()),
        static_cast<uint8_t>(c.green()),
        static_cast<uint8_t>(c.blue()),
        static_cast<uint8_t>(c.alpha()));
}

static void gpuStrokeRoundRect(const QRect& r, int rad, const QColor& c) {
    if (r.width() <= 0 || r.height() <= 0) return;
    PillarixSys::virglDrawRoundRect(
        static_cast<uint32_t>(r.x() > 0 ? r.x() : 0),
        static_cast<uint32_t>(r.y() > 0 ? r.y() : 0),
        static_cast<uint32_t>(r.width()),
        static_cast<uint32_t>(r.height()),
        static_cast<uint32_t>(rad > 0 ? rad : 0),
        static_cast<uint8_t>(c.red()),
        static_cast<uint8_t>(c.green()),
        static_cast<uint8_t>(c.blue()),
        static_cast<uint8_t>(c.alpha()));
}

static void gpuDrawLineColor(int x1, int y1, int x2, int y2, const QColor& c) {
    PillarixSys::virglDrawLine(
        x1, y1, x2, y2,
        static_cast<uint8_t>(c.red()),
        static_cast<uint8_t>(c.green()),
        static_cast<uint8_t>(c.blue()),
        static_cast<uint8_t>(c.alpha()));
}
static void drawSoftwareCursorGpu(const QPoint& pos) {
    static const char kCursor[16][16] = {
        {1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0}, {1,1,0,0,0,0,0,0,0,0,0,0,0,0,0,0},
        {1,2,1,0,0,0,0,0,0,0,0,0,0,0,0,0}, {1,2,2,1,0,0,0,0,0,0,0,0,0,0,0,0},
        {1,2,2,2,1,0,0,0,0,0,0,0,0,0,0,0}, {1,2,2,2,2,1,0,0,0,0,0,0,0,0,0,0},
        {1,2,2,2,2,2,1,0,0,0,0,0,0,0,0,0}, {1,2,2,2,2,2,2,1,0,0,0,0,0,0,0,0},
        {1,2,2,2,2,2,2,2,1,0,0,0,0,0,0,0}, {1,2,2,2,2,2,1,1,1,1,0,0,0,0,0,0},
        {1,2,2,1,2,2,1,0,0,0,0,0,0,0,0,0}, {1,2,1,0,1,2,2,1,0,0,0,0,0,0,0,0},
        {1,1,0,0,1,2,2,1,0,0,0,0,0,0,0,0}, {0,0,0,0,0,1,2,2,1,0,0,0,0,0,0,0},
        {0,0,0,0,0,1,2,2,1,0,0,0,0,0,0,0}, {0,0,0,0,0,0,1,1,0,0,0,0,0,0,0,0}
    };
    const QColor cOut(0, 0, 0, 255);
    const QColor cFill(255, 255, 255, 255);
    const int bx = pos.x();
    const int by = pos.y();
    for (int y = 0; y < 16; ++y) {
        int x = 0;
        while (x < 16) {
            char v = kCursor[y][x];
            if (v == 0) { ++x; continue; }
            int x0 = x;
            while (x < 16 && kCursor[y][x] == v) ++x;
            gpuFillColorRect(QRect(bx + x0, by + y, x - x0, 1), v == 1 ? cOut : cFill);
        }
    }
}

static void drawSoftwareCursorCpu(QPainter& p, const QPoint& pos) {
    static const char kCursor[16][16] = {
        {1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0}, {1,1,0,0,0,0,0,0,0,0,0,0,0,0,0,0},
        {1,2,1,0,0,0,0,0,0,0,0,0,0,0,0,0}, {1,2,2,1,0,0,0,0,0,0,0,0,0,0,0,0},
        {1,2,2,2,1,0,0,0,0,0,0,0,0,0,0,0}, {1,2,2,2,2,1,0,0,0,0,0,0,0,0,0,0},
        {1,2,2,2,2,2,1,0,0,0,0,0,0,0,0,0}, {1,2,2,2,2,2,2,1,0,0,0,0,0,0,0,0},
        {1,2,2,2,2,2,2,2,1,0,0,0,0,0,0,0}, {1,2,2,2,2,2,1,1,1,1,0,0,0,0,0,0},
        {1,2,2,1,2,2,1,0,0,0,0,0,0,0,0,0}, {1,2,1,0,1,2,2,1,0,0,0,0,0,0,0,0},
        {1,1,0,0,1,2,2,1,0,0,0,0,0,0,0,0}, {0,0,0,0,0,1,2,2,1,0,0,0,0,0,0,0},
        {0,0,0,0,0,1,2,2,1,0,0,0,0,0,0,0}, {0,0,0,0,0,0,1,1,0,0,0,0,0,0,0,0}
    };
    const int bx = pos.x();
    const int by = pos.y();
    p.save();
    p.setRenderHint(QPainter::Antialiasing, false);
    for (int y = 0; y < 16; ++y) {
        int x = 0;
        while (x < 16) {
            char v = kCursor[y][x];
            if (v == 0) { ++x; continue; }
            int x0 = x;
            while (x < 16 && kCursor[y][x] == v) ++x;
            p.fillRect(bx + x0, by + y, x - x0, 1, v == 1 ? Qt::black : Qt::white);
        }
    }
    p.restore();
}

} // namespace

CompositorView::CompositorView(CompositorServer* server, QWidget* parent)
    : QWidget(parent), m_server(server) {
    setAttribute(Qt::WA_OpaquePaintEvent, true);
    setAttribute(Qt::WA_NoSystemBackground, true);
    m_virglActive = PillarixSys::virglActive();
    for (const char* msg = "[px_comp] sw_cursor=1\n"; *msg; ++msg) {
        PillarixSys::syscall3(SYS_IO_OUT, 0x3F8, 1, static_cast<uint64_t>(static_cast<uint8_t>(*msg)));
    }
    resize(m_server->screenSize());

    connect(m_server, &CompositorServer::damage, this, [this](const QRect& r) {
        QRect clipped = r.intersected(rect());
        gpuMarkWindowDamage(m_server, clipped);
        update(clipped);
    });
    connect(m_server, &CompositorServer::fullRepaint, this, [this]() {
        gpuMarkWindowDamage(m_server, rect());
        update();
    });
    m_titleClickTimer.start();

    m_spinClock.start();
    m_spinTimer = new QTimer(this);
    m_spinTimer->setInterval(16);
    connect(m_spinTimer, &QTimer::timeout, this, [this]() {
        if (isShellReady()) {
            m_spinTimer->stop();
            update();
            return;
        }
        m_spinTimeSec = m_spinClock.elapsed() / 1000.0;
        const QPoint c = rect().center();
        update(QRect(c.x() - 28, c.y() + 4, 56, 56));
    });
    m_spinTimer->start();
}

bool CompositorView::isShellReady() const {
    if (m_server->isAuthenticated()) {
        ClientWindow* desk = m_server->desktopWindow();
        return desk && !desk->surface.isNull();
    }
    ClientWindow* ov = m_server->activeOverlay();
    return ov && !ov->surface.isNull();
}

void CompositorView::drawFallbackWallpaper(QPainter& p, const QRect& clip) {
    QLinearGradient grad(0, 0, 0, height());
    grad.setColorAt(0.0, PxTheme::bgDesktopTop());
    grad.setColorAt(1.0, PxTheme::bgDesktopBot());
    p.fillRect(clip, grad);
}

void CompositorView::drawLoadingIndicator(QPainter& p) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    const QPointF c = QRectF(rect()).center();

    QFont f = p.font();
    f.setPixelSize(30);
    f.setWeight(QFont::Medium);
    f.setLetterSpacing(QFont::AbsoluteSpacing, 7.0);
    p.setFont(f);
    p.setPen(QColor(255, 255, 255, 240));
    p.drawText(QRectF(c.x() - 170.0, c.y() - 62.0, 340.0, 44.0), Qt::AlignCenter,
               QStringLiteral("PILLARIX"));

    /* спиннер */
    const qreal rad = 18.0;
    const QRectF arcRect(c.x() - rad, c.y() + 14.0, rad * 2.0, rad * 2.0);
    const qreal penW = 3.0;

    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor(255, 255, 255, 24), penW, Qt::SolidLine, Qt::RoundCap));
    p.drawEllipse(arcRect);

    const qreal rotDeg = std::fmod(m_spinTimeSec * 290.0, 360.0);
    const qreal breath = 0.5 - 0.5 * qCos(m_spinTimeSec * 3.1);
    const qreal spanDeg = 55.0 + 180.0 * breath;
    const qreal startDeg = -rotDeg - 65.0 * qSin(m_spinTimeSec * 3.1);

    p.setPen(QPen(QColor(255, 255, 255, 240), penW, Qt::SolidLine, Qt::RoundCap));
    p.drawArc(arcRect, qRound(startDeg * 16.0), qRound(-spanDeg * 16.0));

    p.restore();
}

QRect CompositorView::titleButtonRect(const ClientWindow* win, TitleBtn btn) const {
    if (!win || win->isFrameless()) return QRect();
    int th = win->titleHeight();
    int bw = 30;
    int bh = 22;
    int by = win->geom.y() + (th - bh) / 2;
    int rx = win->geom.right() + 1;
    switch (btn) {
    case BtnClose: return QRect(rx - 8 - bw, by, bw, bh);
    case BtnMax:   return QRect(rx - 8 - bw * 2 - 4, by, bw, bh);
    case BtnMin:   return QRect(rx - 8 - bw * 3 - 8, by, bw, bh);
    default:       return QRect();
    }
}

CompositorView::TitleBtn CompositorView::hitTitleButton(const ClientWindow* win, const QPoint& pt) const {
    if (!win || win->isFrameless()) return BtnNone;
    if (titleButtonRect(win, BtnClose).contains(pt)) return BtnClose;
    if (titleButtonRect(win, BtnMax).contains(pt))   return BtnMax;
    if (titleButtonRect(win, BtnMin).contains(pt))   return BtnMin;
    return BtnNone;
}

int CompositorView::hitResizeEdge(const ClientWindow* win, const QPoint& pt) const {
    if (!win || !win->isManaged() || win->maximized) return EdgeNone;
    const QRect& g = win->geom;
    if (!g.adjusted(-4, 0, 4, 4).contains(pt)) return EdgeNone;
    int edges = EdgeNone;
    if (pt.x() <= g.left() + PxTheme::kResizeBorder) edges |= EdgeLeft;
    else if (pt.x() >= g.right() - PxTheme::kResizeBorder) edges |= EdgeRight;
    if (pt.y() >= g.bottom() - PxTheme::kResizeBorder) edges |= EdgeBottom;
    return edges;
}

ClientWindow* CompositorView::hitTestWindow(const QPoint& pt) const {
    const auto& z = m_server->zOrder();
    for (int i = z.size() - 1; i >= 0; --i) {
        ClientWindow* w = z[i];
        if (w->isOverlay() && w->visible && w->geom.contains(pt)) return w;
    }
    if (!m_server->isAuthenticated()) {
        return m_server->activeOverlay();
    }
    for (int i = z.size() - 1; i >= 0; --i) {
        ClientWindow* w = z[i];
        if (w->isPanel() && w->visible && w->geom.contains(pt)) return w;
    }
    for (int i = z.size() - 1; i >= 0; --i) {
        ClientWindow* w = z[i];
        if (w->isManaged() && w->visible && !w->minimized && w->geom.adjusted(-4, 0, 4, 4).contains(pt)) {
            return w;
        }
    }
    ClientWindow* desk = m_server->desktopWindow();
    if (desk && desk->geom.contains(pt)) return desk;
    return nullptr;
}

void CompositorView::drawManagedWindow(QPainter& p, ClientWindow* win, bool focused) {
    const QRect& g = win->geom;
    const int rad = win->maximized ? 0 : PxTheme::kWindowRadius;
    const int th = win->titleHeight();

    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);

    /* тень в 3 прохода */
    if (!win->maximized) {
        int layers = focused ? 3 : 2;
        for (int i = layers; i >= 1; --i) {
            int spread = i * 4;
            int alpha = focused ? (28 - i * 6) : (18 - i * 5);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(0, 0, 0, qMax(4, alpha)));
            p.drawRoundedRect(g.adjusted(-spread, -spread + 3, spread, spread + 4), rad + spread, rad + spread);
        }
    }

    QPainterPath framePath;
    framePath.addRoundedRect(QRectF(g), rad, rad);
    p.setClipPath(framePath);

    p.fillRect(g, PxTheme::surfaceBg());

    if (!win->isFrameless()) {
        p.fillRect(QRect(g.x(), g.y(), g.width(), th),
                   focused ? PxTheme::titleActive() : PxTheme::titleInactive());
        p.fillRect(QRect(g.x(), g.y() + th - 1, g.width(), 1), PxTheme::panelBorder());

        QFont f = p.font();
        f.setPixelSize(13);
        f.setWeight(focused ? QFont::DemiBold : QFont::Normal);
        p.setFont(f);
        p.setPen(focused ? PxTheme::textPrimary() : PxTheme::textSecondary());
        QRect titleRect(g.x() + 14, g.y(), qMax(40, g.width() - 120), th);
        p.drawText(titleRect, Qt::AlignVCenter | Qt::AlignLeft,
                   win->title.isEmpty() ? QStringLiteral("Application") : win->title);

        auto drawBtn = [&](TitleBtn b) {
            QRect br = titleButtonRect(win, b);
            bool hov = (m_hoverWin == win && m_hoverBtn == b);
            if (hov) {
                p.setPen(Qt::NoPen);
                p.setBrush(b == BtnClose ? PxTheme::closeHover() : PxTheme::surfaceHover());
                p.drawRoundedRect(br, 5, 5);
            }
            QColor fg = (hov && b == BtnClose) ? Qt::white
                      : (focused ? PxTheme::textPrimary() : PxTheme::textSecondary());
            QPen pen(fg, 1.5);
            pen.setCapStyle(Qt::RoundCap);
            p.setPen(pen);
            p.setBrush(Qt::NoBrush);
            int cx = br.center().x();
            int cy = br.center().y();
            if (b == BtnMin) {
                p.drawLine(cx - 5, cy + 3, cx + 5, cy + 3);
            } else if (b == BtnMax) {
                p.drawRect(QRect(cx - 4, cy - 4, 8, 8));
            } else if (b == BtnClose) {
                p.drawLine(cx - 4, cy - 4, cx + 4, cy + 4);
                p.drawLine(cx + 4, cy - 4, cx - 4, cy + 4);
            }
        };
        drawBtn(BtnMin);
        drawBtn(BtnMax);
        drawBtn(BtnClose);
    }

    QRect cr = win->clientRect();
    if (!win->surface.isNull()) {
        p.setRenderHint(QPainter::Antialiasing, false);
        p.drawImage(cr.topLeft(), win->surface, QRect(0, 0, qMin(cr.width(), win->surface.width()),
                                                       qMin(cr.height(), win->surface.height())));
        p.setRenderHint(QPainter::Antialiasing, true);
    }

    p.setClipping(false);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(focused ? PxTheme::borderActive() : PxTheme::borderInactive(), 1.0));
    p.drawRoundedRect(QRectF(g).adjusted(0.5, 0.5, -0.5, -0.5), rad, rad);
    p.restore();
}

void CompositorView::paintEvent(QPaintEvent* ev) {
    const QRect clip = ev->rect();

    /* через VirGL */
    if (isShellReady() && m_virglActive) {
        bool gpuOk = true;
        ClientWindow* desk = m_server->desktopWindow();
        if (desk && !desk->surface.isNull()) {
            gpuOk = gpuSyncAndBlit(desk, desk->geom.topLeft(), desk->geom.width(), desk->geom.height());
        } else {
            gpuFillColorRect(rect(), PxTheme::bgDesktopTop());
        }

        if (gpuOk && m_server->isAuthenticated()) {
            for (ClientWindow* w : m_server->zOrder()) {
                if (!w->isManaged() || !w->visible || w->minimized) continue;
                const QRect& g = w->geom;
                const bool focused = (w == m_server->focusedWindow());
                const int rad = w->maximized ? 0 : PxTheme::kWindowRadius;
                const int th = w->titleHeight();

                if (!w->maximized) {
                    int layers = focused ? 3 : 2;
                    for (int i = layers; i >= 1; --i) {
                        int spread = i * 4;
                        int alpha = focused ? (28 - i * 6) : (18 - i * 5);
                        gpuFillRoundRect(g.adjusted(-spread, -spread + 3, spread, spread + 4),
                                         rad + spread, QColor(0, 0, 0, qMax(4, alpha)));
                    }
                }

                gpuFillRoundRect(g, rad, PxTheme::surfaceBg());

                if (!w->isFrameless()) {
                    gpuFillColorRect(QRect(g.x(), g.y(), g.width(), th),
                                     focused ? PxTheme::titleActive() : PxTheme::titleInactive());
                    gpuFillColorRect(QRect(g.x(), g.y() + th - 1, g.width(), 1), PxTheme::panelBorder());

                    QByteArray titleUtf8 = (w->title.isEmpty() ? QStringLiteral("Application") : w->title).toUtf8();
                    QColor tc = focused ? PxTheme::textPrimary() : PxTheme::textSecondary();
                    PillarixSys::virglDrawText(
                        titleUtf8.constData(),
                        static_cast<uint32_t>(qMax(0, g.x() + 14)),
                        static_cast<uint32_t>(qMax(0, g.y() + (th + 10) / 2)),
                        static_cast<uint8_t>(tc.red()),
                        static_cast<uint8_t>(tc.green()),
                        static_cast<uint8_t>(tc.blue()),
                        static_cast<uint8_t>(tc.alpha()));

                    auto drawBtnGpu = [&](TitleBtn b) {
                        QRect br = titleButtonRect(w, b);
                        bool hov = (m_hoverWin == w && m_hoverBtn == b);
                        if (hov) {
                            gpuFillRoundRect(br, 5, b == BtnClose ? PxTheme::closeHover() : PxTheme::surfaceHover());
                        }
                        QColor fg = (hov && b == BtnClose) ? Qt::white
                                  : (focused ? PxTheme::textPrimary() : PxTheme::textSecondary());
                        int cx = br.center().x();
                        int cy = br.center().y();
                        if (b == BtnMin) {
                            gpuDrawLineColor(cx - 5, cy + 3, cx + 5, cy + 3, fg);
                        } else if (b == BtnMax) {
                            gpuDrawLineColor(cx - 4, cy - 4, cx + 4, cy - 4, fg);
                            gpuDrawLineColor(cx + 4, cy - 4, cx + 4, cy + 4, fg);
                            gpuDrawLineColor(cx + 4, cy + 4, cx - 4, cy + 4, fg);
                            gpuDrawLineColor(cx - 4, cy + 4, cx - 4, cy - 4, fg);
                        } else if (b == BtnClose) {
                            gpuDrawLineColor(cx - 4, cy - 4, cx + 4, cy + 4, fg);
                            gpuDrawLineColor(cx + 4, cy - 4, cx - 4, cy + 4, fg);
                        }
                    };
                    drawBtnGpu(BtnMin);
                    drawBtnGpu(BtnMax);
                    drawBtnGpu(BtnClose);
                }

                QRect cr = w->clientRect();
                if (!w->surface.isNull()) {
                    if (!gpuSyncAndBlit(w, cr.topLeft(), cr.width(), cr.height())) {
                        gpuOk = false;
                        break;
                    }
                }
                gpuStrokeRoundRect(g, rad, focused ? PxTheme::borderActive() : PxTheme::borderInactive());
            }

            if (gpuOk) {
                ClientWindow* panel = m_server->panelWindow();
                if (panel && !panel->surface.isNull()) {
                    gpuOk = gpuSyncAndBlit(panel, panel->geom.topLeft(),
                                           panel->geom.width(), panel->geom.height());
                }
            }
        }

        if (gpuOk) {
            for (ClientWindow* w : m_server->zOrder()) {
                if (!w->isOverlay() || !w->visible || w->surface.isNull()) continue;
                if (!gpuSyncAndBlit(w, w->geom.topLeft(), w->geom.width(), w->geom.height())) {
                    gpuOk = false;
                    break;
                }
            }
        }

        if (gpuOk) {
            drawSoftwareCursorGpu(m_mousePos);
            QRect flushRect = clip.intersected(rect());
            if (!flushRect.isEmpty()) {
                PillarixSys::virglFlushRect(
                    static_cast<uint32_t>(flushRect.x()),
                    static_cast<uint32_t>(flushRect.y()),
                    static_cast<uint32_t>(flushRect.width()),
                    static_cast<uint32_t>(flushRect.height()));
            }
            return;
        }
    }

    /* TODO: фолбэк на CPU, потом ускорить */
    QPainter p(this);
    p.setClipRect(clip);

    ClientWindow* desk = m_server->desktopWindow();
    if (desk && !desk->surface.isNull() && desk->geom.intersects(clip)) {
        p.drawImage(desk->geom.topLeft(), desk->surface);
    } else {
        drawFallbackWallpaper(p, clip);
    }

    if (m_server->isAuthenticated()) {
        for (ClientWindow* w : m_server->zOrder()) {
            if (!w->isManaged() || !w->visible || w->minimized) continue;
            if (!w->geom.adjusted(-16, -16, 16, 16).intersects(clip)) continue;
            drawManagedWindow(p, w, w == m_server->focusedWindow());
        }

        ClientWindow* panel = m_server->panelWindow();
        if (panel && !panel->surface.isNull() && panel->geom.intersects(clip)) {
            p.drawImage(panel->geom.topLeft(), panel->surface);
        }
    }

    for (ClientWindow* w : m_server->zOrder()) {
        if (!w->isOverlay() || !w->visible || w->surface.isNull()) continue;
        if (!w->geom.intersects(clip)) continue;
        p.drawImage(w->geom.topLeft(), w->surface);
    }

    if (!isShellReady()) {
        drawLoadingIndicator(p);
    }

    drawSoftwareCursorCpu(p, m_mousePos);
}

void CompositorView::updateHover(const QPoint& pt, ClientWindow* hit) {
    TitleBtn prevBtn = m_hoverBtn;
    ClientWindow* prevWin = m_hoverWin;
    m_hoverWin = hit;
    m_hoverBtn = (hit && hit->isManaged() && !hit->isFrameless()) ? hitTitleButton(hit, pt) : BtnNone;

    if (prevWin && prevWin != hit) {
        m_server->sendLeave(prevWin);
    }
    if (prevBtn != m_hoverBtn || (prevWin != hit && (prevBtn != BtnNone || m_hoverBtn != BtnNone))) {
        if (prevWin && prevWin->isManaged()) {
            update(QRect(prevWin->geom.x(), prevWin->geom.y(), prevWin->geom.width(), prevWin->titleHeight() + 2));
        }
        if (hit && hit->isManaged()) {
            update(QRect(hit->geom.x(), hit->geom.y(), hit->geom.width(), hit->titleHeight() + 2));
        }
    }
}

void CompositorView::onRawMouse(uint32_t type, uint32_t buttons, uint32_t changedMask,
                                int32_t x, int32_t y, int32_t wheel) {
    const QPoint newPos(x, y);
    if (newPos != m_mousePos) {
        const QRect oldCur = QRect(m_mousePos.x() - 2, m_mousePos.y() - 2, 22, 22).intersected(rect());
        const QRect newCur = QRect(newPos.x() - 2, newPos.y() - 2, 22, 22).intersected(rect());
        m_mousePos = newPos;
        if (!oldCur.isEmpty()) update(oldCur);
        if (!newCur.isEmpty()) update(newCur);
    }

    if (m_dragWin) {
        if (type == 2 && (changedMask & 1u)) {
            m_dragWin = nullptr;
            m_resizeEdges = EdgeNone;
            return;
        }
        if (type == 3) {
            QPoint d = m_mousePos - m_dragStartMouse;
            QRect ng = m_dragStartGeom;
            if (m_resizeEdges == EdgeNone) {
                ng.translate(d);
            } else {
                if (m_resizeEdges & EdgeRight) ng.setRight(m_dragStartGeom.right() + d.x());
                if (m_resizeEdges & EdgeBottom) ng.setBottom(m_dragStartGeom.bottom() + d.y());
                if (m_resizeEdges & EdgeLeft) {
                    int newLeft = m_dragStartGeom.left() + d.x();
                    int maxLeft = m_dragStartGeom.right() - PxTheme::kMinWinW;
                    ng.setLeft(qMin(newLeft, maxLeft));
                }
            }
            m_server->moveOrResizeWindow(m_dragWin, ng);
            return;
        }
    }

    ClientWindow* hit = hitTestWindow(m_mousePos);
    updateHover(m_mousePos, hit);

    if (type == 1) {
        if (hit && !hit->isOverlay()) {
            m_server->dismissOverlays();
        } else if (!hit) {
            m_server->dismissOverlays();
            return;
        }

        if (hit->isManaged()) {
            m_server->focusWindow(hit);
            if (changedMask & 1u) {
                TitleBtn btn = hitTitleButton(hit, m_mousePos);
                if (btn == BtnClose) {
                    m_server->requestCloseWindow(hit);
                    return;
                }
                if (btn == BtnMax) {
                    m_server->toggleMaximize(hit);
                    return;
                }
                if (btn == BtnMin) {
                    m_server->minimizeWindow(hit);
                    return;
                }
                int edges = hitResizeEdge(hit, m_mousePos);
                if (edges != EdgeNone) {
                    m_dragWin = hit;
                    m_resizeEdges = edges;
                    m_dragStartMouse = m_mousePos;
                    m_dragStartGeom = hit->geom;
                    return;
                }
                if (!hit->isFrameless() && m_mousePos.y() < hit->geom.y() + hit->titleHeight()) {
                    if (m_lastTitleClickWin == hit && m_titleClickTimer.elapsed() < 350) {
                        m_server->toggleMaximize(hit);
                        m_lastTitleClickWin = nullptr;
                        return;
                    }
                    m_lastTitleClickWin = hit;
                    m_titleClickTimer.restart();
                    if (!hit->maximized) {
                        m_dragWin = hit;
                        m_resizeEdges = EdgeNone;
                        m_dragStartMouse = m_mousePos;
                        m_dragStartGeom = hit->geom;
                    }
                    return;
                }
            }
        } else if (hit->isOverlay()) {
            m_server->focusWindow(hit);
        }

        QRect cr = hit->clientRect();
        if (cr.contains(m_mousePos)) {
            m_server->sendMouse(hit, 1, m_mousePos.x() - cr.x(), m_mousePos.y() - cr.y(),
                                static_cast<uint8_t>(buttons & 0x07u), static_cast<int32_t>(changedMask));
        }
    } else if (type == 2) {
        ClientWindow* target = hit ? hit : m_server->focusedWindow();
        if (target) {
            QRect cr = target->clientRect();
            m_server->sendMouse(target, 2, m_mousePos.x() - cr.x(), m_mousePos.y() - cr.y(),
                                static_cast<uint8_t>(buttons & 0x07u), static_cast<int32_t>(changedMask));
        }
    } else if (type == 3) {
        if (hit) {
            QRect cr = hit->clientRect();
            if (cr.contains(m_mousePos)) {
                m_server->sendMouse(hit, 3, m_mousePos.x() - cr.x(), m_mousePos.y() - cr.y(),
                                    static_cast<uint8_t>(buttons & 0x07u), 0);
            }
        }
    } else if (type == 5) {
        if (hit) {
            QRect cr = hit->clientRect();
            m_server->sendMouse(hit, 5, m_mousePos.x() - cr.x(), m_mousePos.y() - cr.y(),
                                static_cast<uint8_t>(buttons & 0x07u), wheel);
        }
    }
}

bool CompositorView::onRawScancode(int sc) {
    if (sc == SC_LALT_MAKE) {
        m_altDown = true;
    } else if (sc == SC_LALT_BREAK) {
        m_altDown = false;
    }

    if (m_server->isAuthenticated()) {
        if (m_altDown && sc == SC_F4) {
            ClientWindow* fw = m_server->focusedWindow();
            if (fw && fw->isManaged()) {
                m_server->requestCloseWindow(fw);
                return true;
            }
        }
        if (sc == SC_ESC) {
            ClientWindow* ov = m_server->activeOverlay();
            if (ov) {
                m_server->dismissOverlays();
                return true;
            }
        }
    }

    ClientWindow* ov = m_server->activeOverlay();
    ClientWindow* target = ov ? ov : m_server->focusedWindow();
    if (target) {
        m_server->sendKey(target, sc);
        return true;
    }
    return false;
}
