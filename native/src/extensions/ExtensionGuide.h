#pragma once

#include <QJsonObject>
#include <QList>
#include <QString>

#include <optional>

// Instructions that an extension shows its user (the "guide" message in PROTOCOL.md). Every text in it was
// written by the extension: show it as plain text only.
struct ExtensionGuide
{
    struct Step
    {
        QString text;
        QString code; // to copy: a command, or part of a file; may be empty
    };
    struct Page { QString title; QList<Step> steps; };

    QString title;
    QString intro;
    QString secret; // a key inside the codes, which is hidden until the user wants to see it; may be empty
    QList<Page> pages;

    // Returns nullopt and an explanation for the author (in English) if anything is missing or wrong.
    static std::optional<ExtensionGuide> parse(const QJsonObject &message, QString *error);
    // `code` as it is shown while the secret is hidden.
    QString hidden(const QString &code) const;
};
