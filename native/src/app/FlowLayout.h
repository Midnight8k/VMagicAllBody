#pragma once

#include <QLayout>
#include <QList>

// Lays widgets out side by side and continues on the next row when the width runs out (large text, long
// translations, a small window). Items added after setTrailing() stand at the right edge while everything
// fits on one row.
class FlowLayout : public QLayout
{
    Q_OBJECT

public:
    FlowLayout(int horizontalSpacing, int verticalSpacing, QWidget *parent = nullptr);
    ~FlowLayout() override;
    Q_DISABLE_COPY_MOVE(FlowLayout)

    // The items added from now on are the trailing ones.
    void setTrailing() { m_firstTrailing = static_cast<int>(m_items.size()); }

    void addItem(QLayoutItem *item) override;
    int count() const override { return static_cast<int>(m_items.size()); }
    QLayoutItem *itemAt(int index) const override { return m_items.value(index); }
    QLayoutItem *takeAt(int index) override;
    Qt::Orientations expandingDirections() const override { return {}; }
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override;
    QSize sizeHint() const override;    // everything on one row
    QSize minimumSize() const override; // the widest item
    void setGeometry(const QRect &rect) override;

private:
    int arrange(const QRect &rect, bool move) const; // returns the height it takes

    QList<QLayoutItem *> m_items; // owned
    int m_horizontalSpacing;
    int m_verticalSpacing;
    int m_firstTrailing = -1;
};
