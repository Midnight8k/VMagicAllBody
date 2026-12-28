#include "app/ToggleSwitch.h"

#include "app/LookPainter.h"
#include "app/Theme.h"

#include <QEnterEvent>
#include <QPainter>

#include <algorithm>
#include <cmath>

namespace {

// At 100 % text size; the switch grows with the text (see scaled()).
constexpr int kTrackWidth = 40;
constexpr int kTrackHeight = 20;
constexpr int kTextGap = 12;
constexpr int kFocusMargin = 4;    // room for the focus ring around the track
constexpr qreal kKnobOff = 12.0;   // diameters: the knob grows when on, a cue besides colour
constexpr qreal kKnobOn = 14.0;
constexpr qreal kKnobHoverGrow = 2.0;
constexpr int kAnimationMs = 150;  // small element: 100-150 ms, decelerating
constexpr int kMinTextWidth = 120; // narrowest the label gets before wrapping word by word
constexpr qreal kSettledEpsilon = 1.0e-6;

int scaled(int size)
{
    return static_cast<int>(std::lround(size * Theme::instance().textScale()));
}

int trackWidth()
{
    return scaled(kTrackWidth);
}

int trackHeight()
{
    return scaled(kTrackHeight);
}

} // namespace

ToggleSwitch::ToggleSwitch(const QString &text, QWidget *parent)
    : QCheckBox(text, parent)
{
    setCursor(Qt::PointingHandCursor);
    m_knob.setDuration(kAnimationMs);
    m_knob.setEasingCurve(QEasingCurve::OutCubic);
    connect(&m_knob, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        m_position = v.toReal();
        update();
    });
    connect(this, &QCheckBox::toggled, this, &ToggleSwitch::animateTo);
    QSizePolicy policy(QSizePolicy::Preferred, QSizePolicy::Minimum); // taller when the label wraps
    policy.setHeightForWidth(true);
    setSizePolicy(policy);
}

int ToggleSwitch::textLeft() const
{
    return kFocusMargin + trackWidth() + kTextGap;
}

QRect ToggleSwitch::textBounds(int width) const
{
    const int available = std::max(1, width - textLeft() - kFocusMargin);
    return QFontMetrics(font()).boundingRect(QRect(0, 0, available, 1 << 16), Qt::TextWordWrap | Qt::TextShowMnemonic, text());
}

QSize ToggleSwitch::minimumSizeHint() const
{
    const QSize one = sizeHint();
    if (text().isEmpty())
        return one;
    return {std::min(one.width(), textLeft() + kMinTextWidth + kFocusMargin), one.height()};
}

int ToggleSwitch::heightForWidth(int width) const
{
    const int line = std::max(trackHeight(), QFontMetrics(font()).height()) + 2 * kFocusMargin;
    if (text().isEmpty())
        return line;
    return std::max(line, textBounds(width).height() + 2 * kFocusMargin);
}

void ToggleSwitch::animateTo(bool on)
{
    const qreal target = on ? 1.0 : 0.0;
    m_knob.stop();
    // Instant when hidden (initial state) or when Windows animations are turned off.
    if (!isVisible() || Theme::reducedMotion()) {
        m_position = target;
        update();
        return;
    }
    m_knob.setStartValue(m_position);
    m_knob.setEndValue(target);
    m_knob.start();
}

QSize ToggleSwitch::sizeHint() const
{
    const QFontMetrics fm(font());
    const int textWidth = text().isEmpty() ? 0 : kTextGap + fm.horizontalAdvance(text());
    const int height = std::max(trackHeight(), fm.height()) + 2 * kFocusMargin;
    return {kFocusMargin + trackWidth() + textWidth + kFocusMargin, height};
}

bool ToggleSwitch::hitButton(const QPoint &pos) const
{
    return rect().contains(pos);
}

void ToggleSwitch::changeEvent(QEvent *event)
{
    if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange)
        updateGeometry(); // the label may wrap differently now
    QCheckBox::changeEvent(event);
}

void ToggleSwitch::enterEvent(QEnterEvent *event)
{
    m_hovered = true;
    update();
    QCheckBox::enterEvent(event);
}

void ToggleSwitch::leaveEvent(QEvent *event)
{
    m_hovered = false;
    update();
    QCheckBox::leaveEvent(event);
}

void ToggleSwitch::paintEvent(QPaintEvent *)
{
    const qreal settled = isChecked() ? 1.0 : 0.0;
    if (m_knob.state() == QAbstractAnimation::Stopped && std::abs(m_position - settled) > kSettledEpsilon)
        m_position = settled; // state set while hidden or before the first paint
    const ThemeTokens &t = Theme::instance().tokens();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const bool enabled = isEnabled();
    // The track sits beside the first line of the label (centred when the label is one line).
    const int firstLine = std::max(trackHeight(), QFontMetrics(font()).height()) + 2 * kFocusMargin;
    const QRectF track(kFocusMargin + 0.5, (std::min(height(), firstLine) - trackHeight()) / 2.0 + 0.5, trackWidth() - 1.0,
                       trackHeight() - 1.0);
    const qreal radius = track.height() / 2.0;

    if (hasFocus()) { // keyboard focus only (see ModernStyle::polish)
        p.setPen(QPen(t.focusStroke, t.focusWidth));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(track.adjusted(-3, -3, 3, 3), radius + 3, radius + 3);
    }

    const bool on = m_position >= 0.5;
    if (const ThemeLook &look = Theme::instance().look(); look.style != LookStyle::Flat) {
        LookPainter(p, t, look, static_cast<quint32>(qHash(this)))
            .toggle(track, m_position, {enabled, m_hovered, isDown(), on, false});
        paintText(p);
        return;
    }
    const QColor accent = enabled ? (m_hovered ? t.accentFillHover : t.accentFill) : t.textDisabled;
    if (on) {
        p.setPen(QPen(accent, 1.0));
        p.setBrush(accent);
    } else {
        p.setPen(QPen(enabled ? t.controlStroke : t.textDisabled, 1.0));
        p.setBrush(m_hovered && enabled ? t.controlFillHover : t.controlFill);
    }
    p.drawRoundedRect(track, radius, radius);

    qreal knob = kKnobOff + (kKnobOn - kKnobOff) * m_position + (m_hovered && enabled ? kKnobHoverGrow : 0.0);
    knob *= Theme::instance().textScale();
    knob = std::min(knob, track.height() - 4.0);
    const qreal travel = track.width() - track.height();
    const QPointF centre(track.left() + track.height() / 2.0 + travel * m_position, track.center().y());
    p.setPen(Qt::NoPen);
    p.setBrush(on ? (enabled ? t.textOnAccent : t.controlFill) : (enabled ? t.textSecondary : t.textDisabled));
    p.drawEllipse(centre, knob / 2.0, knob / 2.0);

    paintText(p);
}

void ToggleSwitch::paintText(QPainter &p)
{
    const ThemeTokens &t = Theme::instance().tokens();
    if (!text().isEmpty()) {
        p.setPen(isEnabled() ? t.textPrimary : t.textDisabled);
        const QRect textRect(textLeft(), 0, width() - textLeft() - kFocusMargin, height());
        p.drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft | Qt::TextWordWrap | Qt::TextShowMnemonic, text());
    }
}
