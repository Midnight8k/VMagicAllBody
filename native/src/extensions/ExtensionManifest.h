#pragma once

#include <QByteArray>
#include <QFlags>
#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QString>
#include <QStringList>
#include <QVersionNumber>

#include <optional>

// What an extension may do through the app (docs/extensions-design.md, section 7).
enum class ExtensionPermission {
    PoseRead = 0x1,   // "pose.read": see the avatar's pose and expressions
    PoseWrite = 0x2,  // "pose.write": move the avatar and change its expressions
    AppControl = 0x4, // "app.control": body mode, hand tracking, calibration
    AppManage = 0x8,  // "app.manage": every control of the app (AppControl), and pictures of the avatar
};
Q_DECLARE_FLAGS(ExtensionPermissions, ExtensionPermission)
Q_DECLARE_OPERATORS_FOR_FLAGS(ExtensionPermissions)

QString permissionName(ExtensionPermission permission); // as written in manifests and messages
QList<ExtensionPermission> allPermissions();

// One entry of the extension's own settings, which the app shows for it.
struct ExtensionSetting
{
    enum class Type { Toggle, Choice, Number, Text, Action, };
    struct Option { QString value; QString label; };
    static constexpr int kMaxTextLength = 500; // of a Text value

    QString key;
    Type type = Type::Toggle;
    QString label;
    QJsonValue defaultValue; // undefined for Action
    QList<Option> options;   // Choice
    double minimum = 0.0;    // Number
    double maximum = 1.0;
    double step = 0.1;

    bool accepts(const QJsonValue &value) const; // never for an Action
};

// The checked contents of an extension's manifest.json. Every text in it was written by the extension's
// author: show it as plain text only.
struct ExtensionManifest
{
    static constexpr int kApiVersion = 1; // newest extension protocol this app speaks
    static constexpr qint64 kMaxBytes = 256 * 1024;

    QString id; // also a folder name, so it is limited to safe characters
    QString name;
    QVersionNumber version;
    QString author;
    QString description;
    QString homepage; // http(s) or empty
    QString icon;     // path inside the extension, or empty
    int api = kApiVersion;
    QVersionNumber minAppVersion;
    // Either a program, or themes, which are data only.
    QString program;    // path of an .exe inside the extension
    QStringList themes; // paths of theme files inside the extension
    QStringList arguments;
    ExtensionPermissions permissions;
    QList<ExtensionSetting> settings;

    // Texts that come in several languages are taken in `language` ("pt_BR"), else in English. Returns
    // nullopt and an explanation for the author (in English) if anything is missing or wrong.
    static std::optional<ExtensionManifest> parse(const QByteArray &json, const QString &language, const QVersionNumber &appVersion,
                                                  QString *error);
    // Reads `folder`/manifest.json.
    static std::optional<ExtensionManifest> load(const QString &folder, const QString &language, const QVersionNumber &appVersion,
                                                 QString *error);

    bool hasProgram() const { return !program.isEmpty(); }
    QJsonObject defaultSettings() const;
    // One valid value for every setting: from `values` where it fits, else the default. For values that were
    // saved earlier, perhaps with another version of the extension.
    QJsonObject checkedSettings(const QJsonObject &values) const;
};
