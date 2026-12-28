#pragma once

#include <QCheckBox>
#include <QVariantAnimation>

// Fluent-style toggle switch for settings that take effect immediately. It is a QCheckBox underneath
// (same API, signals and screen-reader role), drawn as a track with a sliding knob. On/off is shown by
// knob position and size as well as colour, so it never relies on colour alone.
class ToggleSwitch : public QCheckBox
{
    Q_OBJECT

public:
    explicit ToggleSwitch(const QString &text, QWidget *parent = nullptr);
    Q_DISABLE_COPY_MOVE(ToggleSwitch)

    // The label wraps onto more lines when the switch is narrower than its one-line width (long
    // translations), so a settings page never gets wider than its panel.
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    bool hitButton(const QPoint &pos) const override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    void animateTo(bool on);
    void paintText(QPainter &p);
    int textLeft() const;
    QRect textBounds(int width) const; // the wrapped label for a given widget width

    QVariantAnimation m_knob; // 0 = off, 1 = on
    qreal m_position = 0.0;
    bool m_hovered = false;
};
