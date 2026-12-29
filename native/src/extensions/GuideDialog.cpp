#include "extensions/GuideDialog.h"

#include "app/Accessibility.h"
#include "app/FlowLayout.h"
#include "app/Theme.h"
#include "app/ToggleSwitch.h"

#include <QClipboard>
#include <QDialogButtonBox>
#include <QFontDatabase>
#include <QFrame>
#include <QGuiApplication>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QShowEvent>
#include <QStackedWidget>
#include <QTabBar>
#include <QTextBlock>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <chrono>

namespace {

using namespace std::chrono_literals;

constexpr int kSpacing = 8;
constexpr int kSectionSpacing = 16;
constexpr QSize kUsualSize(640, 620);
constexpr double kScreenShare = 0.9;
constexpr auto kCopiedShown = 2s;

QLabel *plainLabel(const QString &text, const char *role)
{
    auto *label = new QLabel;
    label->setTextFormat(Qt::PlainText); // the extension wrote it
    label->setText(text);
    label->setWordWrap(true);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    if (role)
        label->setProperty("role", QString::fromLatin1(role));
    return label;
}

} // namespace

// Code to read and copy: breaks long lines anywhere, and is as high as its text.
class CodeBox : public QPlainTextEdit
{
public:
    explicit CodeBox(const QString &name)
    {
        setReadOnly(true);
        setTabChangesFocus(true);
        setLineWrapMode(QPlainTextEdit::WidgetWidth);
        setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setAccessibleName(name);
        useFont();
        connect(&Theme::instance(), &Theme::changed, this, &CodeBox::useFont);
    }
    void showText(const QString &text)
    {
        setPlainText(text);
        fit();
    }

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        QPlainTextEdit::resizeEvent(event);
        fit();
    }
    void wheelEvent(QWheelEvent *event) override { event->ignore(); } // scrolls the page

private:
    void useFont()
    {
        QFont fixed = QFontDatabase::systemFont(QFontDatabase::FixedFont);
        fixed.setPointSizeF(TypeScale::caption * Theme::instance().textScale());
        setFont(fixed);
        fit();
    }
    void fit()
    {
        qreal height = 0.0;
        for (QTextBlock block = document()->begin(); block.isValid(); block = block.next())
            height += blockBoundingRect(block).height();
        const QMargins margins = contentsMargins();
        const int whole = static_cast<int>(std::ceil(height + 2 * document()->documentMargin())) + margins.top() + margins.bottom();
        if (whole != minimumHeight() || whole != maximumHeight())
            setFixedHeight(whole);
    }
};

GuideDialog::GuideDialog(const ExtensionGuide &guide, const QString &extension, QWidget *parent)
    : QDialog(parent)
    , m_guide(guide)
{
    setWindowTitle(guide.title);
    auto *layout = new QVBoxLayout(this);
    layout->setSpacing(kSpacing);
    layout->addWidget(plainLabel(tr("From the extension %1").arg(extension), "caption"));
    if (!guide.intro.isEmpty())
        layout->addWidget(plainLabel(guide.intro, "secondary"));
    if (!guide.secret.isEmpty()) {
        auto *show = new ToggleSwitch(tr("Show the key"));
        show->setToolTip(tr("Copy works without showing it. Keep it hidden while you stream."));
        connect(show, &QCheckBox::toggled, this, &GuideDialog::showSecret);
        layout->addWidget(show);
    }

    m_tabs = new QTabBar;
    m_tabs->setExpanding(false);
    m_tabs->setDrawBase(false);
    m_tabs->setAccessibleName(guide.title);
    m_pages = new QStackedWidget;
    for (const ExtensionGuide::Page &page : guide.pages) {
        m_tabs->addTab(QString(page.title).replace(QLatin1Char('&'), QLatin1String("&&")));
        m_pages->addWidget(makePage(page));
    }
    m_tabs->setVisible(guide.pages.size() > 1);
    connect(m_tabs, &QTabBar::currentChanged, m_pages, &QStackedWidget::setCurrentIndex);
    layout->addWidget(m_tabs);
    layout->addWidget(m_pages, 1);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::close);
    layout->addWidget(buttons);
    showSecret(false);
}

QWidget *GuideDialog::makePage(const ExtensionGuide::Page &page)
{
    auto *content = new QWidget;
    content->setProperty("role", QStringLiteral("page"));
    auto *column = new QVBoxLayout(content);
    column->setContentsMargins(0, kSpacing, kSpacing, kSpacing);
    column->setSpacing(kSectionSpacing);
    int number = 0;
    for (const ExtensionGuide::Step &step : page.steps) {
        auto *box = new QVBoxLayout;
        box->setSpacing(kSpacing);
        ++number;
        const QString text = page.steps.size() > 1 ? QStringLiteral("%1. %2").arg(number).arg(step.text) : step.text;
        box->addWidget(plainLabel(text, nullptr));
        if (!step.code.isEmpty()) {
            auto *code = new CodeBox(step.text);
            m_codes.append({code, step.code});
            box->addWidget(code);
            auto *copy = new QPushButton(tr("Copy"));
            copy->setAccessibleDescription(step.text);
            auto *again = new QTimer(copy);
            again->setSingleShot(true);
            again->setInterval(kCopiedShown);
            connect(again, &QTimer::timeout, copy, [copy] { copy->setText(tr("Copy")); });
            connect(copy, &QPushButton::clicked, this, [copy, again, text = step.code] {
                QGuiApplication::clipboard()->setText(text);
                copy->setText(tr("Copied"));
                Accessibility::announce(copy, tr("Copied"));
                again->start();
            });
            box->addWidget(copy, 0, Qt::AlignLeft);
        }
        column->addLayout(box);
    }
    column->addStretch(1);
    auto *scroll = new QScrollArea;
    scroll->setProperty("role", QStringLiteral("settingsPage"));
    scroll->setAccessibleName(page.title);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setWidget(content);
    return scroll;
}

void GuideDialog::showSecret(bool shown)
{
    for (const auto &[box, code] : std::as_const(m_codes))
        box->showText(shown ? code : m_guide.hidden(code));
}

void GuideDialog::showEvent(QShowEvent *event)
{
    if (!event->spontaneous() && !testAttribute(Qt::WA_Resized)) {
        const QSize available = screen()->availableSize() * kScreenShare;
        resize((QSizeF(kUsualSize) * std::max(1.0, Theme::instance().textScale() * 0.85)).toSize().boundedTo(available));
    }
    QDialog::showEvent(event);
}
