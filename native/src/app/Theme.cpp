#include "app/Theme.h"

#include "app/Backdrop.h"
#include "app/Language.h"
#include "app/LookPainter.h"
#include "app/ModernStyle.h"

#include <QApplication>
#include <QFont>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QCryptographicHash>
#include <QSet>
#include <QPalette>
#include <QSettings>
#include <QStyleHints>

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace {

constexpr double kTextContrast = 4.5; // WCAG 2.2 AA, normal text
constexpr double kOutlineContrast = 3.0; // WCAG 2.2 AA, parts of controls
constexpr double kAccentStep = 0.1;   // how much to move the system accent per step when fixing contrast
constexpr int kMaxAccentSteps = 20;
constexpr double kAccentHoverMix = 0.1;
constexpr double kAccentPressedMix = 0.2;
const QString kColorSchemeKey = QStringLiteral("ui/colorScheme");
const QString kHighContrastKey = QStringLiteral("ui/highContrast");
const QString kFontKey = QStringLiteral("ui/font");
const QString kTextSizeKey = QStringLiteral("ui/textSize");
const QString kLookKey = QStringLiteral("ui/look");
constexpr int kWindowsMaxTextSize = 225;
constexpr int kFocusWidthHighContrast = 3;

// Fluent 2 defaults (Windows 11 dark / light).
const QColor kDefaultAccentDark(0x60, 0xCD, 0xFF);
const QColor kDefaultAccentLight(0x00, 0x5F, 0xB8);

QColor mix(const QColor &a, const QColor &b, double t)
{
    return QColor::fromRgbF(static_cast<float>(a.redF() + (b.redF() - a.redF()) * t),
                            static_cast<float>(a.greenF() + (b.greenF() - a.greenF()) * t),
                            static_cast<float>(a.blueF() + (b.blueF() - a.blueF()) * t));
}

double luminance(const QColor &c)
{
    auto channel = [](double v) { return v <= 0.03928 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
    return 0.2126 * channel(c.redF()) + 0.7152 * channel(c.greenF()) + 0.0722 * channel(c.blueF());
}

struct NamedColour { const char *name; QColor ThemeTokens::*colour; };
constexpr NamedColour kColours[] = {
    {"solidBackgroundBase", &ThemeTokens::solidBackgroundBase},
    {"cardBackground", &ThemeTokens::cardBackground},
    {"controlFill", &ThemeTokens::controlFill},
    {"controlFillHover", &ThemeTokens::controlFillHover},
    {"controlFillPressed", &ThemeTokens::controlFillPressed},
    {"controlStroke", &ThemeTokens::controlStroke},
    {"controlEdge", &ThemeTokens::controlEdge},
    {"controlEdgeStrong", &ThemeTokens::controlEdgeStrong},
    {"cardStroke", &ThemeTokens::cardStroke},
    {"dividerStroke", &ThemeTokens::dividerStroke},
    {"textPrimary", &ThemeTokens::textPrimary},
    {"textSecondary", &ThemeTokens::textSecondary},
    {"textDisabled", &ThemeTokens::textDisabled},
    {"accentFill", &ThemeTokens::accentFill},
    {"focusStroke", &ThemeTokens::focusStroke},
    {"successForeground", &ThemeTokens::successForeground},
    {"cautionForeground", &ThemeTokens::cautionForeground},
    {"criticalForeground", &ThemeTokens::criticalForeground},
    {"criticalBackground", &ThemeTokens::criticalBackground},
    {"subtleFillHover", &ThemeTokens::subtleFillHover},
    {"viewportBackground", &ThemeTokens::viewportBackground},
    {"viewportGrid", &ThemeTokens::viewportGrid},
    {"viewportText", &ThemeTokens::viewportText},
    {"boneLeft", &ThemeTokens::boneLeft},
    {"boneRight", &ThemeTokens::boneRight},
    {"boneCentre", &ThemeTokens::boneCentre},
    {"faceDirection", &ThemeTokens::faceDirection},
    // Made from accentFill, not chosen by a look:
    {"accentFillHover", &ThemeTokens::accentFillHover},
    {"accentFillPressed", &ThemeTokens::accentFillPressed},
    {"textOnAccent", &ThemeTokens::textOnAccent},
};
constexpr size_t kMadeColours = 3; // the last ones

QSet<QString> &lookFonts()
{
    static QSet<QString> families;
    return families;
}

// From memory rather than from the file, which could then not be deleted with its extension.
void loadFonts(const ThemeLook &look)
{
    static QSet<QByteArray> loaded;
    for (const QByteArray &file : look.fontFiles) {
        const QByteArray hash = QCryptographicHash::hash(file, QCryptographicHash::Sha256);
        if (loaded.contains(hash))
            continue;
        loaded.insert(hash);
        const QStringList before = QFontDatabase::families();
        const int id = QFontDatabase::addApplicationFontFromData(file);
        for (const QString &family : QFontDatabase::applicationFontFamilies(id)) {
            if (!before.contains(family))
                lookFonts().insert(family);
        }
    }
    if (!look.fontFamily.isEmpty() && !QFontDatabase::hasFamily(look.fontFamily))
        qWarning("The font %s of the theme %s is missing", qPrintable(look.fontFamily), qPrintable(look.key));
}

QColor windowsAccent()
{
    static const QColor accent = QGuiApplication::palette().color(QPalette::Accent); // before ours replaces it
    return accent;
}

#ifdef Q_OS_WIN
QColor systemColour(int index)
{
    const COLORREF c = GetSysColor(index);
    return QColor(GetRValue(c), GetGValue(c), GetBValue(c));
}
#endif

} // namespace

QString Theme::defaultFontFamily()
{
    // System font first (Fluent: Segoe UI Variable on Windows 11, Segoe UI before that).
    const QStringList families = QFontDatabase::families();
    for (const QString &candidate : {QStringLiteral("Segoe UI Variable Text"), QStringLiteral("Segoe UI")}) {
        if (families.contains(candidate))
            return candidate;
    }
    return QFontDatabase::systemFont(QFontDatabase::GeneralFont).family();
}

int Theme::windowsTextSize()
{
    // Qt follows the display scaling, but not this setting.
    const QSettings accessibility(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Accessibility"), QSettings::NativeFormat);
    return std::clamp(accessibility.value(QStringLiteral("TextScaleFactor"), kMinTextSize).toInt(), kMinTextSize, kWindowsMaxTextSize);
}

bool Theme::windowsHighContrast()
{
#ifdef Q_OS_WIN
    HIGHCONTRASTW contrast = {};
    contrast.cbSize = sizeof(contrast);
    if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0))
        return (contrast.dwFlags & HCF_HIGHCONTRASTON) != 0;
#endif
    return false;
}

Theme &Theme::instance()
{
    static Theme theme;
    return theme;
}

double Theme::contrast(const QColor &a, const QColor &b)
{
    const double la = luminance(a);
    const double lb = luminance(b);
    return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
}

bool Theme::reducedMotion()
{
#ifdef Q_OS_WIN
    BOOL animations = TRUE;
    if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animations, 0))
        return animations == FALSE;
#endif
    return false;
}

ThemeTokens Theme::makeTokens(bool dark, const QColor &systemAccent, const ThemeLook &look)
{
    ThemeTokens t;
    t.dark = dark;
    if (dark) {
        t.solidBackgroundBase = QColor(0x20, 0x20, 0x20);
        t.cardBackground = QColor(0x2B, 0x2B, 0x2B);
        t.controlFill = QColor(0x33, 0x33, 0x33);
        t.controlFillHover = QColor(0x3A, 0x3A, 0x3A);
        t.controlFillPressed = QColor(0x2E, 0x2E, 0x2E);
        t.controlStroke = QColor(0x7A, 0x7A, 0x7A);
        t.cardStroke = QColor(0x1C, 0x1C, 0x1C);
        t.dividerStroke = QColor(0x3D, 0x3D, 0x3D);
        t.textPrimary = QColor(0xFF, 0xFF, 0xFF);
        t.textSecondary = QColor(0xC8, 0xC8, 0xC8);
        t.textDisabled = QColor(0x78, 0x78, 0x78);
        t.successForeground = QColor(0x6C, 0xCB, 0x5F);
        t.cautionForeground = QColor(0xFC, 0xE1, 0x00);
        t.criticalForeground = QColor(0xFF, 0x99, 0xA4);
        t.criticalBackground = QColor(0x44, 0x27, 0x26);
        t.subtleFillHover = QColor(0x36, 0x36, 0x36);
        t.focusStroke = QColor(0xFF, 0xFF, 0xFF);
        t.viewportBackground = QColor(0x1B, 0x1D, 0x22);
        t.viewportGrid = QColor(0x3A, 0x3F, 0x49);
        t.viewportText = QColor(0xA9, 0xAF, 0xBA);
        t.boneLeft = QColor(0x6A, 0xA8, 0xFF);
        t.boneRight = QColor(0xFF, 0xAA, 0x5A);
        t.boneCentre = QColor(0xE6, 0xE8, 0xEC);
        t.faceDirection = QColor(0x4F, 0xD1, 0x8B);
    } else {
        t.solidBackgroundBase = QColor(0xF3, 0xF3, 0xF3);
        t.cardBackground = QColor(0xFB, 0xFB, 0xFB);
        t.controlFill = QColor(0xFF, 0xFF, 0xFF);
        t.controlFillHover = QColor(0xF6, 0xF6, 0xF6);
        t.controlFillPressed = QColor(0xEF, 0xEF, 0xEF);
        t.controlStroke = QColor(0x8A, 0x8A, 0x8A);
        t.cardStroke = QColor(0xE5, 0xE5, 0xE5);
        t.dividerStroke = QColor(0xE0, 0xE0, 0xE0);
        t.textPrimary = QColor(0x1B, 0x1B, 0x1B);
        t.textSecondary = QColor(0x5C, 0x5C, 0x5C);
        t.textDisabled = QColor(0xA0, 0xA0, 0xA0);
        t.successForeground = QColor(0x0F, 0x7B, 0x0F);
        t.cautionForeground = QColor(0x9D, 0x5D, 0x00);
        t.criticalForeground = QColor(0xC4, 0x2B, 0x1C);
        t.criticalBackground = QColor(0xFD, 0xE7, 0xE9);
        t.subtleFillHover = QColor(0xEA, 0xEA, 0xEA);
        t.focusStroke = QColor(0x00, 0x00, 0x00);
        t.viewportBackground = QColor(0xEE, 0xF0, 0xF3);
        t.viewportGrid = QColor(0xCC, 0xD1, 0xD9);
        t.viewportText = QColor(0x50, 0x56, 0x61);
        t.boneLeft = QColor(0x1F, 0x63, 0xC6);
        t.boneRight = QColor(0xB8, 0x5A, 0x00);
        t.boneCentre = QColor(0x3A, 0x3F, 0x49);
        t.faceDirection = QColor(0x0B, 0x7A, 0x43);
    }
    const QHash<QString, QColor> &colours = dark ? look.dark : look.light;
    for (const auto &[name, colour] : kColours)
        t.*colour = colours.value(QLatin1String(name), t.*colour);
    if (!t.controlEdge.isValid())
        t.controlEdge = t.controlStroke;
    if (!t.controlEdgeStrong.isValid())
        t.controlEdgeStrong = t.controlEdge;
    // The accent colour of the look or else of the user's Windows, moved toward white (dark theme) or black (light theme) until
    // it reads at 4.5:1 on cards and beside them, so accent text and controls stay legible whatever accent is chosen.
    QColor accent = t.accentFill.isValid() ? t.accentFill : systemAccent.isValid() ? systemAccent : (dark ? kDefaultAccentDark : kDefaultAccentLight);
    const QColor target = dark ? QColor(Qt::white) : QColor(Qt::black);
    for (int i = 0; i < kMaxAccentSteps && std::min(contrast(accent, t.cardBackground), contrast(accent, t.solidBackgroundBase)) < kTextContrast; ++i)
        accent = mix(accent, target, kAccentStep);
    t.accentFill = accent;
    const QColor nearBlack(0x00, 0x00, 0x00);
    const QColor white(0xFF, 0xFF, 0xFF);
    t.textOnAccent = contrast(accent, nearBlack) >= contrast(accent, white) ? nearBlack : white;
    // Hovered and pressed buttons fade toward the card, or away from it where their text would get hard to read.
    auto fade = [&](double amount) {
        const QColor faded = mix(accent, t.cardBackground, amount);
        return contrast(t.textOnAccent, faded) >= kTextContrast ? faded : mix(accent, target, amount);
    };
    t.accentFillHover = fade(kAccentHoverMix);
    t.accentFillPressed = fade(kAccentPressedMix);
    return t;
}

// Every pair at 7:1 or more (WCAG 2.2 AAA), with outlines instead of shades of grey.
ThemeTokens Theme::makeHighContrastTokens(bool dark)
{
    const QColor back = dark ? QColor(Qt::black) : QColor(Qt::white);
    const QColor front = dark ? QColor(Qt::white) : QColor(Qt::black);
    ThemeTokens t;
    t.dark = dark;
    t.highContrast = true;
    t.focusWidth = kFocusWidthHighContrast;
    t.solidBackgroundBase = t.cardBackground = t.controlFill = t.criticalBackground = t.viewportBackground = back;
    t.controlStroke = t.cardStroke = t.dividerStroke = t.textPrimary = t.textSecondary = t.viewportText = t.boneCentre = front;
    t.controlEdge = t.controlEdgeStrong = front;
    t.controlFillHover = t.controlFillPressed = t.subtleFillHover = dark ? QColor(0x2B, 0x2B, 0x2B) : QColor(0xE0, 0xE0, 0xE0);
    t.textDisabled = t.viewportGrid = dark ? QColor(0x9A, 0x9A, 0x9A) : QColor(0x6A, 0x6A, 0x6A);
    t.accentFill = dark ? QColor(0x1A, 0xEB, 0xFF) : QColor(0x00, 0x3A, 0x8C);
    t.accentFillHover = dark ? QColor(0x8C, 0xF5, 0xFF) : QColor(0x00, 0x28, 0x66);
    t.accentFillPressed = dark ? QColor(0xC4, 0xFA, 0xFF) : QColor(0x00, 0x1A, 0x44);
    t.textOnAccent = back;
    t.focusStroke = dark ? QColor(0xFF, 0xFF, 0x00) : QColor(0x96, 0x00, 0x96);
    t.successForeground = t.faceDirection = dark ? QColor(0x3F, 0xF2, 0x3F) : QColor(0x00, 0x5A, 0x00);
    t.cautionForeground = dark ? QColor(0xFF, 0xD8, 0x00) : QColor(0x6A, 0x3C, 0x00);
    t.criticalForeground = dark ? QColor(0xFF, 0xA0, 0xA0) : QColor(0x96, 0x00, 0x00);
    t.boneLeft = dark ? QColor(0x7F, 0xC4, 0xFF) : QColor(0x00, 0x3A, 0x8C);
    t.boneRight = dark ? QColor(0xFF, 0xB4, 0x54) : QColor(0x7A, 0x36, 0x00);
    return t;
}

// The colours of the Windows contrast theme that is on, in the pairs that Windows guarantees to be readable.
ThemeTokens Theme::makeWindowsContrastTokens()
{
    ThemeTokens t = makeHighContrastTokens(true);
#ifdef Q_OS_WIN
    const QColor back = systemColour(COLOR_WINDOW);
    const QColor front = systemColour(COLOR_WINDOWTEXT);
    t.dark = luminance(back) < luminance(front);
    t.solidBackgroundBase = t.cardBackground = t.controlFill = t.controlFillHover = t.controlFillPressed = back;
    t.subtleFillHover = t.criticalBackground = t.viewportBackground = back;
    t.controlStroke = t.cardStroke = t.dividerStroke = t.textPrimary = t.textSecondary = t.focusStroke = front;
    t.controlEdge = t.controlEdgeStrong = front;
    t.successForeground = t.cautionForeground = t.criticalForeground = front;
    t.viewportText = t.boneCentre = t.boneRight = t.faceDirection = front;
    t.textDisabled = t.viewportGrid = systemColour(COLOR_GRAYTEXT);
    t.accentFill = t.accentFillHover = t.accentFillPressed = systemColour(COLOR_HIGHLIGHT);
    t.textOnAccent = systemColour(COLOR_HIGHLIGHTTEXT);
    t.boneLeft = systemColour(COLOR_HOTLIGHT);
#endif
    return t;
}

Theme::ColourRole Theme::colourRole(const QString &name)
{
    if (name == QLatin1String("controlEdge") || name == QLatin1String("controlEdgeStrong") || name == QLatin1String("cardStroke"))
        return ColourRole::Decorative;
    const auto end = std::end(kColours) - kMadeColours;
    return std::any_of(std::begin(kColours), end, [&name](const NamedColour &c) { return name == QLatin1String(c.name); })
               ? ColourRole::Solid
               : ColourRole::Unknown;
}

ThemeTokens Theme::tokensOf(const ThemeLook &look, bool dark)
{
    return makeTokens(dark, windowsAccent(), look);
}

QString Theme::readingProblem(const ThemeLook &look, bool dark)
{
    const ThemeTokens t = tokensOf(look, dark);
    struct Pair { const char *front; const char *back; double needed; };
    static constexpr Pair pairs[] = {
        {"textPrimary", "cardBackground", kTextContrast}, {"textPrimary", "solidBackgroundBase", kTextContrast},
        {"textPrimary", "controlFill", kTextContrast}, {"textPrimary", "controlFillHover", kTextContrast},
        {"textPrimary", "controlFillPressed", kTextContrast}, {"textPrimary", "subtleFillHover", kTextContrast},
        {"textPrimary", "criticalBackground", kTextContrast},
        {"textSecondary", "cardBackground", kTextContrast}, {"textSecondary", "solidBackgroundBase", kTextContrast},
        {"textSecondary", "controlFill", kTextContrast},
        {"accentFill", "cardBackground", kTextContrast}, {"accentFill", "solidBackgroundBase", kTextContrast},
        {"textOnAccent", "accentFill", kTextContrast}, {"textOnAccent", "accentFillHover", kTextContrast},
        {"textOnAccent", "accentFillPressed", kTextContrast},
        {"successForeground", "cardBackground", kTextContrast}, {"cautionForeground", "cardBackground", kTextContrast},
        {"criticalForeground", "cardBackground", kTextContrast}, {"criticalForeground", "criticalBackground", kTextContrast},
        {"controlStroke", "cardBackground", kOutlineContrast}, {"focusStroke", "cardBackground", kOutlineContrast},
        {"focusStroke", "solidBackgroundBase", kOutlineContrast},
        {"viewportText", "viewportBackground", kTextContrast}, {"boneLeft", "viewportBackground", kOutlineContrast},
        {"boneRight", "viewportBackground", kOutlineContrast}, {"boneCentre", "viewportBackground", kOutlineContrast},
        {"faceDirection", "viewportBackground", kOutlineContrast},
    };
    const auto colour = [&t](const char *name) {
        const auto *found = std::ranges::find_if(kColours, [name](const NamedColour &c) { return QLatin1String(c.name) == QLatin1String(name); });
        return t.*(found->colour);
    };
    for (const Pair &pair : pairs) {
        const double ratio = contrast(colour(pair.front), colour(pair.back));
        if (ratio < pair.needed)
            return QStringLiteral("%1 on %2 is hard to see: its contrast is %3, but it needs %4")
                .arg(QLatin1String(pair.front), QLatin1String(pair.back), QString::number(ratio, 'f', 2), QString::number(pair.needed));
    }
    const auto seen = [&](const char *name, const QColor &glass) { return Backdrop::lowestContrast(look, t, colour(name), glass); };
    if (look.style == LookStyle::Gloss) { // its cards let the backdrop through
        QColor glass = t.cardBackground;
        glass.setAlphaF(static_cast<float>(LookPainter::kGlass));
        for (const Pair &pair : pairs) {
            if (QLatin1String(pair.back) != QLatin1String("cardBackground"))
                continue;
            if (const double ratio = seen(pair.front, glass); ratio < pair.needed)
                return QStringLiteral("%1 on a glass card is hard to see: its contrast is %2, but it needs %3")
                    .arg(QLatin1String(pair.front), QString::number(ratio, 'f', 2), QString::number(pair.needed));
        }
    }
    for (const char *name : {"textPrimary", "textSecondary"}) {
        const double ratio = seen(name, QColor());
        if (ratio < kTextContrast)
            return QStringLiteral("%1 on the backdrop is hard to see: its contrast is %2, but it needs %3")
                .arg(QLatin1String(name), QString::number(ratio, 'f', 2), QString::number(kTextContrast));
    }
    return {};
}

QFont Theme::fontOf(const ThemeLook &look)
{
    loadFonts(look);
    // The Windows font stays as the fallback for letters that the chosen one does not have.
    QStringList families = {defaultFontFamily()};
    const bool own = !look.fontFamily.isEmpty() && QFontDatabase::hasFamily(look.fontFamily);
    if (own)
        families.prepend(look.fontFamily);
    // Chinese and Japanese write some shared characters differently, so the interface language picks the font.
    if (currentUiLanguage() == QLatin1String("zh_CN"))
        families << QStringLiteral("Microsoft YaHei UI");
    else if (currentUiLanguage() == QLatin1String("ja"))
        families << QStringLiteral("Yu Gothic UI");
    families.removeDuplicates();
    QFont font(families);
    font.setPointSizeF(TypeScale::body * (own ? look.fontSize : 1.0));
    return font;
}

bool Theme::isLookFont(const QString &family)
{
    return lookFonts().contains(family);
}

void Theme::setLooks(const QList<ThemeLook> &looks)
{
    m_looks = looks;
    const auto found = std::ranges::find(m_looks, m_lookKey, &ThemeLook::key);
    const ThemeLook next = found != m_looks.end() ? *found : ThemeLook();
    if (next == m_look) {
        emit changed(); // the list did
        return;
    }
    if (next.key.isEmpty()) { // it was removed: it does not come back by itself when it is installed again
        m_lookKey.clear();
        QSettings().remove(kLookKey);
    }
    m_look = next;
    apply();
}

void Theme::setLookPreference(const QString &key)
{
    const auto found = std::ranges::find(m_looks, key, &ThemeLook::key);
    m_look = found != m_looks.end() ? *found : ThemeLook();
    m_lookKey = m_look.key;
    if (m_lookKey.isEmpty())
        QSettings().remove(kLookKey);
    else
        QSettings().setValue(kLookKey, m_lookKey);
    apply();
}

void Theme::install(QApplication &app)
{
    windowsAccent();
    m_app = &app;
    QApplication::setStyle(new ModernStyle); // the application takes ownership
    // Follow the Windows light/dark setting live, unless the user picked one for the app.
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, &Theme::apply, Qt::UniqueConnection);
    // Someone who changes the text size or contrast theme in Windows comes back to the app afterwards.
    connect(&app, &QGuiApplication::applicationStateChanged, this, &Theme::followWindows, Qt::UniqueConnection);
    const QSettings settings;
    m_preference = static_cast<Qt::ColorScheme>(settings.value(kColorSchemeKey, static_cast<int>(Qt::ColorScheme::Unknown)).toInt());
    m_highContrast = settings.value(kHighContrastKey, false).toBool();
    m_font = settings.value(kFontKey).toString();
    m_lookKey = settings.value(kLookKey).toString();
    const int textSize = settings.value(kTextSizeKey, 0).toInt();
    m_textSize = textSize <= 0 ? 0 : std::clamp(textSize, kMinTextSize, kMaxTextSize);
    if (m_preference != Qt::ColorScheme::Unknown)
        QGuiApplication::styleHints()->setColorScheme(m_preference); // also themes the window title bar
    apply();
}

void Theme::setColorSchemePreference(Qt::ColorScheme scheme)
{
    m_preference = scheme;
    QSettings().setValue(kColorSchemeKey, static_cast<int>(scheme));
    QGuiApplication::styleHints()->setColorScheme(scheme); // Unknown = back to the Windows setting
    apply(); // in case the effective scheme did not change (no colorSchemeChanged signal)
}

void Theme::setHighContrastPreference(bool on)
{
    m_highContrast = on;
    QSettings().setValue(kHighContrastKey, on);
    apply();
}

void Theme::setFontPreference(const QString &family)
{
    m_font = family;
    if (family.isEmpty())
        QSettings().remove(kFontKey);
    else
        QSettings().setValue(kFontKey, family);
    apply();
}

void Theme::setTextSizePreference(int percent)
{
    m_textSize = percent <= 0 ? 0 : std::clamp(percent, kMinTextSize, kMaxTextSize);
    QSettings().setValue(kTextSizeKey, m_textSize);
    apply();
}

void Theme::stepTextSize(int direction)
{
    const int now = static_cast<int>(std::lround(textScale() * 100.0));
    int next = now;
    if (direction > 0) {
        const auto *larger = std::ranges::upper_bound(kTextSizes, now);
        next = larger != std::end(kTextSizes) ? *larger : now;
    } else if (direction < 0) {
        const auto *smaller = std::ranges::lower_bound(kTextSizes, now);
        next = smaller != std::begin(kTextSizes) ? *std::prev(smaller) : now;
    }
    if (next != now)
        setTextSizePreference(next);
}

void Theme::resetPreferences()
{
    m_preference = Qt::ColorScheme::Unknown;
    m_highContrast = false;
    m_font.clear();
    m_textSize = 0;
    m_look = ThemeLook();
    m_lookKey.clear();
    QSettings settings;
    for (const QString &key : {kColorSchemeKey, kHighContrastKey, kFontKey, kTextSizeKey, kLookKey})
        settings.remove(key);
    QGuiApplication::styleHints()->unsetColorScheme();
    apply();
}

double Theme::textScale() const
{
    return (m_textSize > 0 ? m_textSize : m_windowsTextSize) / 100.0;
}

double Theme::textWidth() const
{
    const QString sample = QStringLiteral("the quick brown fox jumps over the lazy dog");
    QFont windows(defaultFontFamily());
    windows.setPointSizeF(TypeScale::body);
    const double usual = QFontMetricsF(windows).horizontalAdvance(sample);
    return std::max(textScale(), QFontMetricsF(QApplication::font()).horizontalAdvance(sample) / usual);
}

void Theme::followWindows()
{
    // Colours can change from one contrast theme to another, so apply again whenever one is on.
    if (windowsTextSize() != m_windowsTextSize || windowsHighContrast() != m_windowsContrast
        || (m_windowsContrast && makeWindowsContrastTokens().solidBackgroundBase != m_tokens.solidBackgroundBase))
        apply();
}

void Theme::apply()
{
    if (!m_app)
        return;
    m_windowsTextSize = windowsTextSize();
    m_windowsContrast = windowsHighContrast();
    const bool dark = QGuiApplication::styleHints()->colorScheme() != Qt::ColorScheme::Light;
    m_shown = m_look;
    if (m_windowsContrast || m_highContrast) {
        m_shown = ThemeLook();
        m_shown.fontFamily = m_look.fontFamily;
        m_shown.fontSize = m_look.fontSize;
        m_shown.fontFiles = m_look.fontFiles;
    }
    m_tokens = m_windowsContrast ? makeWindowsContrastTokens() : m_highContrast ? makeHighContrastTokens(dark) : tokensOf(m_shown, dark);
    const ThemeTokens &t = m_tokens;

    QPalette p;
    auto both = [&p](QPalette::ColorRole role, const QColor &c) {
        p.setColor(QPalette::Active, role, c);
        p.setColor(QPalette::Inactive, role, c);
    };
    both(QPalette::Window, t.solidBackgroundBase);
    both(QPalette::WindowText, t.textPrimary);
    both(QPalette::Base, t.controlFill);
    both(QPalette::AlternateBase, t.cardBackground);
    both(QPalette::Text, t.textPrimary);
    both(QPalette::Button, t.controlFill);
    both(QPalette::ButtonText, t.textPrimary);
    both(QPalette::Highlight, t.accentFill);
    both(QPalette::HighlightedText, t.textOnAccent);
    both(QPalette::Accent, t.accentFill);
    both(QPalette::Link, t.accentFill);
    both(QPalette::ToolTipBase, t.cardBackground);
    both(QPalette::ToolTipText, t.textPrimary);
    both(QPalette::PlaceholderText, t.textSecondary);
    both(QPalette::Mid, t.controlStroke);
    both(QPalette::Dark, t.dividerStroke);
    for (QPalette::ColorRole role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
        p.setColor(QPalette::Disabled, role, t.textDisabled);
    p.setColor(QPalette::Disabled, QPalette::Window, t.solidBackgroundBase);
    p.setColor(QPalette::Disabled, QPalette::Base, t.controlFill);
    p.setColor(QPalette::Disabled, QPalette::Button, t.controlFill);
    QApplication::setPalette(p);

    // A font that the user chose comes before the one of the look.
    ThemeLook own;
    own.fontFamily = m_font;
    QFont font = fontOf(!m_font.isEmpty() && QFontDatabase::hasFamily(m_font) ? own : m_shown);
    const double scale = font.pointSizeF() / TypeScale::body * textScale();
    font.setPointSizeF(TypeScale::body * scale);
    QApplication::setFont(font);
    m_app->setStyleSheet(styleSheet(t, m_shown, scale));
    emit changed();
}

QString Theme::styleSheet(const ThemeTokens &t, const ThemeLook &look, double textScale)
{
    // {{token}} placeholders are filled from the colour roles and the type scale below.
    QString qss = QStringLiteral(R"(
QMainWindow, QDialog { background: {{solidBackgroundBase}}; }
QWidget#appRoot { background: transparent; }
QWidget[role="page"], QScrollArea[role="page"], QScrollArea[role="page"] > QWidget > QWidget { background: transparent; border: none; }
QScrollArea[role="settingsPage"] { background: transparent; border: {{focusWidth}}px solid transparent; }
QScrollArea[role="settingsPage"]:focus { border-color: {{focusStroke}}; }
QScrollArea[role="settingsPage"] > QWidget > QWidget { background: transparent; }
QLabel { color: {{textPrimary}}; background: transparent; }
QLabel:disabled { color: {{textDisabled}}; }
QLabel[role="title"] { font-size: {{title}}pt; font-weight: 600; }
QLabel[role="subtitle"] { font-size: {{subtitle}}pt; font-weight: 600; }
QLabel[role="caption"] { font-size: {{caption}}pt; color: {{textSecondary}}; }
QLabel[role="secondary"] { color: {{textSecondary}}; }

QPushButton, QTabBar::tab { outline: none; }
QComboBox QAbstractItemView {
    background: {{cardBackground}}; color: {{textPrimary}}; border: 1px solid {{controlStroke}};
    selection-background-color: {{accentFill}}; selection-color: {{textOnAccent}}; outline: 0; padding: 4px;
}

QLineEdit, QSpinBox, QDoubleSpinBox {
    background: {{controlFill}}; color: {{textPrimary}}; border: 1px solid {{controlStroke}};
    border-radius: 4px; padding: 4px 8px; min-height: 24px;
    selection-background-color: {{accentFill}}; selection-color: {{textOnAccent}};
}
QLineEdit:hover, QSpinBox:hover, QDoubleSpinBox:hover { background: {{controlFillHover}}; }
QLineEdit:focus, QSpinBox:focus, QDoubleSpinBox:focus { border: 1px solid {{accentFill}}; border-bottom: 2px solid {{accentFill}}; }
QLineEdit:disabled, QSpinBox:disabled, QDoubleSpinBox:disabled { color: {{textDisabled}}; border-color: {{dividerStroke}}; }
QLineEdit[invalid="true"] { border: 2px solid {{criticalForeground}}; }
QPlainTextEdit {
    background: {{controlFill}}; color: {{textPrimary}}; border: 1px solid {{controlStroke}}; border-radius: 4px; padding: 4px;
    selection-background-color: {{accentFill}}; selection-color: {{textOnAccent}};
}
QPlainTextEdit:focus { border: 1px solid {{accentFill}}; border-bottom: 2px solid {{accentFill}}; }

QSlider { min-height: 28px; }
QProgressBar { background: {{controlFill}}; border: 1px solid {{controlStroke}}; border-radius: 4px; min-height: 8px; max-height: 8px; }
QProgressBar::chunk { background: {{textSecondary}}; border-radius: 3px; }
QProgressBar[active="true"]::chunk { background: {{successForeground}}; }

QTabBar { qproperty-drawBase: 0; }
QTabBar::tab {
    background: transparent; color: {{textSecondary}}; border: none; border-bottom: 3px solid transparent;
    padding: 8px 10px 6px 10px; margin-right: 2px;
}
QTabBar::tab:hover { color: {{textPrimary}}; background: {{subtleFillHover}}; border-top-left-radius: 4px; border-top-right-radius: 4px; }
QTabBar::tab:selected { color: {{textPrimary}}; border-bottom: 3px solid {{accentFill}}; font-weight: 600; }
QTabBar::tab:selected:focus { border: {{focusWidth}}px solid {{focusStroke}}; border-radius: 4px; padding: {{tabFocusPadding}}; }
QTabBar QToolButton { background: {{controlFill}}; border: 1px solid {{controlStroke}}; border-radius: 4px; }

QScrollBar:vertical { background: transparent; width: 10px; margin: 2px; }
QScrollBar:horizontal { background: transparent; height: 10px; margin: 2px; }
QScrollBar::handle:vertical { background: {{controlStroke}}; border-radius: 3px; min-height: 32px; }
QScrollBar::handle:horizontal { background: {{controlStroke}}; border-radius: 3px; min-width: 32px; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0px; height: 0px; }
QScrollBar::add-page, QScrollBar::sub-page { background: none; }

QSplitter::handle { background: transparent; }

QMenu { background: {{cardBackground}}; color: {{textPrimary}}; border: 1px solid {{controlStroke}}; border-radius: 8px; padding: 4px; }
QMenu::item { padding: 6px 28px 6px 28px; border-radius: 4px; }
QMenu::item:selected { background: {{accentFill}}; color: {{textOnAccent}}; }
QMenu::item:disabled { color: {{textDisabled}}; background: transparent; }
QMenu::separator { height: 1px; background: {{dividerStroke}}; margin: 4px 8px; }

QToolTip { background: {{cardBackground}}; color: {{textPrimary}}; border: 1px solid {{controlStroke}}; padding: 6px; }
QStatusBar { background: transparent; color: {{textSecondary}}; font-size: {{caption}}pt; }
QStatusBar::item { border: none; }

QLabel[chip="on"], QLabel[chip="off"] { font-size: {{caption}}pt; border-radius: 11px; padding: 2px 10px; }
QLabel[chip="on"] { color: {{textPrimary}}; border: 1px solid {{successForeground}}; }
QLabel[chip="off"] { color: {{textSecondary}}; border: 1px solid {{dividerStroke}}; }
QFrame[role="infoCritical"] { background: {{criticalBackground}}; border: 1px solid {{criticalForeground}}; border-radius: 6px; }
QLabel[role="criticalIcon"] { color: {{criticalForeground}}; font-size: {{subtitle}}pt; font-weight: 600; }
)");
    // What a style sheet cannot draw is left to LookPainter: these rules have neither a background nor a border.
    qss += look.style == LookStyle::Flat ? QStringLiteral(R"(
QFrame[role="card"], QFrame[role="viewport"] {
    background: {{cardBackground}}; border: 1px solid {{cardStroke}}; border-radius: 8px;
}
QFrame[role="viewport"][keyboardFocus="true"] { border: {{focusWidth}}px solid {{focusStroke}}; }
QPushButton {
    background: {{controlFill}}; color: {{textPrimary}}; border: 1px solid {{controlStroke}};
    border-radius: 4px; padding: 5px 14px; min-height: 24px;
}
QPushButton:hover { background: {{controlFillHover}}; }
QPushButton:pressed { background: {{controlFillPressed}}; }
QPushButton:disabled { color: {{textDisabled}}; border-color: {{dividerStroke}}; }
QPushButton:focus { border: {{focusWidth}}px solid {{focusStroke}}; padding: {{buttonFocusPadding}}; }
QPushButton[accent="true"] { background: {{accentFill}}; color: {{textOnAccent}}; border: 1px solid {{accentFill}}; font-weight: 600; }
QPushButton[accent="true"]:hover { background: {{accentFillHover}}; border-color: {{accentFillHover}}; }
QPushButton[accent="true"]:pressed { background: {{accentFillPressed}}; border-color: {{accentFillPressed}}; }
QPushButton[accent="true"]:disabled { background: {{controlFill}}; color: {{textDisabled}}; border-color: {{dividerStroke}}; }
QPushButton[accent="true"]:focus { border: {{focusWidth}}px solid {{focusStroke}}; }
QPushButton[segment="first"] { border-top-right-radius: 0px; border-bottom-right-radius: 0px; }
QPushButton[segment="last"] { border-top-left-radius: 0px; border-bottom-left-radius: 0px; border-left-width: 0px; }
QPushButton[segment]:checked { background: {{accentFill}}; color: {{textOnAccent}}; border-color: {{accentFill}}; font-weight: 600; }
QPushButton[segment]:checked:hover { background: {{accentFillHover}}; }
QPushButton[segment]:focus, QPushButton[segment]:checked:focus { border: {{focusWidth}}px solid {{focusStroke}}; }

QComboBox {
    background: {{controlFill}}; color: {{textPrimary}}; border: 1px solid {{controlStroke}};
    border-radius: 4px; padding: 4px 10px; min-height: 24px;
}
QComboBox:hover { background: {{controlFillHover}}; }
QComboBox:focus { border: {{focusWidth}}px solid {{focusStroke}}; padding: {{comboFocusPadding}}; }
QComboBox:disabled { color: {{textDisabled}}; border-color: {{dividerStroke}}; }
QComboBox::drop-down { border: none; width: 28px; }
QSlider::groove:horizontal { height: 4px; background: {{controlStroke}}; border-radius: 2px; }
QSlider::sub-page:horizontal { background: {{accentFill}}; border-radius: 2px; }
QSlider::handle:horizontal {
    background: {{accentFill}}; border: 4px solid {{cardBackground}}; width: 12px; height: 12px;
    margin: -8px 0; border-radius: 10px;
}
QSlider::handle:horizontal:hover { border-width: 3px; }
QSlider::handle:horizontal:focus { border: 3px solid {{focusStroke}}; }
QSlider::handle:horizontal:disabled { background: {{textDisabled}}; }
QSlider::sub-page:horizontal:disabled { background: {{textDisabled}}; }

)") : QStringLiteral(R"(
QPushButton { color: {{textPrimary}}; padding: 6px 15px; min-height: 24px; }
QPushButton:disabled { color: {{textDisabled}}; }
QPushButton[accent="true"] { color: {{textOnAccent}}; font-weight: 600; }
QPushButton[accent="true"]:disabled { color: {{textDisabled}}; }
QPushButton[segment]:checked { color: {{textOnAccent}}; font-weight: 600; }
QComboBox { color: {{textPrimary}}; padding: 5px 11px; min-height: 24px; }
QComboBox:disabled { color: {{textDisabled}}; }
QComboBox::drop-down { border: none; width: 28px; }
)");
    if (look.style == LookStyle::Sketch) { // uneven corners make straight lines look drawn
        qss += QStringLiteral(R"(
QLineEdit, QSpinBox, QDoubleSpinBox, QMenu, QToolTip, QTabBar QToolButton, QFrame[role="infoCritical"] {
    border-top-left-radius: 60px 6px; border-top-right-radius: 6px 60px;
    border-bottom-right-radius: 60px 6px; border-bottom-left-radius: 6px 60px;
}
QTabBar::tab { padding-bottom: 5px; border-bottom-width: 4px; }
QTabBar::tab:selected { border-bottom: 4px double {{accentFill}}; } /* underlined twice */
)");
    } else if (look.style == LookStyle::Fluent) { // as in Windows 11, only the lower edge of a field stands out
        qss += QStringLiteral(R"(
QLineEdit, QSpinBox, QDoubleSpinBox { border: 1px solid {{dividerStroke}}; border-bottom: 1px solid {{controlStroke}}; }
QLineEdit:focus, QSpinBox:focus, QDoubleSpinBox:focus { border: 1px solid {{dividerStroke}}; border-bottom: 2px solid {{accentFill}}; }
QLineEdit[invalid="true"] { border: 2px solid {{criticalForeground}}; }
QTabBar::tab:selected { border-bottom: 3px solid qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 transparent, stop:0.32 transparent,
    stop:0.33 {{accentFill}}, stop:0.67 {{accentFill}}, stop:0.68 transparent, stop:1 transparent); }
)");
    } else if (look.style == LookStyle::Gloss) {
        qss += QStringLiteral(R"(
QTabBar::tab:selected { border-top-left-radius: 4px; border-top-right-radius: 4px;
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 {{controlFillHover}}, stop:0.5 {{controlFill}}, stop:1 {{cardBackground}}); }
QTabBar::tab:selected:focus { border-radius: 4px; }
)");
    }
    for (const auto &[name, colour] : kColours)
        qss.replace(QStringLiteral("{{%1}}").arg(QLatin1String(name)), (t.*colour).name(QColor::HexArgb));
    qss.replace(QStringLiteral("border-radius: 4px"), QStringLiteral("border-radius: %1px").arg(look.controlRadius));
    qss.replace(QStringLiteral("border-radius: 8px"), QStringLiteral("border-radius: %1px").arg(look.cardRadius));
    const std::vector<std::pair<const char *, double>> sizes = {
        {"title", TypeScale::title}, {"subtitle", TypeScale::subtitle}, {"caption", TypeScale::caption}};
    for (const auto &[name, size] : sizes)
        qss.replace(QStringLiteral("{{%1}}").arg(QLatin1String(name)), QString::number(size * textScale, 'f', 1));
    qss.replace(QStringLiteral("{{tabFocusPadding}}"),
                QStringLiteral("%1px %2px %3px %2px").arg(8 - t.focusWidth).arg(10 - t.focusWidth).arg(6 + 3 - t.focusWidth));
    // A wider border takes its room from the padding, so that nothing moves when a control gets the focus.
    auto padding = [&t](int vertical, int horizontal) {
        const int extra = t.focusWidth - 1;
        return QStringLiteral("%1px %2px").arg(vertical - extra).arg(horizontal - extra);
    };
    qss.replace(QStringLiteral("{{focusWidth}}"), QString::number(t.focusWidth));
    qss.replace(QStringLiteral("{{buttonFocusPadding}}"), padding(5, 14));
    qss.replace(QStringLiteral("{{comboFocusPadding}}"), padding(4, 10));
    return qss;
}
