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

QString uiFontFamily()
{
    // System font first (Fluent: Segoe UI Variable on Windows 11, Segoe UI before that).
    const QStringList families = QFontDatabase::families();
    for (const QString &candidate : {QStringLiteral("Segoe UI Variable Text"), QStringLiteral("Segoe UI")}) {
        if (families.contains(candidate))
            return candidate;
    }
    return QApplication::font().family();
}

} // namespace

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
    }
    // The user's Windows accent colour, moved toward white (dark theme) or black (light theme) until
    // it reads at 4.5:1 on cards, so accent text and controls stay legible whatever accent is chosen.
    QColor accent = systemAccent.isValid() ? systemAccent : (dark ? kDefaultAccentDark : kDefaultAccentLight);
    const QColor target = dark ? QColor(Qt::white) : QColor(Qt::black);
    for (int i = 0; i < kMaxAccentSteps && contrast(accent, t.cardBackground) < kTextContrast; ++i)
        accent = mix(accent, target, kAccentStep);
    t.accentFill = accent;
    t.accentFillHover = mix(accent, t.cardBackground, kAccentHoverMix);
    t.accentFillPressed = mix(accent, t.cardBackground, kAccentPressedMix);
    const QColor nearBlack(0x00, 0x00, 0x00);
    const QColor white(0xFF, 0xFF, 0xFF);
    t.textOnAccent = contrast(accent, nearBlack) >= contrast(accent, white) ? nearBlack : white;
    return t;
}

void Theme::install(QApplication &app)
{
    m_app = &app;
    QApplication::setStyle(new ModernStyle); // the application takes ownership
    // Follow the Windows light/dark setting live, unless the user picked one for the app.
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, &Theme::apply);
    m_preference = static_cast<Qt::ColorScheme>(
        QSettings().value(kColorSchemeKey, static_cast<int>(Qt::ColorScheme::Unknown)).toInt());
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

void Theme::apply()
{
    if (!m_app)
        return;
    static const QColor systemAccent = QGuiApplication::palette().color(QPalette::Accent); // before ours replaces it
    const bool dark = QGuiApplication::styleHints()->colorScheme() != Qt::ColorScheme::Light;
    m_tokens = makeTokens(dark, systemAccent);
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

    QFont font(uiFontFamily());
    font.setPointSizeF(TypeScale::body);
    QApplication::setFont(font);
    m_app->setStyleSheet(styleSheet(t));
    emit changed();
}

QString Theme::styleSheet(const ThemeTokens &t)
{
    // {{token}} placeholders are filled from the colour roles and the type scale below.
    QString qss = QStringLiteral(R"(
QMainWindow, QDialog, QWidget#appRoot { background: {{solidBackgroundBase}}; }
QWidget[role="page"], QScrollArea[role="page"], QScrollArea[role="page"] > QWidget > QWidget { background: transparent; border: none; }
QFrame[role="card"], QFrame[role="viewport"] {
    background: {{cardBackground}}; border: 1px solid {{cardStroke}}; border-radius: 8px;
}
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
QPushButton:focus { border: 2px solid {{focusStroke}}; padding: 4px 13px; }
QPushButton[accent="true"] { background: {{accentFill}}; color: {{textOnAccent}}; border: 1px solid {{accentFill}}; font-weight: 600; }
QPushButton[accent="true"]:hover { background: {{accentFillHover}}; border-color: {{accentFillHover}}; }
QPushButton[accent="true"]:pressed { background: {{accentFillPressed}}; border-color: {{accentFillPressed}}; }
QPushButton[accent="true"]:focus { border: 2px solid {{focusStroke}}; }
QPushButton[segment="first"] { border-top-right-radius: 0px; border-bottom-right-radius: 0px; min-width: 88px; }
QPushButton[segment="last"] { border-top-left-radius: 0px; border-bottom-left-radius: 0px; border-left-width: 0px; min-width: 88px; }
QPushButton[segment]:checked { background: {{accentFill}}; color: {{textOnAccent}}; border-color: {{accentFill}}; font-weight: 600; }
QPushButton[segment]:checked:hover { background: {{accentFillHover}}; }

QComboBox {
    background: {{controlFill}}; color: {{textPrimary}}; border: 1px solid {{controlStroke}};
    border-radius: 4px; padding: 4px 10px; min-height: 24px;
}
QComboBox:hover { background: {{controlFillHover}}; }
QComboBox:focus { border: 2px solid {{focusStroke}}; padding: 3px 9px; }
QComboBox:disabled { color: {{textDisabled}}; border-color: {{dividerStroke}}; }
QComboBox::drop-down { border: none; width: 28px; }
QComboBox QAbstractItemView {
    background: {{cardBackground}}; color: {{textPrimary}}; border: 1px solid {{controlStroke}};
    selection-background-color: {{subtleFillHover}}; selection-color: {{textPrimary}}; outline: 0; padding: 4px;
}

QLineEdit, QSpinBox {
    background: {{controlFill}}; color: {{textPrimary}}; border: 1px solid {{controlStroke}};
    border-radius: 4px; padding: 4px 8px; min-height: 24px;
    selection-background-color: {{accentFill}}; selection-color: {{textOnAccent}};
}
QLineEdit:hover, QSpinBox:hover { background: {{controlFillHover}}; }
QLineEdit:focus, QSpinBox:focus { border: 1px solid {{accentFill}}; border-bottom: 2px solid {{accentFill}}; }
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

QProgressBar { background: {{controlFillHover}}; border: none; border-radius: 3px; min-height: 6px; max-height: 6px; }
QProgressBar::chunk { background: {{textSecondary}}; border-radius: 3px; }
QProgressBar[active="true"]::chunk { background: {{successForeground}}; }

QTabBar { qproperty-drawBase: 0; }
QTabBar::tab {
    background: transparent; color: {{textSecondary}}; border: none; border-bottom: 3px solid transparent;
    padding: 8px 10px 6px 10px; margin-right: 2px;
}
QTabBar::tab:hover { color: {{textPrimary}}; background: {{subtleFillHover}}; border-top-left-radius: 4px; border-top-right-radius: 4px; }
QTabBar::tab:selected { color: {{textPrimary}}; border-bottom: 3px solid {{accentFill}}; font-weight: 600; }

QScrollBar:vertical { background: transparent; width: 10px; margin: 2px; }
QScrollBar:horizontal { background: transparent; height: 10px; margin: 2px; }
QScrollBar::handle:vertical { background: {{controlStroke}}; border-radius: 3px; min-height: 32px; }
QScrollBar::handle:horizontal { background: {{controlStroke}}; border-radius: 3px; min-width: 32px; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0px; height: 0px; }
QScrollBar::add-page, QScrollBar::sub-page { background: none; }

QSplitter::handle { background: transparent; }

QMenu { background: {{cardBackground}}; color: {{textPrimary}}; border: 1px solid {{controlStroke}}; border-radius: 8px; padding: 4px; }
QMenu::item { padding: 6px 28px 6px 28px; border-radius: 4px; }
QMenu::item:selected { background: {{subtleFillHover}}; }
QMenu::item:disabled { color: {{textDisabled}}; }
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
        qss.replace(QStringLiteral("{{%1}}").arg(QLatin1String(name)), QString::number(size, 'f', 1));
    return qss;
}
