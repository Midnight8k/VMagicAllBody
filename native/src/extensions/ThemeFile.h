#pragma once

#include "app/ThemeLook.h"

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

#include <functional>
#include <optional>

struct ExtensionManifest;

// Reads the theme files of an extension (native/extensions/THEMES.md). They only hold colours, fonts and
// the names of ways to draw that the app knows, so a theme cannot run anything.
namespace ThemeFile {

// Returns the contents of a file inside the extension, or nullopt if it is not there or larger than `maxBytes`.
using Reader = std::function<std::optional<QByteArray>(const QString &path, qint64 maxBytes)>;

// All themes that the manifest names, or nullopt and an explanation for the author (in English) if one of
// them cannot be used. That includes themes that would be hard to read, in the light or in the dark.
std::optional<QList<ThemeLook>> readAll(const ExtensionManifest &manifest, const Reader &reader, const QString &language, QString *error);

Reader folderReader(const QString &folder);

} // namespace ThemeFile
