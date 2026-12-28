#pragma once

#include "app/ThemeLook.h"

#include <QColor>
#include <QList>
#include <QObject>
#include <QString>

class QApplication;
class QFont;

// Colour roles, named after Fluent 2 (the Windows 11 design language) so they map one to one onto it.
// Every colour in the UI comes from here; nothing else hard-codes a colour.
struct ThemeTokens
{
    bool dark = true;
    bool highContrast = false;
    int focusWidth = 2;          // keyboard focus ring, in pixels
    QColor solidBackgroundBase;  // window background
    QColor cardBackground;       // grouped content (cards, panels, menus)
    QColor controlFill;          // buttons, inputs
    QColor controlFillHover;
    QColor controlFillPressed;
    QColor controlStroke;        // control outlines; >= 3:1 against the card (WCAG 1.4.11)
    QColor controlEdge;          // decorative outline of buttons, whose text says what they are; may be see-through
    QColor controlEdgeStrong;    // the same, where the light makes it stand out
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
    QColor subtleFillHover;      // hover on borderless items (tabs)
    // The skeleton view; its bones are >= 3:1 against its background.
    QColor viewportBackground;
    QColor viewportGrid;
    QColor viewportText;
    QColor boneLeft;
    QColor boneRight;
    QColor boneCentre;
    QColor faceDirection;
};

// Modular type scale (Minor Third, 1.2) on a 16 px body at 96 DPI, in points so it follows the display
// scaling; Theme::textScale() is applied on top. At most four of these are used on one screen.
struct TypeScale
{
    static constexpr double kRatio = 1.2;
    static constexpr double body = 12.0;              // ms(0) = 16 px
    static constexpr double caption = body / kRatio;  // ms(-1) ~ 13 px: metadata, chips, status
    static constexpr double subtitle = body * kRatio; // ms(1) ~ 19 px: section headings
    static constexpr double title = body * kRatio * kRatio; // ms(2) ~ 23 px: page titles
};

// Installs the app-wide look (style, palette, font, style sheet) and keeps it in step with Windows
// (light/dark, contrast themes, text size) while the app runs. Every choice is saved and applied at once.
class Theme : public QObject
{
    Q_OBJECT

public:
    static Theme &instance();

    static constexpr int kMinTextSize = 100; // per cent
    static constexpr int kMaxTextSize = 200;
    static constexpr int kTextSizes[] = {100, 110, 125, 150, 175, 200};

    void install(QApplication &app);
    // Light, dark, or Qt::ColorScheme::Unknown to follow Windows. Saved and applied immediately.
    void setColorSchemePreference(Qt::ColorScheme scheme);
    Qt::ColorScheme colorSchemePreference() const { return m_preference; }
    // Black on white or white on black, for both light and dark. A Windows contrast theme always wins.
    void setHighContrastPreference(bool on);
    bool highContrastPreference() const { return m_highContrast; }
    // Font family of the interface; empty for the Windows one. A font that is no longer installed is ignored.
    void setFontPreference(const QString &family);
    QString fontPreference() const { return m_font; }
    // Text size in per cent (kMinTextSize..kMaxTextSize); 0 follows the Windows accessibility setting.
    void setTextSizePreference(int percent);
    int textSizePreference() const { return m_textSize; }
    // The installed looks that can be chosen; the saved one is shown as soon as it is among them.
    void setLooks(const QList<ThemeLook> &looks);
    const QList<ThemeLook> &looks() const { return m_looks; }
    // One of looks() by its key; empty for the app's own look. High contrast keeps only the font of a look.
    void setLookPreference(const QString &key);
    QString lookPreference() const { return m_look.key; } // empty if the saved one is not installed
    // The next larger (+1) or smaller (-1) text size.
    void stepTextSize(int direction);
    void resetPreferences();

    double textScale() const; // 1.0 = 100 %
    // How much more room a line of text needs than in the Windows font at 100 %; at least textScale().
    double textWidth() const;
    const ThemeTokens &tokens() const { return m_tokens; }
    const ThemeLook &look() const { return m_shown; } // as it is shown now: in high contrast, a plain one
    // The font of a look, at body size, for text in 100 % size. Loads it if necessary.
    static QFont fontOf(const ThemeLook &look);
    static ThemeTokens tokensOf(const ThemeLook &look, bool dark);
    // Why the look would be hard to read (in English, for its author), or nothing.
    static QString readingProblem(const ThemeLook &look, bool dark);
    enum class ColourRole { Unknown, Solid, Decorative, }; // decorative ones may be see-through
    static ColourRole colourRole(const QString &name);
    static bool isLookFont(const QString &family); // only there because a look brought it
    static QString defaultFontFamily();
    // Windows Settings > Accessibility > Text size, in per cent.
    static int windowsTextSize();
    // Whether a Windows contrast theme is on.
    static bool windowsHighContrast();
    // Windows "Animation effects" off -> animations become instant (no Qt-wide equivalent exists).
    static bool reducedMotion();
    // WCAG 2.2 contrast ratio between two colours (1..21).
    static double contrast(const QColor &a, const QColor &b);

signals:
    void changed();

private:
    Theme() = default;
    void apply();
    void followWindows(); // applies again if a Windows setting changed that Qt does not report
    static ThemeTokens makeTokens(bool dark, const QColor &systemAccent, const ThemeLook &look);
    static ThemeTokens makeHighContrastTokens(bool dark);
    static ThemeTokens makeWindowsContrastTokens();
    static QString styleSheet(const ThemeTokens &t, const ThemeLook &look, double textScale);

    QApplication *m_app = nullptr;
    Qt::ColorScheme m_preference = Qt::ColorScheme::Unknown;
    bool m_highContrast = false;
    QString m_font;
    int m_textSize = 0;
    QList<ThemeLook> m_looks;
    QString m_lookKey; // the saved choice, which may not be installed
    ThemeLook m_look;  // the chosen one
    ThemeLook m_shown; // see look()
    // The Windows settings that the current look was made with.
    int m_windowsTextSize = 100;
    bool m_windowsContrast = false;
    ThemeTokens m_tokens;
};
