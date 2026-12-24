// EasyPdf Editor - the Plugins window: lists the optional plugins, downloads them from the
// project's GitHub release (SHA-256 checked), updates and removes them.
#pragma once

#include <QString>

class QWidget;

// Shows the window. With `install` set (a plugin id), starts getting that plugin at once and
// returns true when it can be used now (no restart needed).
bool pluginManagerDialog(QWidget* parent, const char* install = nullptr);

// A feature needs plugin `id` and it is missing: says `what`, offers to download it (or how to
// add it by hand). True when the plugin is there afterwards, so the caller can go on.
bool offerPlugin(QWidget* parent, const QString& title, const QString& what, const char* id);
