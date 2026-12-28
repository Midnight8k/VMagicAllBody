#include "app/Language.h"

#include <QCoreApplication>
#include <QLocale>
#include <QSettings>
#include <QTranslator>

#include <array>

namespace {

const QString kLanguageKey = QStringLiteral("general/language");

constexpr std::array<UiLanguage, 6> kLanguages = {{
    {"en", "English"},
    {"pt_BR", "Português (Brasil)"},
    {"es", "Español"},
    {"fr", "Français"},
    {"ja", "日本語"},
    {"zh_CN", "简体中文"},
}};

bool supported(const QString &code)
{
    for (const UiLanguage &l : kLanguages) {
        if (code == QLatin1String(l.code))
            return true;
    }
    return false;
}

// Maps a locale name ("pt-PT", "es_MX", "ja") onto a supported language, or empty.
QString matchLocale(QString name)
{
    name.replace(QLatin1Char('-'), QLatin1Char('_'));
    if (supported(name))
        return name;
    const QString language = name.section(QLatin1Char('_'), 0, 0).toLower();
    if (language == QLatin1String("pt"))
        return QStringLiteral("pt_BR"); // the only Portuguese we have
    if (language == QLatin1String("zh"))
        return QStringLiteral("zh_CN"); // the only Chinese we have, for Traditional Chinese too ("zh-Hant-TW")
    return supported(language) ? language : QString();
}

QString g_currentLanguage = QStringLiteral("en");

} // namespace

std::span<const UiLanguage> uiLanguages()
{
    return kLanguages;
}

QString savedUiLanguage()
{
    const QString code = QSettings().value(kLanguageKey).toString();
    return supported(code) ? code : QString();
}

void saveUiLanguage(const QString &code)
{
    if (code.isEmpty())
        QSettings().remove(kLanguageKey);
    else
        QSettings().setValue(kLanguageKey, code);
}

QString resolveUiLanguage(const QString &override)
{
    if (const QString code = matchLocale(override); !code.isEmpty())
        return code;
    if (const QString saved = savedUiLanguage(); !saved.isEmpty())
        return saved;
    for (const QString &name : QLocale::system().uiLanguages()) {
        if (const QString code = matchLocale(name); !code.isEmpty())
            return code;
    }
    return QStringLiteral("en");
}

QString currentUiLanguage()
{
    return g_currentLanguage;
}

void installUiTranslators(QCoreApplication &app, const QString &code)
{
    g_currentLanguage = supported(code) ? code : QStringLiteral("en");
    if (code == QLatin1String("en") || !supported(code))
        return;
    QLocale::setDefault(QLocale(code));
    // The app's strings, then Qt's (file and colour dialogs, standard buttons); both are compiled in.
    for (const QString &file : {QStringLiteral(":/i18n/vmagicallbody_%1.qm").arg(code), QStringLiteral(":/i18n/qtbase_%1.qm").arg(code)}) {
        auto *translator = new QTranslator(&app);
        if (translator->load(file))
            QCoreApplication::installTranslator(translator);
        else
            delete translator;
    }
}
