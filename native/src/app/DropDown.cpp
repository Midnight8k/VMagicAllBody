#include "app/DropDown.h"

#include <QPainter>
#include <QStyle>
#include <QStyleOption>

namespace {

constexpr int kChevronBox = 28; // the width of QComboBox::drop-down in the style sheet

} // namespace

DropDown::DropDown(QWidget *parent)
    : QComboBox(parent)
{
}

void DropDown::paintEvent(QPaintEvent *event)
{
    QComboBox::paintEvent(event);
    QPainter painter(this);
    QStyleOption option;
    option.initFrom(this);
    option.rect = QRect(layoutDirection() == Qt::RightToLeft ? 0 : width() - kChevronBox, 0, kChevronBox, height());
    style()->drawPrimitive(QStyle::PE_IndicatorArrowDown, &option, &painter, this); // see ModernStyle
}
