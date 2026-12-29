#include "extensions/ExtensionManifest.h"

#include "extensions/ManifestFields.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QSet>
#include <QUrl>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

using namespace ManifestFields;

namespace {

constexpr int kMaxId = 64;
constexpr int kMaxName = 60;
constexpr int kMaxDescription = 300;
constexpr int kMaxLabel = 80;
constexpr int kMaxPath = 200;
constexpr int kMaxText = ExtensionSetting::kMaxTextLength; // values of settings, arguments, web addresses
constexpr int kMaxArguments = 32;
constexpr int kMaxSettings = 40;
constexpr int kMaxOptions = 40;
constexpr int kMaxThemes = 20;

constexpr std::pair<ExtensionPermission, const char *> kPermissions[] = {
    {ExtensionPermission::PoseRead, "pose.read"},
    {ExtensionPermission::PoseWrite, "pose.write"},
    {ExtensionPermission::AppControl, "app.control"},
    {ExtensionPermission::AppManage, "app.manage"},
};

QVersionNumber versionNumber(const QJsonObject &object, const char *key)
{
    const QString value = object.value(QLatin1String(key)).toString();
    if (!matches("\\d{1,6}\\.\\d{1,6}\\.\\d{1,6}", value))
        fail(QStringLiteral("\"%1\" must be a version such as 1.0.0").arg(QLatin1String(key)));
    return QVersionNumber::fromString(value);
}

void readChoice(const QJsonObject &object, const QString &language, ExtensionSetting &setting)
{
    const QJsonArray options = object.value(QLatin1String("options")).toArray();
    if (options.isEmpty() || options.size() > kMaxOptions)
        fail(QStringLiteral("a choice needs 1 to %1 \"options\"").arg(kMaxOptions));
    QSet<QString> values;
    for (const QJsonValue &entry : options) {
        const QJsonObject option = entry.toObject();
        const QString value = text(option, "value", kMaxText);
        if (values.contains(value))
            fail(QStringLiteral("option \"%1\" appears twice").arg(value));
        values.insert(value);
        setting.options.append({value, localText(option, "label", language, kMaxLabel)});
    }
    if (!values.contains(setting.defaultValue.toString()))
        fail(QStringLiteral("\"default\" must be one of the options"));
}

void readNumber(const QJsonObject &object, ExtensionSetting &setting)
{
    setting.minimum = number(object, "min");
    setting.maximum = number(object, "max");
    setting.step = number(object, "step");
    const double value = number(object, "default");
    if (setting.minimum >= setting.maximum || setting.step <= 0.0 || value < setting.minimum || value > setting.maximum)
        fail(QStringLiteral("a number needs \"min\" below \"max\", a \"step\" above 0 and a \"default\" in between"));
}

ExtensionSetting readSetting(const QJsonObject &object, const QString &language)
{
    ExtensionSetting setting;
    setting.key = object.value(QLatin1String("key")).toString();
    if (!matches("[A-Za-z][A-Za-z0-9_]{0,39}", setting.key))
        fail(QStringLiteral("\"key\" must be 1 to 40 letters, digits or _, starting with a letter"));
    setting.label = localText(object, "label", language, kMaxLabel);
    setting.defaultValue = object.value(QLatin1String("default"));

    const QString type = object.value(QLatin1String("type")).toString();
    if (type == QLatin1String("toggle")) {
        setting.type = ExtensionSetting::Type::Toggle;
        if (!setting.defaultValue.isBool())
            fail(QStringLiteral("\"default\" must be true or false"));
    } else if (type == QLatin1String("choice")) {
        setting.type = ExtensionSetting::Type::Choice;
        readChoice(object, language, setting);
    } else if (type == QLatin1String("number")) {
        setting.type = ExtensionSetting::Type::Number;
        readNumber(object, setting);
    } else if (type == QLatin1String("text")) {
        setting.type = ExtensionSetting::Type::Text;
        if (!setting.defaultValue.isString() || setting.defaultValue.toString().size() > kMaxText)
            fail(QStringLiteral("\"default\" must be a text of up to %1 characters").arg(kMaxText));
    } else if (type == QLatin1String("action")) {
        setting.type = ExtensionSetting::Type::Action;
        setting.defaultValue = QJsonValue::Undefined;
    } else {
        fail(QStringLiteral("\"type\" must be toggle, choice, number, text or action"));
    }
    return setting;
}

ExtensionPermissions readPermissions(const QJsonValue &value)
{
    if (!value.isUndefined() && !value.isArray())
        fail(QStringLiteral("\"permissions\" must be a list"));
    ExtensionPermissions permissions;
    for (const QJsonValue &entry : value.toArray()) {
        bool known = false;
        for (const auto &[permission, name] : kPermissions) {
            if (entry.toString() == QLatin1String(name)) {
                permissions |= permission;
                known = true;
            }
        }
        if (!known)
            fail(QStringLiteral("unknown permission \"%1\"").arg(entry.toString().left(kMaxName)));
    }
    return permissions;
}

ExtensionManifest read(const QByteArray &json, const QString &language, const QVersionNumber &appVersion)
{
    const QJsonObject root = object(json, ExtensionManifest::kMaxBytes);
    if (root.value(QLatin1String("manifest")).toInt() != 1)
        fail(QStringLiteral("\"manifest\" must be 1"));

    ExtensionManifest m;
    // Before the rest, which a newer version may have changed.
    m.api = root.value(QLatin1String("api")).toInt();
    if (m.api < 1)
        fail(QStringLiteral("\"api\" must be %1").arg(ExtensionManifest::kApiVersion));
    m.minAppVersion = versionNumber(root, "minAppVersion");
    if (m.minAppVersion > appVersion)
        fail(QStringLiteral("it needs VMagic All Body %1 or newer").arg(m.minAppVersion.toString()));
    if (m.api > ExtensionManifest::kApiVersion)
        fail(QStringLiteral("it needs a newer VMagic All Body (extension protocol %1)").arg(m.api));

    m.id = root.value(QLatin1String("id")).toString();
    if (m.id.size() > kMaxId || !matches("[a-z0-9]+(-+[a-z0-9]+)*(\\.[a-z0-9]+(-+[a-z0-9]+)*)+", m.id))
        fail(QStringLiteral("\"id\" must be like com.example.name: up to %1 lower-case letters, digits, - and dots").arg(kMaxId));
    for (const QString &part : m.id.split(QLatin1Char('.'))) {
        if (isWindowsDeviceName(part))
            fail(QStringLiteral("\"id\" contains \"%1\", a name that Windows keeps for itself").arg(part));
    }
    m.name = localText(root, "name", language, kMaxName);
    m.version = versionNumber(root, "version");
    m.author = text(root, "author", kMaxName);
    m.description = localText(root, "description", language, kMaxDescription);
    m.homepage = text(root, "homepage", kMaxText, false);
    if (const QUrl url(m.homepage, QUrl::StrictMode); !m.homepage.isEmpty()
        && (!url.isValid() || url.host().isEmpty() || (url.scheme() != QLatin1String("https") && url.scheme() != QLatin1String("http"))))
        fail(QStringLiteral("\"homepage\" must be a web address"));
    m.icon = filePath(root, "icon", false);

    // Either a program or themes: what only adds colours and fonts must not be able to run anything.
    const QJsonValue themes = root.value(QLatin1String("themes"));
    if (!themes.isUndefined()) {
        for (const char *key : {"run", "permissions", "settings"}) {
            if (root.contains(QLatin1String(key)))
                fail(QStringLiteral("an extension with \"themes\" cannot have \"%1\"").arg(QLatin1String(key)));
        }
        const QJsonArray paths = themes.toArray();
        if (paths.isEmpty() || paths.size() > kMaxThemes)
            fail(QStringLiteral("\"themes\" must be a list of 1 to %1 theme files").arg(kMaxThemes));
        for (const QJsonValue &path : paths) {
            if (path.toString().size() > kMaxPath || !isSafeRelativePath(path.toString()) || m.themes.contains(path.toString()))
                fail(QStringLiteral("\"themes\" must name different files inside the extension, with / between folders"));
            m.themes.append(path.toString());
        }
        return m;
    }

    const QJsonObject run = root.value(QLatin1String("run")).toObject();
    m.program = filePath(run, "program", true);
    if (!m.program.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive))
        fail(QStringLiteral("\"program\" must be an .exe file"));
    const QJsonArray arguments = run.value(QLatin1String("arguments")).toArray();
    if (arguments.size() > kMaxArguments)
        fail(QStringLiteral("more than %1 \"arguments\"").arg(kMaxArguments));
    for (const QJsonValue &argument : arguments) {
        if (!argument.isString() || argument.toString().size() > kMaxText)
            fail(QStringLiteral("\"arguments\" must be texts of up to %1 characters").arg(kMaxText));
        m.arguments.append(argument.toString());
    }

    m.permissions = readPermissions(root.value(QLatin1String("permissions")));
    const QJsonArray settings = root.value(QLatin1String("settings")).toArray();
    if (settings.size() > kMaxSettings)
        fail(QStringLiteral("more than %1 \"settings\"").arg(kMaxSettings));
    QSet<QString> keys;
    for (qsizetype i = 0; i < settings.size(); ++i) {
        try {
            m.settings.append(readSetting(settings.at(i).toObject(), language));
        } catch (const std::runtime_error &e) {
            fail(QStringLiteral("setting %1: %2").arg(i + 1).arg(QString::fromUtf8(e.what())));
        }
        const QString &key = m.settings.last().key;
        if (keys.contains(key))
            fail(QStringLiteral("two settings have the key \"%1\"").arg(key));
        keys.insert(key);
    }
    return m;
}

} // namespace

QString permissionName(ExtensionPermission permission)
{
    for (const auto &[known, name] : kPermissions) {
        if (known == permission)
            return QLatin1String(name);
    }
    return {};
}

QList<ExtensionPermission> allPermissions()
{
    QList<ExtensionPermission> list;
    for (const auto &entry : kPermissions)
        list.append(entry.first);
    return list;
}

std::optional<ExtensionManifest> ExtensionManifest::parse(const QByteArray &json, const QString &language,
                                                          const QVersionNumber &appVersion, QString *error)
{
    try {
        return read(json, language, appVersion);
    } catch (const std::runtime_error &e) {
        if (error)
            *error = QStringLiteral("manifest.json: %1").arg(QString::fromUtf8(e.what()));
        return std::nullopt;
    }
}

std::optional<ExtensionManifest> ExtensionManifest::load(const QString &folder, const QString &language,
                                                         const QVersionNumber &appVersion, QString *error)
{
    QFile file(QDir(folder).filePath(QStringLiteral("manifest.json")));
    if (!file.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QStringLiteral("manifest.json: %1").arg(file.errorString());
        return std::nullopt;
    }
    return parse(file.read(kMaxBytes + 1), language, appVersion, error);
}

QJsonObject ExtensionManifest::defaultSettings() const
{
    return checkedSettings({});
}

QJsonObject ExtensionManifest::checkedSettings(const QJsonObject &values) const
{
    QJsonObject checked;
    for (const ExtensionSetting &setting : settings) {
        if (setting.type == ExtensionSetting::Type::Action)
            continue;
        const QJsonValue value = values.value(setting.key);
        checked.insert(setting.key, setting.accepts(value) ? value : setting.defaultValue);
    }
    return checked;
}

bool ExtensionSetting::accepts(const QJsonValue &value) const
{
    switch (type) {
    case Type::Toggle:
        return value.isBool();
    case Type::Choice:
        return value.isString()
               && std::any_of(options.cbegin(), options.cend(), [&](const Option &option) { return option.value == value.toString(); });
    case Type::Number:
        return value.isDouble() && value.toDouble() >= minimum && value.toDouble() <= maximum;
    case Type::Text:
        return value.isString() && value.toString().size() <= kMaxTextLength;
    case Type::Action:
        break;
    }
    return false;
}
