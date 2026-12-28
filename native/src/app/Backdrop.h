#pragma once

#include "app/ThemeLook.h"

#include <QDateTime>
#include <QPixmap>
#include <QTimer>
#include <QWidget>

class QImage;
class QPainter;
struct ThemeTokens;

// The lowest layer of a window, behind everything in it, painted with the picture of the look, if it has one.
class Backdrop : public QWidget
{
    Q_OBJECT

public:
    explicit Backdrop(QWidget *parent); // always as large as the window

    // Draws the picture of a look into `size`, for the previews in the store too.
    static void paint(QPainter &painter, const QSize &size, const ThemeLook &look, const ThemeTokens &tokens);
    // The lowest contrast of a text of this colour with any place of the picture, seen through glass of the
    // colour `glass` (invalid: none), or 21 without a picture. Mica is not looked at: it is tinted until it suits the text.
    static double lowestContrast(const ThemeLook &look, const ThemeTokens &tokens, const QColor &text, const QColor &glass = QColor());
    // Gives the title bar the colours of the look (Windows 11), or its usual ones back.
    static void colourTitleBar(QWidget *window, const QColor &top);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    void refresh(); // if the wallpaper is another one now

    void drawPicture();

    QPixmap m_picture; // slow to draw, so it is kept while the size and the look stay
    QTimer m_resized;  // until then, the old picture is stretched
    QString m_wallpaper;
    QDateTime m_wallpaperChanged;
};
