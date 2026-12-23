#pragma once

#include <QColor>
#include <QFile>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QRadialGradient>
#include <QString>

namespace ShellTheme {

inline constexpr int kPanelHeight = 44;

inline QColor panelBg()        { return QColor(0x1b, 0x1f, 0x26, 240); }
inline QColor panelBorder()    { return QColor(0x3a, 0x42, 0x4e); }
inline QColor cardBg()         { return QColor(0x20, 0x25, 0x2d, 246); }
inline QColor surface()        { return QColor(0x2a, 0x30, 0x3a); }
inline QColor surfaceHover()   { return QColor(0x34, 0x3c, 0x48); }
inline QColor accent()         { return QColor(0x3d, 0xae, 0xe9); }
inline QColor textPrimary()    { return QColor(0xef, 0xf0, 0xf1); }
inline QColor textSecondary()  { return QColor(0x9a, 0xa3, 0xaf); }
inline QColor danger()         { return QColor(0xf0, 0x6b, 0x77); }

inline QPixmap renderWallpaper(const QSize& sz) {
    if (QFile::exists(QStringLiteral("/system/wallpaper.png"))) {
        QPixmap custom(QStringLiteral("/system/wallpaper.png"));
        if (!custom.isNull()) {
            return custom.scaled(sz, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
        }
    }

    /* Рендерим мягкий градиент в 480x270 и растягиваем один раз — в ~16 раз быстрее на CPU. */
    const QSize small(480, 270);
    QImage img(small, QImage::Format_RGB32);
    QPainter p(&img);

    QLinearGradient bg(0, 0, small.width() * 0.4, small.height());
    bg.setColorAt(0.0, QColor(0x0f, 0x14, 0x1f));
    bg.setColorAt(0.55, QColor(0x14, 0x21, 0x33));
    bg.setColorAt(1.0, QColor(0x0d, 0x19, 0x26));
    p.fillRect(QRect(QPoint(0, 0), small), bg);

    QRadialGradient g1(small.width() * 0.25, small.height() * 0.28, small.width() * 0.48);
    g1.setColorAt(0.0, QColor(0x3d, 0xae, 0xe9, 54));
    g1.setColorAt(1.0, QColor(0x3d, 0xae, 0xe9, 0));
    p.fillRect(QRect(QPoint(0, 0), small), g1);

    QRadialGradient g2(small.width() * 0.78, small.height() * 0.72, small.width() * 0.46);
    g2.setColorAt(0.0, QColor(0x1d, 0x99, 0x93, 48));
    g2.setColorAt(1.0, QColor(0x1d, 0x99, 0x93, 0));
    p.fillRect(QRect(QPoint(0, 0), small), g2);
    p.end();

    return QPixmap::fromImage(img.scaled(sz, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
}

inline void drawVectorIcon(QPainter& p, const QString& iconId, const QRect& r) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);

    QRect inner = r.adjusted(2, 2, -2, -2);
    if (iconId == QLatin1String("term")) {
        p.setPen(QPen(QColor(0x4b, 0x55, 0x63), 1.4));
        p.setBrush(QColor(0x18, 0x1c, 0x24));
        p.drawRoundedRect(inner, 6, 6);
        p.setPen(QPen(accent(), 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        int lx = inner.x() + inner.width() * 26 / 100;
        int cy = inner.center().y();
        p.drawLine(lx, cy - 5, lx + 6, cy);
        p.drawLine(lx + 6, cy, lx, cy + 5);
        p.setPen(QPen(textPrimary(), 2.0, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(lx + 10, cy + 5, lx + 17, cy + 5);
    } else if (iconId == QLatin1String("files")) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0x28, 0x89, 0xc2));
        p.drawRoundedRect(inner.x(), inner.y() + 4, inner.width() * 44 / 100, inner.height() * 35 / 100, 3, 3);
        QLinearGradient fg(inner.topLeft(), inner.bottomLeft());
        fg.setColorAt(0.0, QColor(0x52, 0xc0, 0xf2));
        fg.setColorAt(1.0, QColor(0x2a, 0x94, 0xd0));
        p.setBrush(fg);
        p.drawRoundedRect(inner.x(), inner.y() + 8, inner.width(), inner.height() - 10, 5, 5);
    } else if (iconId == QLatin1String("mon")) {
        p.setPen(QPen(QColor(0x4b, 0x55, 0x63), 1.4));
        p.setBrush(QColor(0x18, 0x1c, 0x24));
        p.drawRoundedRect(inner, 6, 6);
        QPainterPath path;
        int yMid = inner.center().y() + 2;
        path.moveTo(inner.x() + 5, yMid);
        path.lineTo(inner.x() + inner.width() * 30 / 100, yMid);
        path.lineTo(inner.x() + inner.width() * 44 / 100, inner.y() + 9);
        path.lineTo(inner.x() + inner.width() * 60 / 100, inner.bottom() - 8);
        path.lineTo(inner.x() + inner.width() * 72 / 100, yMid);
        path.lineTo(inner.right() - 5, yMid);
        p.setPen(QPen(QColor(0x27, 0xae, 0x60), 2.1, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.drawPath(path);
    } else if (iconId == QLatin1String("start")) {
        int s = qMin(inner.width(), inner.height()) * 36 / 100;
        int gap = 3;
        int x0 = inner.center().x() - s - gap / 2;
        int y0 = inner.center().y() - s - gap / 2;
        p.setPen(Qt::NoPen);
        p.setBrush(accent());
        p.drawRoundedRect(x0, y0, s, s, 2.5, 2.5);
        p.setBrush(QColor(0xef, 0xf0, 0xf1, 220));
        p.drawRoundedRect(x0 + s + gap, y0, s, s, 2.5, 2.5);
        p.drawRoundedRect(x0, y0 + s + gap, s, s, 2.5, 2.5);
        p.setBrush(QColor(0x1d, 0x99, 0x93));
        p.drawRoundedRect(x0 + s + gap, y0 + s + gap, s, s, 2.5, 2.5);
    } else {
        p.setPen(QPen(accent(), 1.6));
        p.setBrush(QColor(0x24, 0x30, 0x40));
        p.drawEllipse(inner);
        QFont f = p.font();
        f.setPixelSize(qMax(12, inner.height() / 2));
        f.setBold(true);
        p.setFont(f);
        p.setPen(textPrimary());
        p.drawText(inner, Qt::AlignCenter, QStringLiteral("P"));
    }

    p.restore();
}

} // namespace ShellTheme
