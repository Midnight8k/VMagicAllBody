#pragma once

#include "app/ThemeLook.h"

#include <QHash>
#include <QList>
#include <QWidget>

class FlowLayout;
class QLabel;
class QPushButton;

// Pictures of themes, each drawn with the theme's own colours, font and controls, in the light or dark mode
// that the app is in. The themes of an installed package can be put to use here.
class ThemeGallery : public QWidget
{
    Q_OBJECT

public:
    explicit ThemeGallery(QWidget *parent = nullptr);

    enum class Mode { Preview, Choose, }; // Choose also offers the app's standard look
    void show(const QList<ThemeLook> &looks, Mode mode);

private:
    void updateButtons();

    FlowLayout *m_tiles = nullptr;
    QLabel *m_note = nullptr;
    QHash<QString, QPushButton *> m_buttons; // by the key of the look
};
