#pragma once
// Application icon from the Qt resource added by cmake/AppIcon.cmake
// (easypdf_add_app_icon): :/appicon/easypdf-<N>.png for N = 16..256.
// Returns an empty QIcon when the resource is not linked in.
#include <QFile>
#include <QIcon>
#include <QString>

inline QIcon easypdfAppIcon() {
  QIcon icon;
  for (int n : {16, 24, 32, 48, 64, 128, 256}) {
    const QString path = QStringLiteral(":/appicon/easypdf-%1.png").arg(n);
    if (QFile::exists(path)) icon.addFile(path, QSize(n, n));
  }
  return icon;
}
