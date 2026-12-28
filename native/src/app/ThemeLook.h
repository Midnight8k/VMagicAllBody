#pragma once

#include <QByteArray>
#include <QColor>
#include <QHash>
#include <QList>
#include <QString>

// How controls and cards are drawn (see LookPainter).
enum class LookStyle {
    Flat,   // plain fills and outlines, by the style sheet alone
    Gloss,  // glass: bright gradients, inner highlights
    Sketch, // wobbly ink lines, as if drawn by hand
    Fluent, // Windows 11: soft edges, Segoe Fluent Icons on the main buttons
};

// What is behind the cards of the main window (see Backdrop).
enum class LookBackdrop {
    Plain,
    Sky,   // a sky with hills and bubbles; at night in the dark
    Paper, // a ruled sheet; a blackboard in the dark
    Mica,  // the Windows wallpaper, blurred and tinted
};

// A look for the whole app, from an installed theme (see ThemeFile). Plain data: the app does the drawing.
struct ThemeLook
{
    QString key; // extension id + "/" + theme id
    QString name;
    QString description;
    LookStyle style = LookStyle::Flat;
    LookBackdrop backdrop = LookBackdrop::Plain;
    int controlRadius = 4;
    int cardRadius = 8;
    QString fontFamily; // empty: the Windows font
    double fontSize = 1.0; // some fonts look larger or smaller than others at the same size
    QList<QByteArray> fontFiles;
    // By the names in ThemeTokens. Without "accentFill", the Windows accent colour is used.
    QHash<QString, QColor> light;
    QHash<QString, QColor> dark;

    bool operator==(const ThemeLook &) const = default;
};
