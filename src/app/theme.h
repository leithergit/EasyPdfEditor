#pragma once

class QApplication;

// A light-weight, macOS-inspired look: Fusion + a palette + a small style sheet.
// No images, no fonts shipped; the platform UI font is kept.
namespace theme {

// Installs the application style. Call it before constructing QApplication:
// Qt then never creates (and on Windows never loads the plugin for) its
// default platform style, which would be thrown away by apply() anyway.
// apply() installs it too when this was not called.
void installStyle();

// Apply (or re-apply at runtime) the light or dark look. Also switches the
// line icons (setIconDarkMode) so existing QIcons from makeIcon() repaint.
void apply(QApplication& app, bool dark);

// True when the OS asks for dark mode (QStyleHints::colorScheme, Qt >= 6.5).
// Keeps reporting the OS preference even after apply() forced the other scheme.
bool systemPrefersDark();

// The scheme last passed to apply().
bool isDark();

}  // namespace theme
