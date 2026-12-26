#include "app/Theme.h"

#include "app/ModernStyle.h"

#include <QApplication>
#include <QFont>
#include <QFontDatabase>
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
constexpr double kAccentStep = 0.1;   // how much to move the system accent per step when fixing contrast
constexpr int kMaxAccentSteps = 20;
constexpr double kAccentHoverMix = 0.1;
constexpr double kAccentPressedMix = 0.2;
const QString kColorSchemeKey = QStringLiteral("ui/colorScheme");
const QString kHighContrastKey = QStringLiteral("ui/highContrast");
const QString kFontKey = QStringLiteral("ui/font");
const QString kTextSizeKey = QStringLiteral("ui/textSize");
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

ThemeTokens Theme::makeTokens(bool dark, const QColor &systemAccent)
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
    // The user's Windows accent colour, moved toward white (dark theme) or black (light theme) until
    // it reads at 4.5:1 on cards, so accent text and controls stay legible whatever accent is chosen.
    QColor accent = systemAccent.isValid() ? systemAccent : (dark ? kDefaultAccentDark : kDefaultAccentLight);
    const QColor target = dark ? QColor(Qt::white) : QColor(Qt::black);
    for (int i = 0; i < kMaxAccentSteps && contrast(accent, t.cardBackground) < kTextContrast; ++i)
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
    t.successForeground = t.cautionForeground = t.criticalForeground = front;
    t.viewportText = t.boneCentre = t.boneRight = t.faceDirection = front;
    t.textDisabled = t.viewportGrid = systemColour(COLOR_GRAYTEXT);
    t.accentFill = t.accentFillHover = t.accentFillPressed = systemColour(COLOR_HIGHLIGHT);
    t.textOnAccent = systemColour(COLOR_HIGHLIGHTTEXT);
    t.boneLeft = systemColour(COLOR_HOTLIGHT);
#endif
    return t;
}

void Theme::install(QApplication &app)
{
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
    QSettings settings;
    for (const QString &key : {kColorSchemeKey, kHighContrastKey, kFontKey, kTextSizeKey})
        settings.remove(key);
    QGuiApplication::styleHints()->unsetColorScheme();
    apply();
}

double Theme::textScale() const
{
    return (m_textSize > 0 ? m_textSize : m_windowsTextSize) / 100.0;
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
    static const QColor systemAccent = QGuiApplication::palette().color(QPalette::Accent); // before ours replaces it
    const bool dark = QGuiApplication::styleHints()->colorScheme() != Qt::ColorScheme::Light;
    m_tokens = m_windowsContrast ? makeWindowsContrastTokens() : m_highContrast ? makeHighContrastTokens(dark) : makeTokens(dark, systemAccent);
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

    // The Windows font stays as the fallback for letters that the chosen one does not have.
    QStringList families = {defaultFontFamily()};
    if (!m_font.isEmpty() && QFontDatabase::hasFamily(m_font))
        families.prepend(m_font);
    QFont font(families);
    font.setPointSizeF(TypeScale::body * textScale());
    QApplication::setFont(font);
    m_app->setStyleSheet(styleSheet(t, textScale()));
    emit changed();
}

QString Theme::styleSheet(const ThemeTokens &t, double textScale)
{
    // {{token}} placeholders are filled from the colour roles and the type scale below.
    QString qss = QStringLiteral(R"(
QMainWindow, QDialog, QWidget#appRoot { background: {{solidBackgroundBase}}; }
QWidget[role="page"], QScrollArea[role="page"], QScrollArea[role="page"] > QWidget > QWidget { background: transparent; border: none; }
QScrollArea[role="settingsPage"] { background: transparent; border: {{focusWidth}}px solid transparent; }
QScrollArea[role="settingsPage"]:focus { border-color: {{focusStroke}}; }
QScrollArea[role="settingsPage"] > QWidget > QWidget { background: transparent; }
QFrame[role="card"], QFrame[role="viewport"] {
    background: {{cardBackground}}; border: 1px solid {{cardStroke}}; border-radius: 8px;
}
QFrame[role="viewport"][keyboardFocus="true"] { border: {{focusWidth}}px solid {{focusStroke}}; }
QLabel { color: {{textPrimary}}; background: transparent; }
QLabel:disabled { color: {{textDisabled}}; }
QLabel[role="title"] { font-size: {{title}}pt; font-weight: 600; }
QLabel[role="subtitle"] { font-size: {{subtitle}}pt; font-weight: 600; }
QLabel[role="caption"] { font-size: {{caption}}pt; color: {{textSecondary}}; }
QLabel[role="secondary"] { color: {{textSecondary}}; }

QPushButton, QTabBar::tab { outline: none; }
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
QPushButton[segment="first"] { border-top-right-radius: 0px; border-bottom-right-radius: 0px; min-width: 88px; }
QPushButton[segment="last"] { border-top-left-radius: 0px; border-bottom-left-radius: 0px; border-left-width: 0px; min-width: 88px; }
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
QLineEdit[invalid="true"] { border: 2px solid {{criticalForeground}}; }

QSlider { min-height: 28px; }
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
QStatusBar { background: {{solidBackgroundBase}}; color: {{textSecondary}}; font-size: {{caption}}pt; }
QStatusBar::item { border: none; }

QLabel[chip="on"], QLabel[chip="off"] { font-size: {{caption}}pt; border-radius: 11px; padding: 2px 10px; }
QLabel[chip="on"] { color: {{textPrimary}}; border: 1px solid {{successForeground}}; }
QLabel[chip="off"] { color: {{textSecondary}}; border: 1px solid {{dividerStroke}}; }
QFrame[role="infoCritical"] { background: {{criticalBackground}}; border: 1px solid {{criticalForeground}}; border-radius: 6px; }
QLabel[role="criticalIcon"] { color: {{criticalForeground}}; font-size: {{subtitle}}pt; font-weight: 600; }
)");
    const std::vector<std::pair<const char *, QColor>> colours = {
        {"solidBackgroundBase", t.solidBackgroundBase}, {"cardBackground", t.cardBackground},
        {"controlFill", t.controlFill}, {"controlFillHover", t.controlFillHover},
        {"controlFillPressed", t.controlFillPressed}, {"controlStroke", t.controlStroke},
        {"cardStroke", t.cardStroke}, {"dividerStroke", t.dividerStroke},
        {"textPrimary", t.textPrimary}, {"textSecondary", t.textSecondary}, {"textDisabled", t.textDisabled},
        {"accentFill", t.accentFill}, {"accentFillHover", t.accentFillHover}, {"accentFillPressed", t.accentFillPressed},
        {"textOnAccent", t.textOnAccent}, {"focusStroke", t.focusStroke}, {"successForeground", t.successForeground},
        {"criticalForeground", t.criticalForeground}, {"criticalBackground", t.criticalBackground},
        {"subtleFillHover", t.subtleFillHover},
    };
    for (const auto &[name, colour] : colours)
        qss.replace(QStringLiteral("{{%1}}").arg(QLatin1String(name)), colour.name(QColor::HexRgb));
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
