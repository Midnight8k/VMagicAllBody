#include "extensions/ThemeFile.h"

#include "app/Theme.h"
#include "extensions/ExtensionManifest.h"
#include "extensions/ManifestFields.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QSet>

#include <stdexcept>
#include <utility>

using namespace ManifestFields;

namespace {

constexpr qint64 kMaxThemeBytes = 64 * 1024;
constexpr qint64 kMaxFontBytes = 4 * 1024 * 1024;
constexpr int kMaxFonts = 4;
constexpr int kMaxName = 40;
constexpr int kMaxDescription = 200;
constexpr int kMaxFontName = 60;
constexpr int kMaxRadius = 16;
constexpr double kMinFontSize = 0.8; // smaller text than the user chose would be hard to read
constexpr double kMaxFontSize = 1.3;

constexpr std::pair<const char *, LookStyle> kStyles[] = {
    {"flat", LookStyle::Flat}, {"gloss", LookStyle::Gloss}, {"sketch", LookStyle::Sketch}, {"fluent", LookStyle::Fluent}};
constexpr std::pair<const char *, LookBackdrop> kBackdrops[] = {
    {"plain", LookBackdrop::Plain}, {"sky", LookBackdrop::Sky}, {"paper", LookBackdrop::Paper}, {"mica", LookBackdrop::Mica}};

template <typename Value, size_t Count>
Value choice(const QJsonObject &object, const char *key, const std::pair<const char *, Value> (&choices)[Count])
{
    const QJsonValue value = object.value(QLatin1String(key));
    if (value.isUndefined())
        return choices[0].second;
    QStringList names;
    for (const auto &[name, meaning] : choices) {
        if (value.toString() == QLatin1String(name))
            return meaning;
        names.append(QLatin1String(name));
    }
    fail(QStringLiteral("\"%1\" must be one of: %2").arg(QLatin1String(key), names.join(QStringLiteral(", "))));
}

int radius(const QJsonObject &object, const char *key, int usual)
{
    if (!object.contains(QLatin1String(key)))
        return usual;
    const double value = number(object, key);
    if (value < 0 || value > kMaxRadius)
        fail(QStringLiteral("\"%1\" must be 0 to %2").arg(QLatin1String(key)).arg(kMaxRadius));
    return static_cast<int>(value);
}

QHash<QString, QColor> colours(const QJsonObject &root, const char *key)
{
    const QJsonValue value = root.value(QLatin1String(key));
    if (!value.isObject())
        fail(QStringLiteral("\"%1\" must be an object with colours").arg(QLatin1String(key)));
    QHash<QString, QColor> result;
    const QJsonObject object = value.toObject();
    for (auto it = object.begin(); it != object.end(); ++it) {
        const Theme::ColourRole role = Theme::colourRole(it.key());
        if (role == Theme::ColourRole::Unknown)
            fail(QStringLiteral("\"%1\": unknown colour \"%2\"").arg(QLatin1String(key), it.key().left(kMaxName)));
        const QString text = it.value().toString();
        // Contrast can only be checked for solid colours.
        const bool solid = matches("#[0-9A-Fa-f]{6}", text);
        if (!solid && !(role == Theme::ColourRole::Decorative && matches("#[0-9A-Fa-f]{8}", text)))
            fail(QStringLiteral("\"%1\": \"%2\" must be a colour such as #1A2B3C").arg(QLatin1String(key), it.key()));
        result.insert(it.key(), QColor(text));
    }
    return result;
}

void readFont(const QJsonObject &font, const QString &folder, const ThemeFile::Reader &reader, ThemeLook &look)
{
    look.fontFamily = text(font, "family", kMaxFontName);
    if (font.contains(QLatin1String("size"))) {
        look.fontSize = number(font, "size");
        if (look.fontSize < kMinFontSize || look.fontSize > kMaxFontSize)
            fail(QStringLiteral("the font's \"size\" must be %1 to %2").arg(kMinFontSize).arg(kMaxFontSize));
    }
    const QJsonArray files = font.value(QLatin1String("files")).toArray();
    if (files.size() > kMaxFonts)
        fail(QStringLiteral("more than %1 font \"files\"").arg(kMaxFonts));
    for (const QJsonValue &file : files) {
        const QString path = file.toString();
        if (!isSafeRelativePath(path))
            fail(QStringLiteral("font \"files\" must be paths next to the theme file, with / between folders"));
        const auto data = reader(folder + path, kMaxFontBytes);
        if (!data)
            fail(QStringLiteral("the font \"%1\" is missing or larger than %2 MB").arg(path).arg(kMaxFontBytes / (1024 * 1024)));
        if (!data->startsWith("OTTO") && !data->startsWith(QByteArrayView("\0\1\0\0", 4)))
            fail(QStringLiteral("\"%1\" is not a TrueType or OpenType font").arg(path));
        look.fontFiles.append(*data);
    }
}

ThemeLook read(const QString &extension, const QString &path, const ThemeFile::Reader &reader, const QString &language)
{
    const auto json = reader(path, kMaxThemeBytes);
    if (!json)
        fail(QStringLiteral("it is missing or larger than %1 KB").arg(kMaxThemeBytes / 1024));
    const QJsonObject root = object(*json, kMaxThemeBytes);
    if (root.value(QLatin1String("theme")).toInt() != 1)
        fail(QStringLiteral("\"theme\" must be 1"));
    ThemeLook look;
    const QString id = root.value(QLatin1String("id")).toString();
    if (!matches("[a-z0-9]+(-[a-z0-9]+)*", id) || id.size() > kMaxName)
        fail(QStringLiteral("\"id\" must be up to %1 lower-case letters, digits and -").arg(kMaxName));
    look.key = extension + QLatin1Char('/') + id;
    look.name = localText(root, "name", language, kMaxName);
    look.description = localText(root, "description", language, kMaxDescription);
    look.style = choice(root, "style", kStyles);
    look.backdrop = choice(root, "backdrop", kBackdrops);
    look.controlRadius = radius(root, "controlRadius", look.controlRadius);
    look.cardRadius = radius(root, "cardRadius", look.cardRadius);
    if (root.contains(QLatin1String("font")))
        readFont(root.value(QLatin1String("font")).toObject(), path.left(path.lastIndexOf(QLatin1Char('/')) + 1), reader, look);
    look.light = colours(root, "light");
    look.dark = colours(root, "dark");
    for (const bool dark : {false, true}) {
        if (const QString problem = Theme::readingProblem(look, dark); !problem.isEmpty())
            fail(QStringLiteral("\"%1\": %2").arg(QLatin1String(dark ? "dark" : "light"), problem));
    }
    return look;
}

} // namespace

std::optional<QList<ThemeLook>> ThemeFile::readAll(const ExtensionManifest &manifest, const Reader &reader, const QString &language,
                                                   QString *error)
{
    QList<ThemeLook> looks;
    QSet<QString> keys;
    for (const QString &path : manifest.themes) {
        try {
            looks.append(read(manifest.id, path, reader, language));
            if (keys.contains(looks.last().key))
                fail(QStringLiteral("another theme has the same \"id\""));
            keys.insert(looks.last().key);
        } catch (const std::runtime_error &e) {
            if (error)
                *error = QStringLiteral("%1: %2").arg(path, QString::fromUtf8(e.what()));
            return std::nullopt;
        }
    }
    return looks;
}

ThemeFile::Reader ThemeFile::folderReader(const QString &folder)
{
    return [folder](const QString &path, qint64 maxBytes) -> std::optional<QByteArray> {
        QFile file(QDir(folder).filePath(path));
        if (!file.open(QIODevice::ReadOnly) || file.size() > maxBytes)
            return std::nullopt;
        return file.readAll();
    };
}
