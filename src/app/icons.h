#pragma once
#include <QColor>
#include <QIcon>
#include <QString>
#include <QStringList>

// Small vector line icons painted at runtime (no image resources). A QIconEngine
// draws them at whatever size and device pixel ratio is asked for, so they stay
// sharp on HiDPI screens. Unknown names give a valid, transparent icon.

// Follows the global scheme set with setIconDarkMode() at paint time, so existing
// icons switch automatically when the scheme changes (widgets just repaint).
QIcon makeIcon(const QString& name);
// Always paints for the given scheme (dark = light strokes for dark backgrounds).
QIcon makeIcon(const QString& name, bool dark);
// One colour for the whole glyph (the tools pane's coloured line icons); follows the scheme
// like makeIcon(name), drawn a little lighter on dark backgrounds.
QIcon makeIcon(const QString& name, QRgb tint);

void setIconDarkMode(bool dark);  // theme::apply() calls this
bool iconDarkMode();

// Every icon name makeIcon() knows (handy for tests / icon sheets).
QStringList iconNames();
