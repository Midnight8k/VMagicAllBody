#pragma once

#include <QColor>
#include <QObject>
#include <QString>

class QApplication;

// Colour roles, named after Fluent 2 (the Windows 11 design language) so they map one to one onto it.
// Every colour in the UI comes from here; nothing else hard-codes a colour.
struct ThemeTokens
{
    bool dark = true;
    QColor solidBackgroundBase;  // window background
    QColor cardBackground;       // grouped content (cards, panels, menus)
    QColor controlFill;          // buttons, inputs
    QColor controlFillHover;
    QColor controlFillPressed;
    QColor controlStroke;        // control outlines; >= 3:1 against the card (WCAG 1.4.11)
    QColor cardStroke;           // decorative card outline
    QColor dividerStroke;
    QColor textPrimary;          // >= 4.5:1 on cards
    QColor textSecondary;        // >= 4.5:1 on cards
    QColor textDisabled;
    QColor accentFill;           // interactive only: primary buttons, selection, toggles, sliders
    QColor accentFillHover;
    QColor accentFillPressed;
    QColor textOnAccent;         // >= 4.5:1 on accentFill
    QColor focusStroke;          // keyboard focus ring
    QColor successForeground;    // status that is good ("tracking", "voice detected")
    QColor cautionForeground;
    QColor criticalForeground;
    QColor criticalBackground;
    QColor subtleFillHover;      // hover on borderless items (tabs, menu items)
};

// Modular type scale (Minor Third, 1.2) on a 16 px body at 96 DPI, in points so it follows the
// Windows text scaling setting. At most four of these are used on one screen.
struct TypeScale
{
    static constexpr double kRatio = 1.2;
    static constexpr double body = 12.0;              // ms(0) = 16 px
    static constexpr double caption = body / kRatio;  // ms(-1) ~ 13 px: metadata, chips, status
    static constexpr double subtitle = body * kRatio; // ms(1) ~ 19 px: section headings
    static constexpr double title = body * kRatio * kRatio; // ms(2) ~ 23 px: page titles
};

// Installs the app-wide look (style, palette, font, style sheet) and keeps it in step with the
// Windows light/dark setting while the app runs.
class Theme : public QObject
{
    Q_OBJECT

public:
    static Theme &instance();

    void install(QApplication &app);
    // Light, dark, or Qt::ColorScheme::Unknown to follow Windows. Saved and applied immediately.
    void setColorSchemePreference(Qt::ColorScheme scheme);
    Qt::ColorScheme colorSchemePreference() const { return m_preference; }
    const ThemeTokens &tokens() const { return m_tokens; }
    // Windows "Animation effects" off -> animations become instant (no Qt-wide equivalent exists).
    static bool reducedMotion();
    // WCAG 2.2 contrast ratio between two colours (1..21).
    static double contrast(const QColor &a, const QColor &b);

signals:
    void changed();

private:
    Theme() = default;
    void apply();
    static ThemeTokens makeTokens(bool dark, const QColor &systemAccent);
    static QString styleSheet(const ThemeTokens &t);

    QApplication *m_app = nullptr;
    Qt::ColorScheme m_preference = Qt::ColorScheme::Unknown;
    ThemeTokens m_tokens;
};
