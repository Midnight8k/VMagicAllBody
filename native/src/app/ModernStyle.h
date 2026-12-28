#pragma once

#include <QProxyStyle>

// Fusion with Fluent-style details the style sheet cannot express: rounded check boxes in the accent
// colour, chevron arrows, a rounded keyboard-focus ring, and keyboard-only focus on buttons (so a
// mouse click never leaves a focus ring behind, while Tab still reaches every control).
class ModernStyle : public QProxyStyle
{
    Q_OBJECT

public:
    ModernStyle();

    void polish(QWidget *widget) override;
    using QProxyStyle::polish;
    void drawPrimitive(PrimitiveElement element, const QStyleOption *option, QPainter *painter,
                       const QWidget *widget = nullptr) const override;
    // Buttons, cards, drop-downs and sliders in the styles that a style sheet cannot draw (see LookPainter).
    void drawControl(ControlElement element, const QStyleOption *option, QPainter *painter,
                     const QWidget *widget = nullptr) const override;
    void drawComplexControl(ComplexControl control, const QStyleOptionComplex *option, QPainter *painter,
                            const QWidget *widget = nullptr) const override;
    QRect subControlRect(ComplexControl control, const QStyleOptionComplex *option, SubControl part,
                         const QWidget *widget = nullptr) const override;
    int pixelMetric(PixelMetric metric, const QStyleOption *option = nullptr, const QWidget *widget = nullptr) const override;
    int styleHint(StyleHint hint, const QStyleOption *option = nullptr, const QWidget *widget = nullptr,
                  QStyleHintReturn *returnData = nullptr) const override;
};
