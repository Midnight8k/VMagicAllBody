#include "app/Accessibility.h"

#include <QAccessible>
#include <QAccessibleWidget>
#include <QApplication>
#include <QFocusEvent>
#include <QPointer>
#include <QTimer>
#include <QToolTip>
#include <QWidget>

#include <chrono>

namespace {

using namespace std::chrono_literals;
constexpr auto kToolTipDelay = 700ms; // as long as Windows waits when pointing; quick tabbing shows none
constexpr const char *kPictureProperty = "accessiblePicture";

QAccessibleInterface *pictureInterface(const QString &, QObject *object)
{
    auto *widget = qobject_cast<QWidget *>(object);
    if (!widget || !widget->property(kPictureProperty).toBool())
        return nullptr;
    return new QAccessibleWidget(widget, QAccessible::Graphic); // Qt takes ownership
}

class KeyboardToolTips : public QObject
{
public:
    explicit KeyboardToolTips(QObject *parent)
        : QObject(parent)
    {
        m_delay.setSingleShot(true);
        m_delay.setInterval(kToolTipDelay);
        connect(&m_delay, &QTimer::timeout, this, [this] {
            if (m_widget && m_widget->hasFocus() && m_widget->isVisible())
                QToolTip::showText(m_widget->mapToGlobal(QPoint(0, m_widget->height())), m_widget->toolTip(), m_widget);
        });
    }

    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (auto *widget = qobject_cast<QWidget *>(watched); widget && event->type() == QEvent::FocusIn) {
            m_delay.stop();
            const Qt::FocusReason reason = static_cast<QFocusEvent *>(event)->reason();
            if (!widget->toolTip().isEmpty() && (reason == Qt::TabFocusReason || reason == Qt::BacktabFocusReason)) {
                m_widget = widget;
                m_delay.start();
            }
        } else if (event->type() == QEvent::KeyPress && static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape && QToolTip::isVisible()) {
            QToolTip::hideText();
        }
        return QObject::eventFilter(watched, event);
    }

private:
    QTimer m_delay;
    QPointer<QWidget> m_widget;
};

} // namespace

void Accessibility::announce(QObject *source, const QString &message, Urgency urgency)
{
    if (message.isEmpty() || !QAccessible::isActive())
        return;
    QAccessibleAnnouncementEvent event(source, message);
    event.setPoliteness(urgency == Urgency::Assertive ? QAccessible::AnnouncementPoliteness::Assertive
                                                      : QAccessible::AnnouncementPoliteness::Polite);
    QAccessible::updateAccessibility(&event);
}

void Accessibility::setPicture(QWidget *widget, const QString &name, const QString &description)
{
    static const bool installed = [] {
        QAccessible::installFactory(pictureInterface);
        return true;
    }();
    Q_UNUSED(installed)
    widget->setProperty(kPictureProperty, true);
    widget->setAccessibleName(name);
    widget->setAccessibleDescription(description);
}

void Accessibility::installKeyboardToolTips()
{
    static QPointer<KeyboardToolTips> filter;
    if (filter)
        return;
    filter = new KeyboardToolTips(qApp);
    qApp->installEventFilter(filter);
}
