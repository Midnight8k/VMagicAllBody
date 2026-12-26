#pragma once

#include <QComboBox>

// A drop-down list with a chevron: a style sheet can only draw one from an image file, so without this the
// closed list looks like a text field.
class DropDown : public QComboBox
{
    Q_OBJECT

public:
    explicit DropDown(QWidget *parent = nullptr);

protected:
    void paintEvent(QPaintEvent *event) override;
};
