#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QString>
#include <QStringList>

#include <functional>
#include <vector>

class QAbstractButton;
class QComboBox;
class QSlider;
class QSpinBox;
class QWidget;

// The app's settings by name, for extensions that may manage the app (the "getSettings" and "setSettings"
// requests in PROTOCOL.md). A setting is changed through its own control in the window, so that it is saved,
// put to use and shown exactly as if the user had changed it.
class AppControl
{
public:
    // Why something was not done (in English) and its code in the extension protocol.
    struct Problem
    {
        QString text;
        const char *code = "failed";
    };
    struct Choice { QString value; QString label; };
    enum class Type { Toggle, Number, Choice, Text, Colour, };
    struct Setting
    {
        QString key;
        Type type = Type::Toggle;
        QString help;                          // in English
        std::function<QJsonValue()> get;
        std::function<void(const QJsonValue &)> set; // only called with a value that fits; may throw Problem
        std::function<QList<Choice>()> choices = {}; // of a Choice, as they are now
        int minimum = 0;                       // of a Number
        int maximum = 0;
        const QWidget *control = nullptr;      // for its name in the window and whether it can be used; may be null
    };

    void add(const char *key, QAbstractButton *toggle, const char *help);
    void add(const char *key, QSlider *slider, const char *help);
    void add(const char *key, QSpinBox *number, const char *help);
    // `values` names the entries in their order. Without it their texts are used, for lists of devices.
    void add(const char *key, QComboBox *choice, const char *help, const QStringList &values = {});
    void add(Setting setting) { m_settings.push_back(std::move(setting)); }

    // Every setting with its value and what it can be.
    QJsonArray describe() const;
    // Changes these settings, in the order they were added. Throws Problem before anything is changed if a
    // name or a value is wrong. Returns the values they have afterwards.
    QJsonObject change(const QJsonObject &values);

private:
    static void check(const Setting &setting, const QJsonValue &value);

    std::vector<Setting> m_settings;
};
