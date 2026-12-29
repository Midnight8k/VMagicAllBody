#include "app/AppControl.h"

#include <QAbstractButton>
#include <QAccessible>
#include <QColor>
#include <QComboBox>
#include <QSlider>
#include <QSpinBox>

#include <algorithm>
#include <cmath>
#include <utility>

namespace {

constexpr qsizetype kMaxText = 500;
constexpr qsizetype kMaxQuoted = 60; // of a wrong value, repeated in the answer
constexpr const char *kBadValue = "bad_value";

const char *typeName(AppControl::Type type)
{
    switch (type) {
    case AppControl::Type::Toggle: return "toggle";
    case AppControl::Type::Number: return "number";
    case AppControl::Type::Choice: return "choice";
    case AppControl::Type::Text: return "text";
    case AppControl::Type::Colour: return "colour";
    }
    return "";
}

// As a screen reader names it, which includes the label beside it.
QString nameOf(const QWidget *control)
{
    QAccessibleInterface *accessible = control ? QAccessible::queryAccessibleInterface(const_cast<QWidget *>(control)) : nullptr;
    return accessible ? accessible->text(QAccessible::Name) : QString();
}

// Two devices may have the same name: the second one is then "Name (2)".
QList<AppControl::Choice> entriesOf(const QComboBox *box, const QStringList &values)
{
    QList<AppControl::Choice> entries;
    for (int i = 0; i < box->count(); ++i) {
        const QString text = box->itemText(i);
        QString value = values.value(i, text);
        const auto taken = [&] { return std::ranges::any_of(entries, [&](const AppControl::Choice &c) { return c.value == value; }); };
        for (int n = 2; taken(); ++n)
            value = QStringLiteral("%1 (%2)").arg(text).arg(n);
        entries.append({value, text});
    }
    return entries;
}

} // namespace

void AppControl::add(const char *key, QAbstractButton *toggle, const char *help)
{
    add({.key = QLatin1String(key), .type = Type::Toggle, .help = QLatin1String(help),
         .get = [toggle] { return QJsonValue(toggle->isChecked()); },
         .set = [toggle](const QJsonValue &value) { toggle->setChecked(value.toBool()); },
         .control = toggle});
}

void AppControl::add(const char *key, QSlider *slider, const char *help)
{
    add({.key = QLatin1String(key), .type = Type::Number, .help = QLatin1String(help),
         .get = [slider] { return QJsonValue(slider->value()); },
         .set = [slider](const QJsonValue &value) { slider->setValue(value.toInt()); },
         .minimum = slider->minimum(), .maximum = slider->maximum(), .control = slider});
}

void AppControl::add(const char *key, QSpinBox *number, const char *help)
{
    add({.key = QLatin1String(key), .type = Type::Number, .help = QLatin1String(help),
         .get = [number] { return QJsonValue(number->value()); },
         .set = [number](const QJsonValue &value) { number->setValue(value.toInt()); },
         .minimum = number->minimum(), .maximum = number->maximum(), .control = number});
}

void AppControl::add(const char *key, QComboBox *choice, const char *help, const QStringList &values)
{
    const auto entries = [choice, values] { return entriesOf(choice, values); };
    add({.key = QLatin1String(key), .type = Type::Choice, .help = QLatin1String(help),
         .get = [choice, entries] {
             return choice->currentIndex() < 0 ? QJsonValue() : QJsonValue(entries().at(choice->currentIndex()).value);
         },
         .set = [choice, entries](const QJsonValue &value) {
             const QList<Choice> all = entries();
             const auto it = std::ranges::find_if(all, [&](const Choice &c) { return c.value == value.toString(); });
             choice->setCurrentIndex(static_cast<int>(it - all.begin()));
         },
         .choices = entries, .control = choice});
}

QJsonArray AppControl::describe() const
{
    QJsonArray list;
    for (const Setting &setting : m_settings) {
        QJsonObject entry{{"key", setting.key}, {"type", typeName(setting.type)}, {"value", setting.get()}, {"help", setting.help}};
        if (const QString name = nameOf(setting.control); !name.isEmpty())
            entry.insert(QLatin1String("label"), name);
        if (setting.type == Type::Number) {
            entry.insert(QLatin1String("min"), setting.minimum);
            entry.insert(QLatin1String("max"), setting.maximum);
        }
        if (setting.choices) {
            QJsonArray options;
            for (const Choice &choice : setting.choices())
                options.append(QJsonObject{{"value", choice.value}, {"label", choice.label}});
            entry.insert(QLatin1String("options"), options);
        }
        entry.insert(QLatin1String("enabled"), !setting.control || setting.control->isEnabled());
        list.append(entry);
    }
    return list;
}

void AppControl::check(const Setting &setting, const QJsonValue &value)
{
    const auto refuse = [&](const QString &need) { throw Problem{QStringLiteral("\"%1\" must be %2").arg(setting.key, need), kBadValue}; };
    switch (setting.type) {
    case Type::Toggle:
        if (!value.isBool())
            refuse(QStringLiteral("true or false"));
        break;
    case Type::Number: {
        const double number = value.toDouble(std::nan(""));
        if (!(number >= setting.minimum && number <= setting.maximum) || number != std::floor(number))
            refuse(QStringLiteral("a whole number from %1 to %2").arg(setting.minimum).arg(setting.maximum));
        break;
    }
    case Type::Choice: {
        QStringList possible;
        for (const Choice &choice : setting.choices())
            possible.append(choice.value);
        if (!value.isString() || !possible.contains(value.toString()))
            refuse(QStringLiteral("one of: %1").arg(possible.isEmpty() ? QStringLiteral("(nothing to choose from)") : possible.join(QLatin1String(", "))));
        break;
    }
    case Type::Text:
        if (!value.isString() || value.toString().size() > kMaxText)
            refuse(QStringLiteral("a text of up to %1 characters").arg(kMaxText));
        break;
    case Type::Colour:
        if (!value.toString().startsWith(QLatin1Char('#')) || !QColor::isValidColorName(value.toString()))
            refuse(QStringLiteral("a colour such as #00b140"));
        break;
    }
    if (setting.control && !setting.control->isEnabled())
        throw Problem{QStringLiteral("\"%1\" cannot be changed at the moment. %2").arg(setting.key, setting.help)};
}

QJsonObject AppControl::change(const QJsonObject &values)
{
    for (auto it = values.begin(); it != values.end(); ++it) {
        const auto setting = std::ranges::find_if(m_settings, [&](const Setting &s) { return s.key == it.key(); });
        if (setting == m_settings.end())
            throw Problem{QStringLiteral("there is no setting \"%1\"").arg(it.key().left(kMaxQuoted)), kBadValue};
        check(*setting, it.value());
    }
    for (const Setting &setting : m_settings) {
        if (const QJsonValue value = values.value(setting.key); !value.isUndefined() && value != setting.get())
            setting.set(value);
    }
    QJsonObject now; // read back: a choice may have been refused further down, or changed another one
    for (const Setting &setting : m_settings) {
        if (values.contains(setting.key))
            now.insert(setting.key, setting.get());
    }
    return now;
}
