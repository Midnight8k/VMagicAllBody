#include "extensions/ThemeGallery.h"

#include "app/Accessibility.h"
#include "app/Backdrop.h"
#include "app/FlowLayout.h"
#include "app/LookPainter.h"
#include "app/Theme.h"

#include <QFrame>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QStyle>
#include <QVBoxLayout>

#include <cmath>

namespace {

constexpr int kSpacing = 8;
constexpr int kTilePadding = 10;
constexpr QSize kPicture(236, 150);

QLabel *plainLabel(const QString &text, const char *role = nullptr)
{
    auto *label = new QLabel; // themes bring their own texts, so none is ever read as HTML
    label->setTextFormat(Qt::PlainText);
    label->setText(text);
    label->setWordWrap(true);
    if (role)
        label->setProperty("role", QString::fromLatin1(role));
    return label;
}

// A small window in the look of the theme. It keeps its size when the text gets larger: it is a picture.
class Picture : public QWidget
{
public:
    explicit Picture(ThemeLook look)
        : m_look(std::move(look))
    {
        setFixedSize(kPicture);
        connect(&Theme::instance(), &Theme::changed, this, qOverload<>(&QWidget::update));
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        const ThemeTokens t = Theme::tokensOf(m_look, Theme::instance().tokens().dark);
        QPainter p(this);
        QPainterPath corners;
        corners.addRoundedRect(QRectF(rect()), 6.0, 6.0);
        p.setRenderHint(QPainter::Antialiasing);
        p.setClipPath(corners);
        Backdrop::paint(p, size(), m_look, t);
        LookPainter look(p, t, m_look);
        const QRectF card = QRectF(rect()).adjusted(14, 14, -14, -14);
        look.card(card);

        QFont font = Theme::fontOf(m_look);
        const double body = font.pointSizeF();
        const auto write = [&](const QRectF &where, double size, bool bold, const QColor &colour, const QString &text, Qt::Alignment align) {
            font.setPointSizeF(body * size);
            font.setWeight(bold ? QFont::DemiBold : QFont::Normal);
            p.setFont(font);
            p.setPen(colour);
            p.drawText(where, static_cast<int>(align | Qt::AlignVCenter | Qt::TextSingleLine), text);
        };
        const QRectF inside = card.adjusted(14, 8, -14, -12);
        write({inside.left(), inside.top(), 80, 40}, 2.0, true, t.textPrimary, QStringLiteral("Aa"), Qt::AlignLeft);
        write({inside.left() + 74, inside.top() + 4, inside.width() - 74, 34}, 0.85, false, t.textSecondary, QStringLiteral("Bb Gg 123"),
              Qt::AlignRight);
        const double row = inside.top() + 54;
        look.toggle({inside.left() + 0.5, row - 9.5, 37, 19}, 1.0, {.on = true});
        look.slider({inside.left() + 54, row - 2, inside.width() - 54, 4}, {inside.left() + 118, row - 10, 20, 20}, {.on = true}, false);
        const double half = (inside.width() - 10) / 2.0;
        const QRectF first(inside.left(), inside.bottom() - 30, half, 30);
        const QRectF second = first.translated(half + 10, 0);
        look.button(first, {.on = true});
        look.button(second, {});
        write(first, 0.85, true, t.textOnAccent, QStringLiteral("Abc"), Qt::AlignHCenter);
        write(second, 0.85, false, t.textPrimary, QStringLiteral("Abc"), Qt::AlignHCenter);
        p.setClipping(false);
        p.setPen(QPen(Theme::instance().tokens().controlStroke, 1.0));
        p.setBrush(Qt::NoBrush);
        p.drawPath(corners);
    }

private:
    const ThemeLook m_look;
};

} // namespace

ThemeGallery::ThemeGallery(QWidget *parent)
    : QWidget(parent)
{
    setProperty("role", QStringLiteral("page"));
    auto *column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(kSpacing);
    m_note = plainLabel(tr("High contrast is on, so a theme only changes the font."), "secondary");
    column->addWidget(m_note);
    m_tiles = new FlowLayout(kSpacing, kSpacing);
    column->addLayout(m_tiles);
    connect(&Theme::instance(), &Theme::changed, this, &ThemeGallery::updateButtons);
}

void ThemeGallery::show(const QList<ThemeLook> &looks, Mode mode)
{
    while (QLayoutItem *item = m_tiles->takeAt(0)) {
        item->widget()->hide();
        item->widget()->deleteLater();
        delete item;
    }
    m_buttons.clear();
    QList<ThemeLook> all = looks;
    if (mode == Mode::Choose) {
        ThemeLook standard;
        standard.name = tr("Standard");
        standard.description = tr("The app's own look, in your Windows colours.");
        all.prepend(standard);
    }
    for (const ThemeLook &look : std::as_const(all)) {
        auto *tile = new QFrame;
        tile->setProperty("role", QStringLiteral("card"));
        auto *column = new QVBoxLayout(tile);
        column->setContentsMargins(kTilePadding, kTilePadding, kTilePadding, kTilePadding);
        column->setSpacing(kSpacing);
        auto *picture = new Picture(look);
        Accessibility::setPicture(picture, tr("Preview of %1").arg(look.name));
        column->addWidget(picture, 0, Qt::AlignHCenter);
        QLabel *name = plainLabel(look.name);
        QFont bold = name->font();
        bold.setWeight(QFont::DemiBold);
        name->setFont(bold);
        column->addWidget(name);
        column->addWidget(plainLabel(look.description, "caption"));
        column->addStretch(1);
        if (mode == Mode::Choose) {
            auto *use = new QPushButton;
            use->setCheckable(true);
            m_buttons.insert(look.key, use);
            connect(use, &QPushButton::clicked, this, [this, key = look.key, title = look.name] {
                Theme::instance().setLookPreference(key); // the one in use stays so when it is pressed again
                Accessibility::announce(this, tr("%1 is in use.").arg(title));
            });
            use->setAccessibleName(tr("Use %1").arg(look.name));
            column->addWidget(use);
        }
        m_tiles->addWidget(tile);
        tile->show();
    }
    updateButtons();
}

void ThemeGallery::updateButtons()
{
    const Theme &theme = Theme::instance();
    m_note->setVisible(!m_buttons.isEmpty() && theme.tokens().highContrast);
    for (auto it = m_buttons.cbegin(); it != m_buttons.cend(); ++it) {
        const bool inUse = it.key() == theme.lookPreference();
        it.value()->setChecked(inUse);
        if (it.value()->property("accent").toBool() != inUse) {
            it.value()->setProperty("accent", inUse);
            it.value()->style()->unpolish(it.value());
            it.value()->style()->polish(it.value());
        }
        it.value()->setText(inUse ? QStringLiteral("✓ ") + tr("In use") : tr("Use"));
    }
    // Every tile as wide as its picture, or wider for larger text, and as high as the highest one.
    const int width = std::max(kPicture.width() + 2 * kTilePadding, static_cast<int>(std::lround(200 * theme.textScale())));
    int height = 0;
    for (int i = 0; i < m_tiles->count(); ++i) {
        QWidget *tile = m_tiles->itemAt(i)->widget();
        tile->ensurePolished();
        for (QWidget *child : tile->findChildren<QWidget *>())
            child->ensurePolished();
        tile->layout()->invalidate();
        height = std::max(height, tile->layout()->totalHeightForWidth(width));
    }
    for (int i = 0; i < m_tiles->count(); ++i)
        m_tiles->itemAt(i)->widget()->setFixedSize(width, height);
}
