// What extensions that may manage the app can ask of the main window (the "request" message in
// extensions/PROTOCOL.md). Each request does what the user could do with the app's own controls. What the
// user is asked about in the app, such as installing an extension, they are asked about here too.
#include "app/MainWindow.h"

#include "app/AppControl.h"
#include "app/AvatarView.h"
#include "app/AvatarWindow.h"
#include "app/Language.h"
#include "app/SkeletonView.h"
#include "app/Theme.h"
#include "audio/MicrophoneInput.h"
#include "extensions/ExtensionManager.h"
#include "extensions/ExtensionsPage.h"

#include <QBuffer>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QFileInfo>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScreen>
#include <QSettings>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <optional>

namespace {

using Problem = AppControl::Problem;
using Type = AppControl::Type;

constexpr const char *kBadValue = "bad_value";
constexpr float kGateShownActive = 0.5f;  // as in the window
constexpr int kMinPicture = 64;           // pixels, the longer side
constexpr int kMaxPicture = 2048;
constexpr int kUsualPicture = 768;
constexpr int kMinWindowSide = 160;       // of the avatar window
constexpr int kMaxWindowSide = 8192;
constexpr int kMaxPlace = 32768;
constexpr int kMinVisible = 40;           // pixels of the avatar window that stay on a screen
constexpr float kPercent = 100.0f;

// In GatePart order, as in the "pose" message.
constexpr const char *kPartNames[] = {"Torso",     "Head",        "LeftArm",      "RightArm", "LeftHand",
                                      "RightHand", "LeftFingers", "RightFingers", "LeftLeg",  "RightLeg"};
static_assert(std::size(kPartNames) == kGateCount);

// In ExtensionManager::State order.
constexpr const char *kStateNames[] = {"broken",     "notApproved", "off",      "starting",       "running",
                                       "restarting", "stopping",    "stoppedWorking", "didNotStart", "tooMany"};

std::optional<double> number(const QJsonObject &arguments, const char *key, double least, double most)
{
    const QJsonValue value = arguments.value(QLatin1String(key));
    if (value.isUndefined())
        return std::nullopt;
    const double result = value.toDouble(std::nan(""));
    if (!(result >= least && result <= most))
        throw Problem{QStringLiteral("\"%1\" must be a number from %2 to %3").arg(QLatin1String(key)).arg(least).arg(most), kBadValue};
    return result;
}

std::optional<bool> flag(const QJsonObject &arguments, const char *key)
{
    const QJsonValue value = arguments.value(QLatin1String(key));
    if (value.isUndefined())
        return std::nullopt;
    if (!value.isBool())
        throw Problem{QStringLiteral("\"%1\" must be true or false").arg(QLatin1String(key)), kBadValue};
    return value.toBool();
}

// A file on this PC. Merely looking at a network path would send the user's Windows login there.
QString localFile(const QJsonObject &arguments, const char *suffix)
{
    const QString path = QString(arguments.value(QLatin1String("path")).toString()).replace(QLatin1Char('\\'), QLatin1Char('/'));
    const bool hasDrive = path.size() > 3 && path.at(0).isLetter() && path.at(1) == QLatin1Char(':') && path.at(2) == QLatin1Char('/');
    if (!hasDrive || !path.endsWith(QLatin1String(suffix), Qt::CaseInsensitive))
        throw Problem{QStringLiteral("\"path\" must be the full path of a %1 file, such as C:/folder/name%1").arg(QLatin1String(suffix)), kBadValue};
    if (!QFileInfo(path).isFile())
        throw Problem{QStringLiteral("there is no file %1").arg(path)};
    return path;
}

QJsonObject cameraJson(const CameraControl &camera)
{
    const auto tidy = [](float value) { return std::round(static_cast<double>(value) * 100.0) / 100.0; };
    return {{"turn", tidy(camera.yawDeg)}, {"tilt", tidy(camera.pitchDeg)}, {"zoom", tidy(kPercent / camera.zoom)}, {"height", tidy(camera.panY)}};
}

QJsonObject settingJson(const ExtensionSetting &setting, const QJsonValue &value)
{
    static constexpr const char *kTypes[] = {"toggle", "choice", "number", "text", "action"};
    QJsonObject entry{{"key", setting.key}, {"type", kTypes[static_cast<size_t>(setting.type)]}, {"label", setting.label}};
    if (setting.type != ExtensionSetting::Type::Action)
        entry.insert(QLatin1String("value"), value);
    if (setting.type == ExtensionSetting::Type::Number) {
        entry.insert(QLatin1String("min"), setting.minimum);
        entry.insert(QLatin1String("max"), setting.maximum);
    }
    if (setting.type == ExtensionSetting::Type::Choice) {
        QJsonArray options;
        for (const ExtensionSetting::Option &option : setting.options)
            options.append(QJsonObject{{"value", option.value}, {"label", option.label}});
        entry.insert(QLatin1String("options"), options);
    }
    return entry;
}

} // namespace

// ------------------------------------------------------------------ settings

void MainWindow::addWindowSettings()
{
    m_control.add({.key = QStringLiteral("tracking.bodyMode"), .type = Type::Choice,
                   .help = QStringLiteral("fullBody tracks everything the camera sees; seated is for sitting at a desk."),
                   .get = [this] { return QJsonValue(m_seatedButton->isChecked() ? QStringLiteral("seated") : QStringLiteral("fullBody")); },
                   .set = [this](const QJsonValue &value) { setBodyMode(value.toString() == QLatin1String("seated") ? BodyMode::Seated : BodyMode::FullBody); },
                   .choices = [] { return QList<AppControl::Choice>{{QStringLiteral("fullBody"), tr("Full body")}, {QStringLiteral("seated"), tr("Seated")}}; }});
    m_control.add({.key = QStringLiteral("tracking.seatedHands"), .type = Type::Toggle,
                   .help = QStringLiteral("In seated mode: track arms and hands. Off rests them on the lap, for example while typing."),
                   .get = [this] { return QJsonValue(m_seatedHands); },
                   .set = [this](const QJsonValue &value) { setSeatedHands(value.toBool()); }});

    m_control.add({.key = QStringLiteral("avatar.background"), .type = Type::Colour,
                   .help = QStringLiteral("Colour behind the avatar, such as #00b140 for a chroma key. The avatar window shows it only while it is not see-through."),
                   .get = [this] { return QJsonValue(m_avatarView->backgroundColor().name()); },
                   .set = [this](const QJsonValue &value) { setBackground(QColor(value.toString())); }});
    m_control.add({.key = QStringLiteral("avatarWindow.seeThrough"), .type = Type::Toggle,
                   .help = QStringLiteral("The popped-out avatar has no background. Off: it has avatar.background behind it, for a chroma key."),
                   .get = [this] { return QJsonValue(!m_avatarWindow->solidBackdrop()); },
                   .set = [this](const QJsonValue &value) { m_avatarWindow->setSolidBackdrop(!value.toBool()); }});
    m_control.add({.key = QStringLiteral("avatarWindow.alwaysOnTop"), .type = Type::Toggle,
                   .help = QStringLiteral("The popped-out avatar stays in front of other windows."),
                   .get = [this] { return QJsonValue(m_avatarWindow->alwaysOnTop()); },
                   .set = [this](const QJsonValue &value) { m_avatarWindow->setAlwaysOnTop(value.toBool()); }});

    static const QString kStandard = QStringLiteral("standard");
    static const QString kWindows = QStringLiteral("windows");
    m_control.add({.key = QStringLiteral("appearance.theme"), .type = Type::Choice,
                   .help = QStringLiteral("How the app looks. More themes are in the store."),
                   .get = [] {
                       const QString key = Theme::instance().lookPreference();
                       return QJsonValue(key.isEmpty() ? kStandard : key);
                   },
                   .set = [](const QJsonValue &value) {
                       Theme::instance().setLookPreference(value.toString() == kStandard ? QString() : value.toString());
                   },
                   .choices = [] {
                       QList<AppControl::Choice> looks{{kStandard, tr("Standard")}};
                       for (const ThemeLook &look : Theme::instance().looks())
                           looks.append({look.key, look.name});
                       return looks;
                   }});
    static const QList<std::pair<QString, Qt::ColorScheme>> kSchemes{
        {kWindows, Qt::ColorScheme::Unknown}, {QStringLiteral("light"), Qt::ColorScheme::Light}, {QStringLiteral("dark"), Qt::ColorScheme::Dark}};
    m_control.add({.key = QStringLiteral("appearance.lightOrDark"), .type = Type::Choice,
                   .help = QStringLiteral("windows follows the setting of Windows."),
                   .get = [] {
                       for (const auto &[name, scheme] : kSchemes) {
                           if (scheme == Theme::instance().colorSchemePreference())
                               return QJsonValue(name);
                       }
                       return QJsonValue();
                   },
                   .set = [](const QJsonValue &value) {
                       for (const auto &[name, scheme] : kSchemes) {
                           if (name == value.toString())
                               Theme::instance().setColorSchemePreference(scheme);
                       }
                   },
                   .choices = [] {
                       QList<AppControl::Choice> all;
                       for (const auto &[name, scheme] : kSchemes)
                           all.append({name, name});
                       return all;
                   }});
    m_control.add({.key = QStringLiteral("appearance.highContrast"), .type = Type::Toggle,
                   .help = QStringLiteral("Black and white with strong outlines."),
                   .get = [] { return QJsonValue(Theme::instance().highContrastPreference()); },
                   .set = [](const QJsonValue &value) { Theme::instance().setHighContrastPreference(value.toBool()); }});
    m_control.add({.key = QStringLiteral("appearance.font"), .type = Type::Text,
                   .help = QStringLiteral("Name of an installed font, or empty for the font of the theme or of Windows."),
                   .get = [] { return QJsonValue(Theme::instance().fontPreference()); },
                   .set = [](const QJsonValue &value) {
                       if (const QString family = value.toString(); family.isEmpty() || QFontDatabase::hasFamily(family))
                           Theme::instance().setFontPreference(family);
                       else
                           throw Problem{QStringLiteral("the font \"%1\" is not installed").arg(family.left(100))};
                   }});
    m_control.add({.key = QStringLiteral("appearance.textSize"), .type = Type::Choice,
                   .help = QStringLiteral("In per cent. windows follows the setting of Windows."),
                   .get = [] {
                       const int size = Theme::instance().textSizePreference();
                       return QJsonValue(size == 0 ? kWindows : QString::number(size));
                   },
                   .set = [](const QJsonValue &value) { Theme::instance().setTextSizePreference(value.toString().toInt()); }, // 0 for "windows"
                   .choices = [] {
                       QList<AppControl::Choice> sizes{{kWindows, kWindows}};
                       for (int size : Theme::kTextSizes)
                           sizes.append({QString::number(size), QStringLiteral("%1%").arg(size)});
                       return sizes;
                   }});
    m_control.add({.key = QStringLiteral("appearance.language"), .type = Type::Choice,
                   .help = QStringLiteral("Language of the app. A change shows after the app is started again. windows follows the setting of Windows."),
                   .get = [] {
                       const QString saved = savedUiLanguage();
                       return QJsonValue(saved.isEmpty() ? kWindows : saved);
                   },
                   .set = [](const QJsonValue &value) { saveUiLanguage(value.toString() == kWindows ? QString() : value.toString()); },
                   .choices = [] {
                       QList<AppControl::Choice> languages{{kWindows, kWindows}};
                       for (const UiLanguage &language : uiLanguages())
                           languages.append({QString::fromLatin1(language.code), QString::fromUtf8(language.nativeName)});
                       return languages;
                   }});
}

// ------------------------------------------------------------------ requests

QJsonObject MainWindow::carryOut(const QString &id, const QString &name, const QJsonObject &arguments)
{
    if (name == QLatin1String("getStatus"))
        return statusForExtensions();
    if (name == QLatin1String("getSettings"))
        return {{"settings", m_control.describe()}};
    if (name == QLatin1String("setSettings")) {
        const QJsonValue values = arguments.value(QLatin1String("values"));
        if (!values.isObject())
            throw Problem{QStringLiteral("\"values\" must be an object of values by setting"), kBadValue};
        return {{"values", m_control.change(values.toObject())}};
    }
    if (name == QLatin1String("setCamera")) {
        const std::optional<bool> on = flag(arguments, "on");
        if (!on)
            throw Problem{QStringLiteral("\"on\" is missing"), kBadValue};
        if (*on && m_cameraCombo->count() == 0)
            throw Problem{QStringLiteral("no camera is connected")};
        if (!*on)
            stopCamera();
        else if (m_cameraState == CameraState::Stopped)
            startCamera();
        return statusForExtensions();
    }
    if (name == QLatin1String("calibrate")) {
        const bool face = m_solver.calibrate();
        return {{"face", face}};
    }
    if (name == QLatin1String("openAvatar"))
        return openAvatarFor(arguments);
    if (name == QLatin1String("setAvatarWindow"))
        return arrangeAvatarWindow(arguments);
    if (name == QLatin1String("setView"))
        return turnView(arguments);
    if (name == QLatin1String("getPicture"))
        return takePicture(arguments);
    if (name == QLatin1String("getExtensions"))
        return extensionsForExtensions();
    if (name == QLatin1String("setExtension"))
        return changeExtension(id, arguments);
    if (name == QLatin1String("showWindow")) {
        openWindowFor(arguments);
        return {};
    }
    if (name == QLatin1String("reset")) {
        resetFor(arguments);
        return {};
    }
    throw Problem{QStringLiteral("unknown request \"%1\"").arg(name.left(40)), kBadValue};
}

QJsonObject MainWindow::statusForExtensions() const
{
    QJsonObject parts;
    for (int i = 0; i < kGateCount; ++i)
        parts.insert(QLatin1String(kPartNames[i]), m_solver.gateWeight(static_cast<GatePart>(i)) > kGateShownActive);
    QJsonArray problems;
    for (const QString &error : m_errors) {
        if (!error.isEmpty())
            problems.append(error);
    }
    const bool running = m_cameraState == CameraState::Running;
    const bool loaded = m_avatarView->hasAvatar() || m_avatarWindow->hasAvatar();
    QJsonObject avatar{{"loaded", loaded}};
    if (loaded) {
        avatar.insert(QLatin1String("path"), m_avatarLabel->toolTip());
        avatar.insert(QLatin1String("description"), m_avatarLabel->text());
        avatar.insert(QLatin1String("eyebrows"), m_browLabel->text());
        avatar.insert(QLatin1String("moods"), m_moodLabel->text());
    }
    const QRect window = m_avatarWindow->geometry();
    const VoiceState &voice = m_mic->voice();
    return {
        {"app", QCoreApplication::applicationVersion()},
        {"camera", QJsonObject{{"state", running ? "running" : m_cameraState == CameraState::Starting ? "starting" : "stopped"},
                               {"device", m_cameraCombo->currentText()}}},
        {"tracking", QJsonObject{{"bodyMode", m_seatedButton->isChecked() ? "seated" : "fullBody"},
                                 {"modelsReady", m_modelsReady},
                                 {"runsOn", m_deviceText},
                                 {"framesPerSecond", running ? std::round(m_trackingFps) : 0.0f},
                                 {"parts", parts}}},
        {"avatar", avatar},
        {"avatarWindow", QJsonObject{{"shown", avatarPoppedOut()}, {"x", window.x()}, {"y", window.y()}, {"width", window.width()}, {"height", window.height()}}},
        {"view", cameraJson(avatarPoppedOut() ? m_avatarWindow->camera() : m_avatarView->camera())},
        {"microphone", QJsonObject{{"on", m_mic->isRunning()}, {"speaking", m_mic->isRunning() && voice.speaking}, {"vowels", m_micVowelsLabel->text()}}},
        {"vmc", QJsonObject{{"on", m_vmcCheck->isChecked()}, {"host", m_vmcHostEdit->text()}, {"port", m_vmcPortSpin->value()}}},
        {"problems", problems},
    };
}

QJsonObject MainWindow::openAvatarFor(const QJsonObject &arguments)
{
    if (!openAvatar(localFile(arguments, ".vrm"), RememberAvatar::Yes))
        throw Problem{m_errors[static_cast<size_t>(ErrorSource::Avatar)]};
    return statusForExtensions().value(QLatin1String("avatar")).toObject();
}

QJsonObject MainWindow::arrangeAvatarWindow(const QJsonObject &arguments)
{
    const std::optional<bool> show = flag(arguments, "show");
    const auto x = number(arguments, "x", -kMaxPlace, kMaxPlace);
    const auto y = number(arguments, "y", -kMaxPlace, kMaxPlace);
    const auto width = number(arguments, "width", kMinWindowSide, kMaxWindowSide);
    const auto height = number(arguments, "height", kMinWindowSide, kMaxWindowSide);
    if (show.value_or(false) && !avatarPoppedOut() && !m_avatarView->hasAvatar())
        throw Problem{QStringLiteral("no avatar is open")};
    const QRect now = m_avatarWindow->geometry();
    const auto whole = [](const std::optional<double> &value, int otherwise) { return value ? static_cast<int>(std::lround(*value)) : otherwise; };
    const QRect wanted(whole(x, now.x()), whole(y, now.y()), whole(width, now.width()), whole(height, now.height()));
    if (wanted != now) {
        const QList<QScreen *> screens = QGuiApplication::screens();
        const bool reachable = std::ranges::any_of(screens, [&](const QScreen *screen) {
            const QRect seen = screen->availableGeometry() & wanted;
            return seen.width() >= kMinVisible && seen.height() >= kMinVisible;
        });
        if (!reachable)
            throw Problem{QStringLiteral("the avatar window would be outside every screen"), kBadValue};
        m_avatarWindow->setGeometry(wanted);
    }
    if (show)
        *show ? popOutAvatar() : bringAvatarBack();
    return statusForExtensions().value(QLatin1String("avatarWindow")).toObject();
}

QJsonObject MainWindow::turnView(const QJsonObject &arguments)
{
    if (!m_avatarView->hasAvatar() && !m_avatarWindow->hasAvatar())
        throw Problem{QStringLiteral("no avatar is open")};
    CameraControl camera = avatarPoppedOut() ? m_avatarWindow->camera() : m_avatarView->camera();
    if (const auto turn = number(arguments, "turn", -360, 360))
        camera.yawDeg = static_cast<float>(*turn);
    if (const auto tilt = number(arguments, "tilt", -80, 80))
        camera.pitchDeg = static_cast<float>(*tilt);
    if (const auto zoom = number(arguments, "zoom", 25, 600)) // per cent; the camera keeps the distance instead
        camera.zoom = kPercent / static_cast<float>(*zoom);
    if (const auto height = number(arguments, "height", -2, 2))
        camera.panY = static_cast<float>(*height);
    if (avatarPoppedOut())
        m_avatarWindow->setCamera(camera);
    else
        m_avatarView->setCamera(camera);
    return cameraJson(avatarPoppedOut() ? m_avatarWindow->camera() : m_avatarView->camera());
}

QJsonObject MainWindow::takePicture(const QJsonObject &arguments)
{
    const int size = static_cast<int>(number(arguments, "size", kMinPicture, kMaxPicture).value_or(kUsualPicture));
    // Only the avatar or the skeleton: never the camera's picture.
    QImage picture;
    if (m_showSkeletonCheck->isChecked())
        picture = m_skeletonView->grab().toImage();
    else if (avatarPoppedOut())
        picture = m_avatarWindow->picture();
    else if (m_avatarView->hasAvatar())
        picture = m_avatarView->grabFramebuffer();
    else
        picture = m_skeletonView->grab().toImage();
    if (picture.isNull())
        throw Problem{QStringLiteral("there is no picture yet; try again in a moment")};
    picture.setDevicePixelRatio(1.0);
    if (std::max(picture.width(), picture.height()) > size)
        picture = picture.scaled(size, size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    if (!picture.save(&buffer, "PNG"))
        throw Problem{QStringLiteral("the picture could not be saved")};
    return {{"png", QString::fromLatin1(png.toBase64())}, {"width", picture.width()}, {"height", picture.height()}};
}

QJsonObject MainWindow::extensionsForExtensions() const
{
    QJsonArray list;
    for (const QString &id : m_extensionManager->ids()) {
        const ExtensionManager::Info &info = *m_extensionManager->find(id);
        QJsonArray settings;
        for (const ExtensionSetting &setting : info.manifest.settings)
            settings.append(settingJson(setting, info.settings.value(setting.key)));
        QJsonArray themes;
        for (const ThemeLook &look : info.themes)
            themes.append(look.name);
        QJsonObject entry{{"id", id},
                          {"name", info.manifest.name},
                          {"version", info.manifest.version.toString()},
                          {"author", info.manifest.author},
                          {"description", info.manifest.description},
                          {"on", info.isOn()},
                          {"state", kStateNames[static_cast<size_t>(info.state)]},
                          {"settings", settings}};
        if (!info.themes.isEmpty())
            entry.insert(QLatin1String("themes"), themes);
        if (!info.report.isEmpty())
            entry.insert(QLatin1String("report"), info.report);
        if (!info.problem.isEmpty())
            entry.insert(QLatin1String("problem"), info.problem);
        list.append(entry);
    }
    return {{"extensions", list}};
}

QJsonObject MainWindow::changeExtension(const QString &asking, const QJsonObject &arguments)
{
    const QString id = arguments.value(QLatin1String("id")).toString();
    const ExtensionManager::Info *info = m_extensionManager->find(id);
    if (!info)
        throw Problem{QStringLiteral("there is no extension \"%1\"").arg(id.left(64)), kBadValue};
    if (id == asking) // it would cut itself off, or answer itself in the user's name
        throw Problem{QStringLiteral("an extension cannot change itself; the user can, on the Extensions page")};
    if (info->state == ExtensionManager::State::Broken || info->state == ExtensionManager::State::NotApproved)
        throw Problem{QStringLiteral("\"%1\" cannot be used: the user has to allow or replace it on the Extensions page").arg(id)};

    // Everything is checked before anything is changed.
    const std::optional<bool> on = flag(arguments, "on");
    if (on && !info->manifest.hasProgram())
        throw Problem{QStringLiteral("\"%1\" has only themes, which are always there").arg(id), kBadValue};
    const auto settingOf = [&](const QString &key) {
        const auto it = std::ranges::find_if(info->manifest.settings, [&](const ExtensionSetting &s) { return s.key == key; });
        return it == info->manifest.settings.end() ? nullptr : &*it;
    };
    const QJsonValue given = arguments.value(QLatin1String("settings"));
    if (!given.isUndefined() && !given.isObject())
        throw Problem{QStringLiteral("\"settings\" must be an object of values by key"), kBadValue};
    const QJsonObject values = given.toObject();
    for (auto it = values.begin(); it != values.end(); ++it) {
        const ExtensionSetting *setting = settingOf(it.key());
        if (!setting || !setting->accepts(it.value()))
            throw Problem{QStringLiteral("\"%1\" has no setting \"%2\" with this value").arg(id, it.key().left(64)), kBadValue};
    }
    const QString press = arguments.value(QLatin1String("press")).toString();
    if (!press.isEmpty()) {
        const ExtensionSetting *button = settingOf(press);
        if (!button || button->type != ExtensionSetting::Type::Action)
            throw Problem{QStringLiteral("\"%1\" has no button \"%2\"").arg(id, press.left(64)), kBadValue};
        if (!info->connected)
            throw Problem{QStringLiteral("\"%1\" is not running").arg(id)};
    }
    const QString move = arguments.value(QLatin1String("move")).toString();
    if (!move.isEmpty() && move != QLatin1String("up") && move != QLatin1String("down"))
        throw Problem{QStringLiteral("\"move\" must be \"up\" or \"down\""), kBadValue};

    for (auto it = values.begin(); it != values.end(); ++it)
        m_extensionManager->setSetting(id, it.key(), it.value());
    if (!press.isEmpty())
        m_extensionManager->pressAction(id, press);
    if (on)
        m_extensionManager->setOn(id, *on);
    if (!move.isEmpty())
        m_extensionManager->move(id, move == QLatin1String("up") ? ExtensionManager::Direction::Up : ExtensionManager::Direction::Down);
    if (!values.isEmpty())
        m_extensionsPage->refresh();
    return extensionsForExtensions();
}

void MainWindow::openWindowFor(const QJsonObject &arguments)
{
    const QString name = arguments.value(QLatin1String("name")).toString();
    std::function<void()> open;
    if (name == QLatin1String("main"))
        open = [] {};
    else if (name == QLatin1String("appearance"))
        open = [this] { showAppearance(); };
    else if (name == QLatin1String("store"))
        open = [this] { showStore(); };
    else if (name == QLatin1String("vowelCalibration")) {
        if (!m_mic->isRunning())
            throw Problem{QStringLiteral("the microphone is off: turn on voice.lipSync first")};
        open = [this] { calibrateVowels(); };
    } else if (name == QLatin1String("installExtension")) {
        open = [this, path = localFile(arguments, ".vmabext")] { installExtension(path); };
    } else {
        throw Problem{QStringLiteral("\"name\" must be main, appearance, store, vowelCalibration or installExtension"), kBadValue};
    }
    // Later: some of them wait for the user, and the answer to the extension must not.
    QTimer::singleShot(0, this, [this, open = std::move(open)] {
        bringToFront();
        open();
    });
}

void MainWindow::resetFor(const QJsonObject &arguments)
{
    const QString what = arguments.value(QLatin1String("what")).toString();
    if (what == QLatin1String("view")) {
        m_avatarView->resetCamera();
        m_avatarWindow->setCamera({});
    } else if (what == QLatin1String("appearance")) {
        Theme::instance().resetPreferences();
    } else if (what == QLatin1String("vowels")) {
        setPersonalVowels(std::nullopt);
    } else {
        throw Problem{QStringLiteral("\"what\" must be view, appearance or vowels"), kBadValue};
    }
}
