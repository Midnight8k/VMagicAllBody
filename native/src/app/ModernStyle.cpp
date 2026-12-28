#include "app/ModernStyle.h"

#include "app/Backdrop.h"
#include "app/LookPainter.h"
#include "app/Theme.h"

#include <QAbstractButton>
#include <QComboBox>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSlider>
#include <QStyleFactory>
#include <QStyleOption>
#include <QTabBar>

namespace {

constexpr int kIndicatorSize = 20;
constexpr qreal kIndicatorRadius = 4.0;
constexpr qreal kFocusRadius = 4.0;
constexpr qreal kChevronHalfWidth = 4.0;
constexpr qreal kChevronHalfHeight = 2.5;
constexpr int kSliderHandle = 22;
constexpr int kSliderGroove = 4;
constexpr int kComboPadding = 7;
constexpr int kMenuArrowMargin = 6;

bool isPainted()
{
    return Theme::instance().look().style != LookStyle::Flat;
}

LookPainter painterFor(QPainter &painter, const QWidget *widget)
{
    const Theme &theme = Theme::instance();
    return {painter, theme.tokens(), theme.look(), static_cast<quint32>(qHash(widget))};
}

LookPainter::State stateOf(const QStyleOption &option)
{
    return {option.state.testFlag(QStyle::State_Enabled), option.state.testFlag(QStyle::State_MouseOver),
            option.state.testFlag(QStyle::State_Sunken), option.state.testFlag(QStyle::State_On),
            option.state.testFlag(QStyle::State_HasFocus)};
}

} // namespace

ModernStyle::ModernStyle()
    : QProxyStyle(QStyleFactory::create(QStringLiteral("Fusion")))
{
}

void ModernStyle::polish(QWidget *widget)
{
    QProxyStyle::polish(widget);
    // Keyboard-only focus ("focus-visible"): clicking never shows a ring, Tab still reaches the control.
    if (qobject_cast<QAbstractButton *>(widget) || qobject_cast<QComboBox *>(widget) || qobject_cast<QSlider *>(widget)
        || qobject_cast<QTabBar *>(widget))
        widget->setFocusPolicy(Qt::TabFocus);
    // The main window's title bar follows its Backdrop instead.
    const Qt::WindowType type = widget->windowType();
    if (type == Qt::Dialog && widget->testAttribute(Qt::WA_WState_Created) && !widget->windowFlags().testFlag(Qt::FramelessWindowHint)) {
        const Theme &theme = Theme::instance();
        Backdrop::colourTitleBar(widget, theme.look().key.isEmpty() ? QColor() : theme.tokens().solidBackgroundBase);
    }
}

void ModernStyle::drawControl(ControlElement element, const QStyleOption *option, QPainter *painter, const QWidget *widget) const
{
    if (!isPainted()) {
        QProxyStyle::drawControl(element, option, painter, widget);
        return;
    }
    switch (element) {
    case CE_PushButtonBevel: {
        LookPainter::State state = stateOf(*option);
        const QString segment = widget ? widget->property("segment").toString() : QString();
        // Like in the style sheet, only these have the colour for text on the accent colour.
        state.pressed |= state.on && segment.isEmpty();
        state.on = (state.on && !segment.isEmpty()) || (widget && widget->property("accent").toBool());
        Qt::Edges joined;
        if (segment == QLatin1String("first"))
            joined = Qt::RightEdge;
        else if (segment == QLatin1String("last"))
            joined = Qt::LeftEdge;
        painterFor(*painter, widget).button(option->rect, state, joined);
        const auto *button = qstyleoption_cast<const QStyleOptionButton *>(option);
        if (button && button->features.testFlag(QStyleOptionButton::HasMenu)) {
            const int width = proxy()->pixelMetric(PM_MenuButtonIndicator, option, widget);
            QStyleOption arrow = *option;
            arrow.rect = visualRect(option->direction, option->rect,
                                    QRect(option->rect.right() - width - kMenuArrowMargin, option->rect.top(), width, option->rect.height()));
            proxy()->drawPrimitive(PE_IndicatorArrowDown, &arrow, painter, widget);
        }
        return;
    }
    case CE_ShapedFrame: {
        const QString role = widget ? widget->property("role").toString() : QString();
        if (role == QLatin1String("card"))
            painterFor(*painter, widget).card(option->rect);
        else if (role == QLatin1String("viewport"))
            painterFor(*painter, widget).viewport(option->rect, widget->property("keyboardFocus").toBool());
        else
            QProxyStyle::drawControl(element, option, painter, widget);
        return;
    }
    default:
        QProxyStyle::drawControl(element, option, painter, widget);
    }
}

void ModernStyle::drawComplexControl(ComplexControl control, const QStyleOptionComplex *option, QPainter *painter,
                                     const QWidget *widget) const
{
    if (isPainted() && control == CC_ComboBox) {
        LookPainter::State state = stateOf(*option);
        state.on = false; // set while its list is open
        painterFor(*painter, widget).button(option->rect, state);
        return;
    }
    const auto *slider = qstyleoption_cast<const QStyleOptionSlider *>(option);
    if (isPainted() && control == CC_Slider && slider && slider->orientation == Qt::Horizontal) {
        const QRectF handle = proxy()->subControlRect(control, option, SC_SliderHandle, widget);
        const QRectF all = option->rect;
        const QRectF groove(all.left() + 1.0, handle.center().y() - kSliderGroove / 2.0, all.width() - 2.0, kSliderGroove);
        LookPainter::State state = stateOf(*option);
        state.pressed = option->activeSubControls.testFlag(SC_SliderHandle) && state.pressed;
        painterFor(*painter, widget).slider(groove, handle, state, option->direction == Qt::RightToLeft);
        return;
    }
    QProxyStyle::drawComplexControl(control, option, painter, widget);
}

QRect ModernStyle::subControlRect(ComplexControl control, const QStyleOptionComplex *option, SubControl part, const QWidget *widget) const
{
    const QRect rect = QProxyStyle::subControlRect(control, option, part, widget);
    if (isPainted() && control == CC_ComboBox && part == SC_ComboBoxEditField) // the style sheet's padding is not used here
        return option->direction == Qt::RightToLeft ? rect.adjusted(0, 0, -kComboPadding, 0) : rect.adjusted(kComboPadding, 0, 0, 0);
    return rect;
}

int ModernStyle::pixelMetric(PixelMetric metric, const QStyleOption *option, const QWidget *widget) const
{
    switch (metric) {
    case PM_IndicatorWidth:
    case PM_IndicatorHeight:
    case PM_ExclusiveIndicatorWidth:
    case PM_ExclusiveIndicatorHeight:
        return kIndicatorSize;
    case PM_SliderLength:
    case PM_SliderControlThickness:
    case PM_SliderThickness:
        return isPainted() ? kSliderHandle : QProxyStyle::pixelMetric(metric, option, widget);
    default:
        return QProxyStyle::pixelMetric(metric, option, widget);
    }
}

int ModernStyle::styleHint(StyleHint hint, const QStyleOption *option, const QWidget *widget, QStyleHintReturn *returnData) const
{
    // Scrolling a settings page must never change a drop-down it happens to pass over.
    if (hint == SH_ComboBox_AllowWheelScrolling)
        return 0;
    return QProxyStyle::styleHint(hint, option, widget, returnData);
}

void ModernStyle::drawPrimitive(PrimitiveElement element, const QStyleOption *option, QPainter *painter,
                                const QWidget *widget) const
{
    const ThemeTokens &t = Theme::instance().tokens();
    const bool enabled = option->state & State_Enabled;
    switch (element) {
    case PE_IndicatorCheckBox:
    case PE_IndicatorItemViewItemCheck: {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        const QRectF box = QRectF(option->rect).adjusted(1.5, 1.5, -1.5, -1.5);
        const bool on = option->state & (State_On | State_NoChange);
        if (isPainted()) {
            painterFor(*painter, widget).check(box, stateOf(*option), option->state.testFlag(State_NoChange));
        } else {
            painter->setPen(QPen(on && enabled ? t.accentFill : (enabled ? t.controlStroke : t.textDisabled), 1.0));
            painter->setBrush(on ? (enabled ? t.accentFill : t.textDisabled) : t.controlFill);
            painter->drawRoundedRect(box, kIndicatorRadius, kIndicatorRadius);
        }
        if (on) {
            QPainterPath mark;
            if (option->state & State_NoChange) {
                mark.moveTo(box.left() + box.width() * 0.28, box.center().y());
                mark.lineTo(box.right() - box.width() * 0.28, box.center().y());
            } else {
                mark.moveTo(box.left() + box.width() * 0.26, box.top() + box.height() * 0.53);
                mark.lineTo(box.left() + box.width() * 0.43, box.top() + box.height() * 0.70);
                mark.lineTo(box.left() + box.width() * 0.75, box.top() + box.height() * 0.33);
            }
            painter->setPen(QPen(t.textOnAccent, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            painter->setBrush(Qt::NoBrush);
            painter->drawPath(mark);
        }
        painter->restore();
        return;
    }
    case PE_IndicatorRadioButton: {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        const QRectF box = QRectF(option->rect).adjusted(1.5, 1.5, -1.5, -1.5);
        const bool on = option->state & State_On;
        if (isPainted()) {
            painterFor(*painter, widget).radio(box, stateOf(*option));
        } else {
            painter->setPen(QPen(on && enabled ? t.accentFill : (enabled ? t.controlStroke : t.textDisabled), 1.0));
            painter->setBrush(on ? (enabled ? t.accentFill : t.textDisabled) : t.controlFill);
            painter->drawEllipse(box);
        }
        if (on) {
            painter->setPen(Qt::NoPen);
            painter->setBrush(t.textOnAccent);
            painter->drawEllipse(box.center(), box.width() * 0.22, box.height() * 0.22);
        }
        painter->restore();
        return;
    }
    case PE_IndicatorArrowDown:
    case PE_IndicatorArrowUp:
    case PE_IndicatorArrowLeft:
    case PE_IndicatorArrowRight: {
        // Thin chevrons in the secondary text colour instead of Fusion's filled triangles.
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        const QPointF c = QRectF(option->rect).center();
        QPainterPath chevron;
        const qreal scale = Theme::instance().textScale();
        const qreal w = kChevronHalfWidth * scale;
        const qreal h = kChevronHalfHeight * scale;
        switch (element) {
        case PE_IndicatorArrowDown:
            chevron.moveTo(c.x() - w, c.y() - h);
            chevron.lineTo(c.x(), c.y() + h);
            chevron.lineTo(c.x() + w, c.y() - h);
            break;
        case PE_IndicatorArrowUp:
            chevron.moveTo(c.x() - w, c.y() + h);
            chevron.lineTo(c.x(), c.y() - h);
            chevron.lineTo(c.x() + w, c.y() + h);
            break;
        case PE_IndicatorArrowLeft:
            chevron.moveTo(c.x() + h, c.y() - w);
            chevron.lineTo(c.x() - h, c.y());
            chevron.lineTo(c.x() + h, c.y() + w);
            break;
        default:
            chevron.moveTo(c.x() - h, c.y() - w);
            chevron.lineTo(c.x() + h, c.y());
            chevron.lineTo(c.x() - h, c.y() + w);
            break;
        }
        painter->setPen(QPen(enabled ? t.textSecondary : t.textDisabled, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter->setBrush(Qt::NoBrush);
        painter->drawPath(chevron);
        painter->restore();
        return;
    }
    case PE_FrameFocusRect: {
        if (qobject_cast<const QTabBar *>(widget)) // the style sheet frames the whole tab; this would cross its text
            return;
        // Visible, rounded keyboard focus ring (WCAG 2.4.7) in the focus colour.
        if (isPainted()) { // with their own ring, see drawControl()
            if (!qobject_cast<const QPushButton *>(widget) && !qobject_cast<const QComboBox *>(widget))
                painterFor(*painter, widget).focusRing(option->rect, kFocusRadius);
            return;
        }
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(QPen(t.focusStroke, t.focusWidth));
        painter->setBrush(Qt::NoBrush);
        painter->drawRoundedRect(QRectF(option->rect).adjusted(1, 1, -1, -1), kFocusRadius, kFocusRadius);
        painter->restore();
        return;
    }
    default:
        QProxyStyle::drawPrimitive(element, option, painter, widget);
    }
}
