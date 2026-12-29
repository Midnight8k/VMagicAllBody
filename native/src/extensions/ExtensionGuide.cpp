#include "extensions/ExtensionGuide.h"

#include <QJsonArray>

namespace {

constexpr qsizetype kMaxTitle = 80;
constexpr qsizetype kMaxText = 1000;
constexpr qsizetype kMaxCode = 4000;
constexpr qsizetype kMinSecret = 8; // hiding a shorter one would blot out ordinary words
constexpr qsizetype kMaxSecret = 500;
constexpr qsizetype kMaxPages = 8;
constexpr qsizetype kMaxSteps = 20;
constexpr int kDots = 12; // however long the secret is

struct Problem { QString text; };

QString text(const QJsonObject &object, const char *key, qsizetype most, bool required = false)
{
    const QJsonValue value = object.value(QLatin1String(key));
    if (value.isUndefined() && !required)
        return {};
    const QString result = value.toString();
    if (!value.isString() || result.size() > most || (required && result.trimmed().isEmpty()))
        throw Problem{QStringLiteral("\"%1\" must be a text of up to %2 characters").arg(QLatin1String(key)).arg(most)};
    return result;
}

QJsonArray list(const QJsonObject &object, const char *key, qsizetype most)
{
    const QJsonArray result = object.value(QLatin1String(key)).toArray();
    if (result.isEmpty() || result.size() > most)
        throw Problem{QStringLiteral("\"%1\" must be a list of 1 to %2 objects").arg(QLatin1String(key)).arg(most)};
    return result;
}

} // namespace

std::optional<ExtensionGuide> ExtensionGuide::parse(const QJsonObject &message, QString *error)
{
    try {
        ExtensionGuide guide;
        guide.title = text(message, "title", kMaxTitle, true);
        guide.intro = text(message, "intro", kMaxText);
        guide.secret = text(message, "secret", kMaxSecret);
        if (!guide.secret.isEmpty() && guide.secret.size() < kMinSecret)
            throw Problem{QStringLiteral("\"secret\" must have at least %1 characters").arg(kMinSecret)};
        for (const QJsonValue &entry : list(message, "pages", kMaxPages)) {
            Page page;
            page.title = text(entry.toObject(), "title", kMaxTitle, true);
            for (const QJsonValue &step : list(entry.toObject(), "steps", kMaxSteps))
                page.steps.append({text(step.toObject(), "text", kMaxText, true), text(step.toObject(), "code", kMaxCode)});
            guide.pages.append(page);
        }
        return guide;
    } catch (const Problem &problem) {
        if (error)
            *error = problem.text;
        return std::nullopt;
    }
}

QString ExtensionGuide::hidden(const QString &code) const
{
    return secret.isEmpty() ? code : QString(code).replace(secret, QString(kDots, QChar(0x2022)));
}
