#pragma once
#include <QIcon>
#include <QString>

// Small vector icons painted at runtime, so the app ships no image resources.
QIcon makeIcon(const QString& name);
