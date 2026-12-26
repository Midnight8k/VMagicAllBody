#include "app/ModernStyle.h"

#include "app/Theme.h"

#include <QAbstractButton>
#include <QComboBox>
#include <QPainter>
#include <QPainterPath>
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
}

int ModernStyle::pixelMetric(PixelMetric metric, const QStyleOption *option, const QWidget *widget) const
{
    switch (metric) {
    case PM_IndicatorWidth:
    case PM_IndicatorHeight:
    case PM_ExclusiveIndicatorWidth:
    case PM_ExclusiveIndicatorHeight:
        return kIndicatorSize;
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
        painter->setPen(QPen(on && enabled ? t.accentFill : (enabled ? t.controlStroke : t.textDisabled), 1.0));
        painter->setBrush(on ? (enabled ? t.accentFill : t.textDisabled) : t.controlFill);
        painter->drawRoundedRect(box, kIndicatorRadius, kIndicatorRadius);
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
        painter->setPen(QPen(on && enabled ? t.accentFill : (enabled ? t.controlStroke : t.textDisabled), 1.0));
        painter->setBrush(on ? (enabled ? t.accentFill : t.textDisabled) : t.controlFill);
        painter->drawEllipse(box);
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
