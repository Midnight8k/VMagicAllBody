#include "app/AppearanceDialog.h"

#include "app/DropDown.h"
#include "app/Theme.h"
#include "app/ToggleSwitch.h"

#include <QAbstractItemView>
#include <QDialogButtonBox>
#include <QFontDatabase>
#include <QLabel>
#include <QPushButton>
#include <QRawFont>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

namespace {

constexpr int kFieldSpacing = 4;
constexpr int kSectionSpacing = 16;
constexpr int kContentWidth = 420; // at 100 % text size
constexpr int kMinimumCharacters = 16;
constexpr int kPopupPadding = 48; // item padding + scroll bar
constexpr double kScreenShare = 0.9;

QLabel *makeText(const QString &text, const char *role)
{
    auto *label = new QLabel(text);
    label->setProperty("role", QString::fromLatin1(role));
    label->setWordWrap(true);
    return label;
}

void addField(QVBoxLayout *layout, const QString &name, QWidget *field, const QString &help = QString())
{
    auto *box = new QVBoxLayout;
    box->setSpacing(kFieldSpacing);
    if (!name.isEmpty()) {
        QLabel *label = makeText(name, "secondary");
        label->setBuddy(field);
        box->addWidget(label);
    }
    box->addWidget(field);
    if (!help.isEmpty()) {
        field->setAccessibleDescription(help);
        box->addWidget(makeText(help, "caption"));
    }
    layout->addLayout(box);
}

} // namespace

AppearanceDialog::AppearanceDialog(QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(tr("Appearance"));
    const Theme &theme = Theme::instance();

    m_scheme = new DropDown;
    m_scheme->addItem(tr("Use Windows setting"), static_cast<int>(Qt::ColorScheme::Unknown));
    m_scheme->addItem(tr("Light"), static_cast<int>(Qt::ColorScheme::Light));
    m_scheme->addItem(tr("Dark"), static_cast<int>(Qt::ColorScheme::Dark));

    m_highContrast = new ToggleSwitch(tr("High contrast"));
    m_windowsContrast = makeText(tr("A Windows contrast theme is on, so the app uses its colours."), "caption");

    m_font = new DropDown;
    m_font->addItem(tr("Windows font (%1)").arg(Theme::defaultFontFamily()), QString());
    auto addFonts = [this](const QStringList &families) {
        if (!families.isEmpty())
            m_font->insertSeparator(m_font->count());
        for (const QString &family : families)
            m_font->addItem(family, family);
    };
    addFonts(readableFonts());
    addFonts(otherFonts());
    m_font->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_font->setMinimumContentsLength(kMinimumCharacters);

    m_textSize = new DropDown;
    m_textSize->addItem(QString(), 0); // named in showChoices()
    for (int percent : Theme::kTextSizes)
        m_textSize->addItem(tr("%1%").arg(percent), percent);

    auto *content = new QWidget;
    content->setProperty("role", QStringLiteral("page"));
    auto *fields = new QVBoxLayout(content);
    fields->setSpacing(kSectionSpacing);
    addField(fields, tr("Theme"), m_scheme);
    addField(fields, QString(), m_highContrast, tr("Black and white with strong outlines. Works with light and dark."));
    fields->addWidget(m_windowsContrast);
    addField(fields, tr("Font"), m_font, tr("The first fonts in the list are the easiest to read."));
    addField(fields, tr("Text size"), m_textSize, tr("In the main window, Ctrl+Plus and Ctrl+Minus change it too, and Ctrl+0 goes back to the Windows setting."));
    fields->addStretch(1);

    m_scroll = new QScrollArea; // for large text on a small screen
    m_scroll->setProperty("role", QStringLiteral("settingsPage"));
    m_scroll->setAccessibleName(windowTitle());
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroll->setWidget(content);

    auto *buttons = new QDialogButtonBox;
    QPushButton *reset = buttons->addButton(tr("Reset"), QDialogButtonBox::ResetRole);
    reset->setToolTip(tr("Go back to the Windows theme, font and text size."));
    QPushButton *close = buttons->addButton(QDialogButtonBox::Close);
    close->setDefault(true);
    connect(reset, &QPushButton::clicked, this, [] { Theme::instance().resetPreferences(); });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::close);

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(m_scroll, 1);
    layout->addWidget(buttons);

    connect(m_scheme, &QComboBox::currentIndexChanged, this,
            [this] { Theme::instance().setColorSchemePreference(static_cast<Qt::ColorScheme>(m_scheme->currentData().toInt())); });
    connect(m_highContrast, &QCheckBox::toggled, this, [](bool on) { Theme::instance().setHighContrastPreference(on); });
    connect(m_font, &QComboBox::currentIndexChanged, this, [this] { Theme::instance().setFontPreference(m_font->currentData().toString()); });
    connect(m_textSize, &QComboBox::currentIndexChanged, this, [this] { Theme::instance().setTextSizePreference(m_textSize->currentData().toInt()); });
    connect(&theme, &Theme::changed, this, &AppearanceDialog::showChoices);
    showChoices();
    m_scheme->setFocus();
}

QStringList AppearanceDialog::readableFonts()
{
    QStringList found;
    for (const char *family : {"Atkinson Hyperlegible Next", "Atkinson Hyperlegible", "Lexend", "OpenDyslexic", "Verdana", "Tahoma",
                               "Trebuchet MS", "Calibri", "Arial", "Comic Sans MS", "Georgia"}) {
        const QString name = QString::fromLatin1(family);
        if (QFontDatabase::hasFamily(name) && name != Theme::defaultFontFamily())
            found << name;
    }
    return found;
}

QStringList AppearanceDialog::otherFonts()
{
    static const QStringList all = [] {
        QStringList usable;
        for (const QString &family : QFontDatabase::families(QFontDatabase::Latin)) {
            // Not the vertical variants ("@..."), nor fonts of symbols, which would make the app unreadable.
            if (family.startsWith(QLatin1Char('@')) || QFontDatabase::isPrivateFamily(family) || !QFontDatabase::isSmoothlyScalable(family)
                || QFontDatabase::writingSystems(family).contains(QFontDatabase::Symbol))
                continue;
            const QRawFont font = QRawFont::fromFont(QFont(family), QFontDatabase::Latin);
            const QString sample = QStringLiteral("AEgmsz059");
            if (font.isValid() && font.familyName() == family
                && std::all_of(sample.begin(), sample.end(), [&font](QChar c) { return font.supportsCharacter(c); }))
                usable << family;
        }
        return usable;
    }();
    QStringList others = all;
    others.removeIf([readable = readableFonts()](const QString &family) { return readable.contains(family) || family == Theme::defaultFontFamily(); });
    return others;
}

void AppearanceDialog::showChoices()
{
    const Theme &theme = Theme::instance();
    const QSignalBlocker blockScheme(m_scheme);
    const QSignalBlocker blockFont(m_font);
    const QSignalBlocker blockTextSize(m_textSize);
    const QSignalBlocker blockContrast(m_highContrast);
    m_scheme->setCurrentIndex(std::max(0, m_scheme->findData(static_cast<int>(theme.colorSchemePreference()))));
    m_highContrast->setChecked(theme.highContrastPreference());
    m_highContrast->update(); // its signals are blocked, which also stops its animation
    m_windowsContrast->setVisible(Theme::windowsHighContrast());
    m_font->setCurrentIndex(std::max(0, m_font->findData(theme.fontPreference())));
    m_textSize->setItemText(0, tr("Use Windows setting (%1%)").arg(Theme::windowsTextSize()));
    m_textSize->setCurrentIndex(std::max(0, m_textSize->findData(theme.textSizePreference())));
    // After every widget has its new font.
    QTimer::singleShot(0, this, &AppearanceDialog::fitToContent);
}

void AppearanceDialog::fitToContent()
{
    QWidget *content = m_scroll->widget();
    m_font->view()->setMinimumWidth(m_font->view()->sizeHintForColumn(0) + kPopupPadding);
    const QSize available = screen()->availableSize() * kScreenShare;
    const int width = std::min(available.width(), static_cast<int>(kContentWidth * Theme::instance().textScale()));
    const int frame = 2 * m_scroll->frameWidth() + 2 * Theme::instance().tokens().focusWidth;
    const int contentHeight = content->layout()->totalHeightForWidth(width - frame);
    const QMargins margins = layout()->contentsMargins();
    const int rest = layout()->sizeHint().height() - m_scroll->sizeHint().height();
    resize(width + margins.left() + margins.right(), std::min(available.height(), contentHeight + frame + rest));
}

void AppearanceDialog::showEvent(QShowEvent *event)
{
    fitToContent();
    QDialog::showEvent(event);
}
