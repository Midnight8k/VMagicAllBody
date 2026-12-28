#pragma once

class QAbstractButton;

// The pictures of the Windows 11 icon font that the app's main buttons show in the Fluent style. The font
// belongs to Windows and is used from there; without it, or in another style, the buttons have only their text.
enum class LookIcon : char16_t {
    Camera = 0xE714,
    Stop = 0xE71A,
    WholeBody = 0xE805,
    UpperBody = 0xE77B,
    Hand = 0xE815,
    PopOut = 0xE8A7,
    BringBack = 0xE73F,
    Appearance = 0xE771,
    Store = 0xE719,
    Language = 0xE774, // a globe; shown in every style
    Add = 0xE710,
    Folder = 0xE8B7,
};

// Gives the button this icon and keeps it in step with the look. May be called again with another icon.
void setLookIcon(QAbstractButton *button, LookIcon icon);
