#pragma once

#include <QString>

#include <span>

class QCoreApplication;

// Interface languages. English is the source language (built in); the others are Qt translations
// compiled into the executable (translations/*.ts, see CMakeLists.txt).
struct UiLanguage
{
    const char *code;       // Qt locale name, e.g. "pt_BR"
    const char *nativeName; // the language's own name, shown untranslated in the language list
};

// Every supported language, English first.
std::span<const UiLanguage> uiLanguages();

// The saved choice: a code from uiLanguages(), or empty to follow Windows' display language.
QString savedUiLanguage();
void saveUiLanguage(const QString &code);

// The language to show: `override` (the --language option) if supported, else the saved choice, else
// the first of Windows' preferred languages that is supported, else English.
QString resolveUiLanguage(const QString &override);

// The language installUiTranslators() was last asked for: what the interface shows now.
QString currentUiLanguage();

// Installs the app's and Qt's own translations (standard dialogs) for `code`. English installs none.
void installUiTranslators(QCoreApplication &app, const QString &code);
