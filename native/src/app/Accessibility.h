#pragma once

#include <QObject>
#include <QString>

class QWidget;

// What Qt Widgets do not do for assistive technology and keyboard users on their own.
namespace Accessibility {

enum class Urgency { Polite, Assertive, }; // Assertive interrupts what is being read

// Has a running screen reader say `message`; nothing happens without one.
void announce(QObject *source, const QString &message, Urgency urgency = Urgency::Polite);

// Presents a widget that draws its own content as a picture with this name and description.
void setPicture(QWidget *widget, const QString &name, const QString &description = QString());

// Shows a control's tooltip when the keyboard reaches it, as pointing at it does. Call once.
void installKeyboardToolTips();

} // namespace Accessibility
