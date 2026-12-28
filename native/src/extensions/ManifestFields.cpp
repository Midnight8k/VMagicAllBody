#include "extensions/ManifestFields.h"

#include <QJsonDocument>
#include <QRegularExpression>

#include <cmath>
#include <stdexcept>

namespace {

constexpr int kMaxPath = 200;

} // namespace

namespace ManifestFields {

void fail(const QString &message)
{
    throw std::runtime_error(message.toStdString());
}

bool matches(const char *pattern, const QString &text)
{
    return QRegularExpression(QRegularExpression::anchoredPattern(QLatin1String(pattern))).match(text).hasMatch();
}

QJsonObject object(const QByteArray &json, qint64 maxBytes)
{
    if (json.size() > maxBytes)
        fail(QStringLiteral("it is larger than %1 KB").arg(maxBytes / 1024));
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(json, &parseError);
    if (parseError.error != QJsonParseError::NoError)
        fail(QStringLiteral("not valid JSON: %1 (at byte %2)").arg(parseError.errorString()).arg(parseError.offset));
    if (!document.isObject())
        fail(QStringLiteral("it must be a JSON object"));
    return document.object();
}

QString text(const QJsonObject &object, const char *key, int maxLength, bool required)
{
    const QJsonValue value = object.value(QLatin1String(key));
    if (value.isUndefined() && !required)
        return {};
    const QString result = value.toString();
    if (result.trimmed().isEmpty() || result.size() > maxLength)
        fail(QStringLiteral("\"%1\" must be a text of 1 to %2 characters").arg(QLatin1String(key)).arg(maxLength));
    return result;
}

QString localText(const QJsonObject &object, const char *key, const QString &language, int maxLength)
{
    const QJsonValue value = object.value(QLatin1String(key));
    if (!value.isObject())
        return text(object, key, maxLength);
    const QJsonObject texts = value.toObject();
    text(texts, "en", maxLength);
    const QString code = texts.contains(language) ? language : language.section(QLatin1Char('_'), 0, 0);
    return texts.contains(code) ? text(texts, qPrintable(code), maxLength) : texts.value(QLatin1String("en")).toString();
}

double number(const QJsonObject &object, const char *key)
{
    const QJsonValue value = object.value(QLatin1String(key));
    if (!value.isDouble() || !std::isfinite(value.toDouble()))
        fail(QStringLiteral("\"%1\" must be a number").arg(QLatin1String(key)));
    return value.toDouble();
}

QString filePath(const QJsonObject &object, const char *key, bool required)
{
    const QString path = text(object, key, kMaxPath, required);
    if (!path.isEmpty() && !isSafeRelativePath(path))
        fail(QStringLiteral("\"%1\" must be the path of a file inside the extension, with / between folders").arg(QLatin1String(key)));
    return path;
}

} // namespace ManifestFields

// Windows keeps these names for devices, whatever follows the first dot.
bool isWindowsDeviceName(const QString &part)
{
    static const QRegularExpression device(QStringLiteral("^(con|prn|aux|nul|com[0-9]|lpt[0-9])(\\..*)?$"),
                                           QRegularExpression::CaseInsensitiveOption);
    return device.match(part).hasMatch();
}

bool isSafeRelativePath(const QString &path)
{
    // Also refuses control characters and what Windows does not allow in names.
    if (path.isEmpty() || !ManifestFields::matches("[^\\x00-\\x1f\\\\:*?\"<>|]+", path))
        return false;
    for (const QString &part : path.split(QLatin1Char('/'))) { // an empty part: a leading, trailing or double slash
        if (part.isEmpty() || part.endsWith(QLatin1Char('.')) || part.endsWith(QLatin1Char(' ')) || isWindowsDeviceName(part))
            return false;
    }
    return true;
}
