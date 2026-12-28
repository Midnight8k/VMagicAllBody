#pragma once

#include <QJsonObject>
#include <QString>

// Reading the JSON files of an extension: its manifest.json and its theme files. Each function throws
// std::runtime_error with an explanation for the author (in English) if a field is missing or wrong.
namespace ManifestFields {

[[noreturn]] void fail(const QString &message);
bool matches(const char *pattern, const QString &text); // the whole text
QJsonObject object(const QByteArray &json, qint64 maxBytes);
QString text(const QJsonObject &object, const char *key, int maxLength, bool required = true);
// One text, or an object with one text per language ("en" required).
QString localText(const QJsonObject &object, const char *key, const QString &language, int maxLength);
double number(const QJsonObject &object, const char *key);
QString filePath(const QJsonObject &object, const char *key, bool required); // inside the extension

} // namespace ManifestFields

// Whether `path` names a file inside a folder and nothing else: relative, "/" separators, no "..", no drive
// or stream (":"), no Windows device names, no part that ends in a dot or space.
bool isSafeRelativePath(const QString &path);
bool isWindowsDeviceName(const QString &part);
