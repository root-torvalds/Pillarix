#pragma once

#include <QColor>
#include <cstdint>

namespace PxTheme {

inline constexpr int kPanelHeight   = 44;
inline constexpr int kTitleHeight   = 32;
inline constexpr int kWindowRadius  = 8;
inline constexpr int kResizeBorder  = 6;
inline constexpr int kMinWinW       = 180;
inline constexpr int kMinWinH       = 110;

inline QColor bgDesktopTop()    { return QColor(0x11, 0x16, 0x22); }
inline QColor bgDesktopBot()    { return QColor(0x18, 0x28, 0x3e); }
inline QColor bgGlowAccent()    { return QColor(0x3d, 0xae, 0xe9); }
inline QColor bgGlowTeal()      { return QColor(0x1d, 0x99, 0x93); }

inline QColor panelBg()         { return QColor(0x1b, 0x1f, 0x26, 238); }
inline QColor panelBorder()     { return QColor(0x3a, 0x42, 0x4e); }
inline QColor surfaceBg()       { return QColor(0x23, 0x27, 0x2e); }
inline QColor surfaceHover()    { return QColor(0x2f, 0x35, 0x3f); }
inline QColor titleActive()     { return QColor(0x2a, 0x2f, 0x38); }
inline QColor titleInactive()   { return QColor(0x21, 0x25, 0x2c); }
inline QColor borderActive()    { return QColor(0x3d, 0xae, 0xe9, 200); }
inline QColor borderInactive()  { return QColor(0x3a, 0x41, 0x4c); }
inline QColor accent()          { return QColor(0x3d, 0xae, 0xe9); }
inline QColor closeHover()      { return QColor(0xda, 0x44, 0x53); }
inline QColor textPrimary()     { return QColor(0xef, 0xf0, 0xf1); }
inline QColor textSecondary()   { return QColor(0x9a, 0xa3, 0xaf); }

} // namespace PxTheme
