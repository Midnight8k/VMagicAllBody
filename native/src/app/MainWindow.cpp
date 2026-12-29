#include "app/MainWindow.h"

#include "app/Accessibility.h"
#include "app/AppearanceDialog.h"
#include "app/AvatarView.h"
#include "app/AvatarWindow.h"
#include "app/Backdrop.h"
#include "app/VowelCalibrationDialog.h"
#include "audio/MicrophoneInput.h"
#include "avatar/VrmAvatar.h"
#include "app/CameraPreview.h"
#include "app/Diagnostics.h"
#include "app/DropDown.h"
#include "app/FlowLayout.h"
#include "app/Language.h"
#include "app/LookIcon.h"
#include "app/RemoteControl.h"
#include "app/SkeletonView.h"
#include "app/Theme.h"
#include "app/ToggleSwitch.h"
#include "app/TrackingWorker.h"
#include "extensions/ExtensionServer.h"
#include "extensions/ExtensionManager.h"
#include "extensions/ExtensionsPage.h"
#include "extensions/StoreDialog.h"
#include "output/VmcSender.h"

#include <QMenu>
#include <QMessageBox>
#include <QProcess>
#include <QTimer>
#include <functional>
#include <memory>
#include <QBoxLayout>
#include <QResizeEvent>
#include <QAbstractItemView>
#include <QActionGroup>
#include <QApplication>
#include <QAudioDevice>
#include <QButtonGroup>
#include <QCamera>
#include <QCameraDevice>
#include <QCheckBox>
#include <QCloseEvent>
#include <QColorDialog>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QMimeData>
#include <QStackedWidget>
#include <QUrl>
#include <QFormLayout>
#include <QFrame>
#include <QStyle>
#include <QTabBar>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPermissions>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QShortcut>
#include <QSettings>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QStatusBar>
#include <QStringList>
#include <QVBoxLayout>
#include <QVideoSink>

#include <chrono>
#include <cmath>
#include <limits>

namespace {

using namespace std::chrono_literals;
constexpr auto kTickInterval = 16ms;
constexpr std::chrono::nanoseconds kStatusInterval = 250ms;
constexpr std::chrono::nanoseconds kTrackingStale = 500ms; // no frame for this long -> treat as lost
constexpr int kPreferredWidth = 1280;
constexpr int kPreferredHeight = 720;
constexpr float kPreferredFps = 30.0f;

const char *const kGateNames[kGateCount] = {
    QT_TRANSLATE_NOOP("MainWindow", "Torso"),     QT_TRANSLATE_NOOP("MainWindow", "Head"),
    QT_TRANSLATE_NOOP("MainWindow", "L arm"),     QT_TRANSLATE_NOOP("MainWindow", "R arm"),
    QT_TRANSLATE_NOOP("MainWindow", "L hand"),    QT_TRANSLATE_NOOP("MainWindow", "R hand"),
    QT_TRANSLATE_NOOP("MainWindow", "L fingers"), QT_TRANSLATE_NOOP("MainWindow", "R fingers"),
    QT_TRANSLATE_NOOP("MainWindow", "L leg"),     QT_TRANSLATE_NOOP("MainWindow", "R leg")};
constexpr float kGateShownActive = 0.5f; // a chip reads "tracking" above this gate weight
// Upside-down detection: shoulders below hips (with good visibility) this many frames in a row.
constexpr int kUpsideDownFramesToFlip = 15;
constexpr int kUprightFramesToStopChecking = 30;
constexpr float kOrientationVisibility = 0.7f;

const QString kLastAvatarKey = QStringLiteral("avatar/lastPath");
const QString kBackgroundKey = QStringLiteral("avatar/background");
const QString kBodyModeKey = QStringLiteral("tracking/seated");
const QString kSeatedHandsKey = QStringLiteral("tracking/seatedHands");
const QString kMicEnabledKey = QStringLiteral("microphone/enabled");
const QString kMicDeviceKey = QStringLiteral("microphone/device");
const QString kMicSensitivityKey = QStringLiteral("microphone/sensitivity");
const QString kMicVowelsKey = QStringLiteral("microphone/vowels");       // calibrated envelopes, flattened
const QString kMicVowelsGridKey = QStringLiteral("microphone/vowelGrid"); // envelope size they were saved with
// Level meter: -60 dBFS (empty) .. 0 dBFS (full).
constexpr float kMeterFloorDb = -60.0f;
constexpr int kDefaultMicSensitivity = 50;

QString imageCorrectionKey(const QByteArray &cameraId)
{
    return QStringLiteral("camera/%1/imageCorrection").arg(QString::fromLatin1(cameraId.toHex()));
}
constexpr int kInfoMessageMs = 8000; // long enough to read the longest one without hurry
constexpr int kRemoteRetries = 10;
constexpr int kRemoteRetryMs = 500;
const QString kExtensionSuffix = QStringLiteral(".vmabext");
const QString kSettingsPageKey = QStringLiteral("ui/settingsPage");

// Idle animation switches (Avatar page): settings key, option, label, tooltip, default.
struct IdleToggle
{
    const char *key;
    bool IdleOptions::*field;
    const char *text;
    const char *tip;
    bool fallback;
};
const IdleToggle kIdleToggles[] = {
    {"idle/autoBlink", &IdleOptions::autoBlink, QT_TRANSLATE_NOOP("MainWindow", "Auto-blink when not tracked"),
     QT_TRANSLATE_NOOP("MainWindow", "Blink every 3-12 s (sometimes twice) while the camera does not see your face."), true},
    {"idle/autoBlinkWhileTracked", &IdleOptions::autoBlinkWhileTracked, QT_TRANSLATE_NOOP("MainWindow", "Auto-blink while tracked too"),
     QT_TRANSLATE_NOOP("MainWindow", "Also blink automatically while your face is tracked. Your real blinks still come through."), false},
    {"idle/reactiveBlinks", &IdleOptions::reactiveBlinks, QT_TRANSLATE_NOOP("MainWindow", "Blink on head turns and speech"),
     QT_TRANSLATE_NOOP("MainWindow", "Extra automatic blinks when the head turns quickly or you start talking, as people do."), true},
    {"idle/eyeMotion", &IdleOptions::eyeMotion, QT_TRANSLATE_NOOP("MainWindow", "Small eye movements"),
     QT_TRANSLATE_NOOP("MainWindow", "The eyes glance around a little every 0.4-2 s, and look down slightly when closed."), true},
    {"idle/lookAtViewer", &IdleOptions::lookAtViewer, QT_TRANSLATE_NOOP("MainWindow", "Eye contact with the viewer"),
     QT_TRANSLATE_NOOP("MainWindow", "The eyes keep looking at the camera when the head turns (up to 25 degrees)."), true},
    {"idle/idleHead", &IdleOptions::idleHead, QT_TRANSLATE_NOOP("MainWindow", "Head drift when not tracked"),
     QT_TRANSLATE_NOOP("MainWindow", "Gentle head movement while the camera does not see your face; the eyes lead the head."), true},
    {"idle/breathing", &IdleOptions::breathing, QT_TRANSLATE_NOOP("MainWindow", "Breathing"),
     QT_TRANSLATE_NOOP("MainWindow", "A slow breathing motion of chest and shoulders (about one degree)."), true},
};

// Layout rhythm (4 px grid).
constexpr int kOuterMargin = 12;
constexpr int kGap = 12;
constexpr int kCardPadding = 12;
constexpr int kFieldSpacing = 4;   // label to its control
constexpr int kSectionSpacing = 16;
// At 100 % text size; the panel gets wider with the text, up to a share of the window.
constexpr int kSettingsMinWidth = 340;
constexpr int kSettingsDefaultWidth = 400;
constexpr double kSettingsMinWidthMaxScale = 1.4;
constexpr double kSettingsMaxShare = 0.55;
constexpr int kViewportDefaultWidth = 880;
constexpr int kChipRows = 2;
constexpr double kMaxScaleSideBySide = 1.25; // text size up to which the status fits beside the chips
constexpr int kViewportBorder = 3; // the widest focus ring
constexpr int kViewportInkBorder = 7;
constexpr int kWindowWidth = 1320;
constexpr int kWindowHeight = 860;

QFrame *makeCard(const char *role = "card")
{
    auto *card = new QFrame;
    card->setProperty("role", QString::fromLatin1(role));
    return card;
}

QLabel *makeLabel(const QString &text, const char *role)
{
    auto *label = new QLabel(text);
    label->setProperty("role", QString::fromLatin1(role));
    return label;
}

// Caption at one end of a slider ("Subtle" ... "Strong"): wraps instead of widening the page when a
// translation is long.
QLabel *sliderEnd(const QString &text, Qt::Alignment alignment)
{
    QLabel *label = makeLabel(text, "caption");
    label->setWordWrap(true);
    label->setAlignment(alignment | Qt::AlignTop);
    return label;
}

// A row of buttons that stacks them when the page is too narrow for one row (long translations), so the
// page never gets wider than its panel.
class ButtonRow : public QWidget
{
public:
    explicit ButtonRow(std::initializer_list<QWidget *> buttons)
        : m_layout(new QBoxLayout(QBoxLayout::LeftToRight, this))
    {
        m_layout->setContentsMargins(0, 0, 0, 0);
        for (QWidget *b : buttons) {
            m_layout->addWidget(b, 0, Qt::AlignLeft);
            m_buttons.append(b);
        }
        m_layout->addStretch(1);
    }
    QSize minimumSizeHint() const override
    {
        int widest = 0;
        for (const QWidget *b : m_buttons)
            widest = std::max(widest, b->sizeHint().width());
        return {widest, m_layout->minimumSize().height()};
    }

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        arrange();
        QWidget::resizeEvent(event);
    }
    bool event(QEvent *event) override
    {
        if (event->type() == QEvent::LayoutRequest) // a button got wider: another font or text
            arrange();
        return QWidget::event(event);
    }

private:
    void arrange()
    {
        int row = m_layout->spacing() * static_cast<int>(std::max<qsizetype>(0, m_buttons.size() - 1));
        for (const QWidget *b : std::as_const(m_buttons))
            row += b->sizeHint().width();
        const auto direction = width() >= row ? QBoxLayout::LeftToRight : QBoxLayout::TopToBottom;
        if (m_layout->direction() != direction) {
            m_layout->setDirection(direction);
            updateGeometry();
        }
    }

    QBoxLayout *m_layout;
    QList<QWidget *> m_buttons;
};

// Keeps a widget as high as its wrapped content needs. Box layouts would rather cut off the last row than
// make the window higher; here the avatar view gives way first.
class KeepWholeHeight : public QObject
{
public:
    explicit KeepWholeHeight(QWidget *widget)
        : QObject(widget)
    {
        widget->installEventFilter(this);
    }
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() == QEvent::Resize || event->type() == QEvent::LayoutRequest) {
            auto *widget = static_cast<QWidget *>(watched);
            widget->setMinimumHeight(std::max(0, widget->heightForWidth(widget->width())));
        }
        return QObject::eventFilter(watched, event);
    }
};

// One half of the Full body / Seated switch. The chosen half is bold, which a style sheet does not take into
// account for the size of the button.
class SegmentButton : public QPushButton
{
public:
    using QPushButton::QPushButton;
    QSize sizeHint() const override
    {
        QFont bold = font();
        bold.setWeight(QFont::DemiBold);
        const int extra = QFontMetrics(bold).horizontalAdvance(text()) - fontMetrics().horizontalAdvance(text());
        // Not as min-width in the style sheet: that would replace minimumSizeHint(), and long names were cut off.
        constexpr int kMinWidth = 120;
        return (QPushButton::sizeHint() + QSize(std::max(0, extra), 0)).expandedTo({kMinWidth, 0});
    }
    QSize minimumSizeHint() const override { return sizeHint(); }
};

// Long entries (device names) are elided in the closed drop-down instead of widening the whole page;
// the open list is made wide enough to show them in full.
void fitPopupWidth(QComboBox *combo)
{
    constexpr int kMinimumCharacters = 12;
    constexpr int kPopupPadding = 48; // item padding + scroll bar
    combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    combo->setMinimumContentsLength(kMinimumCharacters);
    combo->view()->setMinimumWidth(combo->view()->sizeHintForColumn(0) + kPopupPadding);
}

// Re-applies the style sheet after a dynamic property used by a selector changed.
void repolish(QWidget *w)
{
    w->style()->unpolish(w);
    w->style()->polish(w);
    w->update();
}

// A labelled field: the label sits above its control (room for longer translations), linked as buddy.
void addField(QVBoxLayout *layout, const QString &label, QWidget *field)
{
    auto *box = new QVBoxLayout;
    box->setSpacing(kFieldSpacing);
    QLabel *l = makeLabel(label, "secondary");
    l->setWordWrap(true);
    l->setBuddy(field);
    box->addWidget(l);
    box->addWidget(field);
    layout->addLayout(box);
}

QCameraFormat pickFormat(const QCameraDevice &device)
{
    QCameraFormat best;
    double bestCost = std::numeric_limits<double>::max();
    for (const QCameraFormat &f : device.videoFormats()) {
        const QSize r = f.resolution();
        double cost = std::abs(r.width() - kPreferredWidth) + std::abs(r.height() - kPreferredHeight);
        if (f.maxFrameRate() + 0.5f < kPreferredFps)
            cost += 10'000.0;
        if (cost < bestCost) {
            bestCost = cost;
            best = f;
        }
    }
    return best;
}

} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    setWindowTitle(tr("VMagic All Body"));
    Accessibility::installKeyboardToolTips();
    // Whatever appears for a moment in the status bar is read aloud too.
    connect(statusBar(), &QStatusBar::messageChanged, this, [this](const QString &message) { Accessibility::announce(this, message); });
    m_clock.start();

    m_worker = new TrackingWorker(TrackingPipeline::defaultModelDirectory());
    m_worker->moveToThread(&m_trackingThread);
    connect(&m_trackingThread, &QThread::finished, m_worker, &QObject::deleteLater);
    connect(m_worker, &TrackingWorker::frameProcessed, this, &MainWindow::onFrameProcessed);
    connect(m_worker, &TrackingWorker::modelsLoaded, this, &MainWindow::onModelsLoaded);
    connect(m_worker, &TrackingWorker::modelLoadFailed, this, &MainWindow::onModelLoadFailed);
    m_trackingThread.setObjectName(QStringLiteral("tracking"));
    m_trackingThread.start();

    m_vmc = new VmcSender(this);
    // Stream Deck plugin (and other local tools): body mode, hand tracking and calibration.
    m_remote = new RemoteControl(this);
    connect(m_remote, &RemoteControl::bodyModeRequested, this, &MainWindow::setBodyMode);
    connect(m_remote, &RemoteControl::handTrackingRequested, this, &MainWindow::setSeatedHands);
    connect(m_remote, &RemoteControl::calibrateRequested, this, &MainWindow::calibrate);
    // Extensions have a channel of their own, which stays closed until one is loaded (Extensions page).
    m_extensions = new ExtensionServer(this);
    m_extensions->setLanguage(currentUiLanguage());
    connect(m_extensions, &ExtensionServer::bodyModeRequested, this, &MainWindow::setBodyMode);
    connect(m_extensions, &ExtensionServer::handTrackingRequested, this, &MainWindow::setSeatedHands);
    connect(m_extensions, &ExtensionServer::calibrateRequested, this, &MainWindow::calibrate);
    m_extensions->setRequestHandler([this](const QString &id, const QString &name, const QJsonObject &arguments) -> ExtensionAnswer {
        try {
            return {carryOut(id, name, arguments)};
        } catch (const AppControl::Problem &problem) {
            return {{}, problem.text, problem.code};
        }
    });
    m_extensionManager = new ExtensionManager(*m_extensions, currentUiLanguage(), ExtensionManager::Folders::standard(), this);
    connect(m_extensionManager, &ExtensionManager::listChanged, this,
            [this] { Theme::instance().setLooks(m_extensionManager->themes()); });
    // Right after a restart (language change) the previous instance may still hold the port for a moment:
    // keep trying for a few seconds.
    auto listenRemote = std::make_shared<std::function<void(int)>>();
    *listenRemote = [this, weak = std::weak_ptr(listenRemote)](int triesLeft) {
        QString remoteError;
        if (m_remote->listen(RemoteControl::kDefaultPort, &remoteError))
            return;
        if (triesLeft <= 0) {
            qWarning("Stream Deck control is off: cannot listen on 127.0.0.1:%u (%s)", RemoteControl::kDefaultPort,
                     qPrintable(remoteError));
            return;
        }
        if (auto again = weak.lock())
            QTimer::singleShot(kRemoteRetryMs, this, [again, triesLeft] { (*again)(triesLeft - 1); });
    };
    (*listenRemote)(kRemoteRetries);
    m_remoteListen = listenRemote;
    connect(m_vmc, &VmcSender::sendFailed, this,
            [this](const QString &message) { setError(ErrorSource::Vmc, tr("VMC sending failed: %1").arg(message)); });
    connect(m_vmc, &VmcSender::sendRecovered, this, [this] { clearError(ErrorSource::Vmc); });

    m_mic = new MicrophoneInput(this);
    connect(m_mic, &MicrophoneInput::failed, this, [this](const QString &message) {
        setError(ErrorSource::Microphone, tr("Microphone: %1").arg(message));
    });

    m_videoSink = new QVideoSink(this);
    // submitFrame() is thread-safe and only stores the newest frame; the worker processes it on its thread.
    connect(m_videoSink, &QVideoSink::videoFrameChanged, this,
            [this](const QVideoFrame &frame) { m_worker->submitFrame(frame); });
    m_captureSession.setVideoSink(m_videoSink);

    m_skeletonView = new SkeletonView(m_rig);
    m_avatarView = new AvatarView;
    connect(m_avatarView, &AvatarView::renderFailed, this, [this](const QString &message) { setError(ErrorSource::Avatar, message); });
    m_avatarView->setBackgroundColor(QSettings().value(kBackgroundKey, m_avatarView->backgroundColor()).value<QColor>());
    m_avatarWindow = std::make_unique<AvatarWindow>();
    m_avatarWindow->setBackdropColour(m_avatarView->backgroundColor()); // OBS chroma-key colour
    connect(m_avatarWindow.get(), &AvatarWindow::returnRequested, this, &MainWindow::bringAvatarBack);
    connect(m_avatarWindow.get(), &AvatarWindow::bodyModeRequested, this, &MainWindow::setBodyMode);
    connect(m_avatarWindow.get(), &AvatarWindow::seatedHandsRequested, this, &MainWindow::setSeatedHands);
    connect(m_avatarWindow.get(), &AvatarWindow::renderFailed, this, [this](const QString &message) {
        setError(ErrorSource::Avatar, message);
        bringAvatarBack();
    });
    m_poppedOutPage = new QWidget;
    {
        auto *pageLayout = new QVBoxLayout(m_poppedOutPage);
        auto *note = new QLabel(tr("The avatar is in its own transparent window.\n"
                                   "Drag it to move it, scroll to zoom, Ctrl+scroll to resize, Shift+scroll to turn it.\n"
                                   "Right-click it for options, or press Esc on it to bring it back here.\n\n"
                                   "OBS: add a Window Capture of \"VMagic All Body avatar\" and set Capture Method to "
                                   "\"Windows 10 (1903 and up)\". The Automatic and BitBlt methods cannot see a "
                                   "transparent window and capture only black."));
        note->setAlignment(Qt::AlignCenter);
        note->setWordWrap(true);
        note->setProperty("role", QStringLiteral("secondary"));
        auto *backButton = new QPushButton(tr("Bring the avatar back"));
        connect(backButton, &QPushButton::clicked, this, &MainWindow::bringAvatarBack);
        pageLayout->addStretch(1);
        pageLayout->addWidget(note);
        pageLayout->addWidget(backButton, 0, Qt::AlignHCenter);
        pageLayout->addStretch(1);
    }
    m_viewStack = new QStackedWidget;
    m_viewStack->addWidget(m_skeletonView);
    m_viewStack->addWidget(m_avatarView);
    m_viewStack->addWidget(m_poppedOutPage);
    // Layout (Fluent 2): command bar with the primary actions, the avatar viewport, and a status strip on
    // the left; settings split into pages on the right.
    new Backdrop(this); // owned by the window
    auto *root = new QWidget;
    root->setObjectName(QStringLiteral("appRoot"));
    auto *rootLayout = new QHBoxLayout(root);
    rootLayout->setContentsMargins(kOuterMargin, kOuterMargin, kOuterMargin, 0);
    auto *splitter = new QSplitter;
    splitter->setHandleWidth(kGap);
    splitter->setChildrenCollapsible(false);
    auto *left = new QWidget;
    left->setProperty("role", QStringLiteral("page"));
    auto *leftLayout = new QVBoxLayout(left);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->setSpacing(kGap);
    QFrame *viewport = makeCard("viewport");
    auto *viewportLayout = new QVBoxLayout(viewport);
    viewportLayout->setContentsMargins(kViewportBorder, kViewportBorder, kViewportBorder, kViewportBorder);
    // The views draw their whole area, so their frame shows the keyboard focus.
    connect(qApp, &QApplication::focusChanged, viewport, [this, viewport](QWidget *, QWidget *now) {
        const bool focused = now && (now == m_avatarView || now == m_skeletonView);
        if (viewport->property("keyboardFocus").toBool() == focused)
            return;
        viewport->setProperty("keyboardFocus", focused);
        repolish(viewport);
    });
    viewportLayout->addWidget(m_viewStack);
    connect(&Theme::instance(), &Theme::changed, viewportLayout, [viewportLayout] {
        const bool drawn = Theme::instance().look().style == LookStyle::Sketch; // its lines need more room
        const int margin = drawn ? kViewportInkBorder : kViewportBorder;
        viewportLayout->setContentsMargins(margin, margin, margin, margin);
    });
    QWidget *commandBar = buildCommandBar();
    QWidget *statusStrip = buildStatusStrip();
    for (QWidget *bar : {commandBar, statusStrip})
        new KeepWholeHeight(bar); // owned by the bar
    leftLayout->addWidget(commandBar);
    leftLayout->addWidget(viewport, 1);
    leftLayout->addWidget(statusStrip);
    QWidget *settings = buildSettings();
    splitter->addWidget(left);
    splitter->addWidget(settings);
    splitter->setStretchFactor(0, 1);
    splitter->setSizes({kViewportDefaultWidth, kSettingsDefaultWidth});
    rootLayout->addWidget(splitter);
    setCentralWidget(root);
    root->setFocusPolicy(Qt::ClickFocus); // clicking empty space also takes focus off controls
    root->setFocus();
    resize(kWindowWidth, kWindowHeight);
    // Larger or wider text gets a wider settings panel; otherwise the panel stays as wide as the user made it.
    auto fitSettings = [splitter, settings, scale = 1.0]() mutable {
        const Theme &theme = Theme::instance();
        const double now = theme.textWidth();
        if (now == scale)
            return;
        scale = now;
        settings->setMinimumWidth(static_cast<int>(kSettingsMinWidth * std::min(theme.textScale(), kSettingsMinWidthMaxScale) * now / theme.textScale()));
        const int total = splitter->width();
        const int width = static_cast<int>(std::min(kSettingsDefaultWidth * now, total * kSettingsMaxShare));
        splitter->setSizes({total - width, width});
    };
    settings->setMinimumWidth(kSettingsMinWidth);
    connect(&Theme::instance(), &Theme::changed, splitter, fitSettings);
    QTimer::singleShot(0, splitter, fitSettings); // once the window has its size

    connect(&m_mediaDevices, &QMediaDevices::videoInputsChanged, this, &MainWindow::refreshCameraList);
    connect(&m_mediaDevices, &QMediaDevices::audioInputsChanged, this, &MainWindow::refreshMicrophoneList);
    {
        // Restore the microphone choice without treating it as a user change.
        const QSettings settings;
        const QSignalBlocker blockCombo(m_micCombo);
        const QSignalBlocker blockCheck(m_micCheck);
        const QSignalBlocker blockSlider(m_micSensitivity);
        refreshMicrophoneList();
        const int idx = m_micCombo->findData(settings.value(kMicDeviceKey).toByteArray());
        if (idx >= 0)
            m_micCombo->setCurrentIndex(idx);
        m_micSensitivity->setValue(settings.value(kMicSensitivityKey, kDefaultMicSensitivity).toInt());
        m_micCheck->setChecked(settings.value(kMicEnabledKey, false).toBool());
    }
    m_mic->setSensitivity(static_cast<float>(m_micSensitivity->value()) / 100.0f);
    {
        // Calibrated vowels from an earlier session (ignored if saved with a different envelope size).
        const QSettings settings;
        const QVariantList flat = settings.value(kMicVowelsKey).toList();
        std::optional<VoiceAnalyzer::VowelSet> vowels = std::nullopt;
        if (settings.value(kMicVowelsGridKey).toInt() == VoiceAnalyzer::kGrid
            && flat.size() == static_cast<qsizetype>(VowelCount) * VoiceAnalyzer::kGrid) {
            VoiceAnalyzer::VowelSet set = {};
            for (int v = 0; v < VowelCount; ++v)
                for (int i = 0; i < VoiceAnalyzer::kGrid; ++i)
                    set[static_cast<size_t>(v)][static_cast<size_t>(i)] = flat[v * VoiceAnalyzer::kGrid + i].toFloat();
            vowels = set;
        }
        m_mic->analyzer().setPersonalVowels(vowels);
        m_micVowelsLabel->setText(vowels ? tr("Vowels: calibrated to your voice.") : tr("Vowels: built-in (not calibrated)."));
        m_micDefaultVowelsButton->setEnabled(vowels.has_value());
    }
    applyMicrophone();
    connect(m_cameraCombo, &QComboBox::currentIndexChanged, this, &MainWindow::loadImageCorrectionForCamera);
    refreshCameraList();
    loadImageCorrectionForCamera();

    connect(&m_tickTimer, &QTimer::timeout, this, &MainWindow::onTick);
    m_tickTimer.start(kTickInterval);

    m_seatedHands = QSettings().value(kSeatedHandsKey, true).toBool();
    if (QSettings().value(kBodyModeKey, false).toBool()) {
        const QSignalBlocker blocker(m_seatedButton); // restoring is not a user change: no message, no save
        m_seatedButton->setChecked(true);
    }
    applyOptions();
    applyVmcTarget();
    reloadModels();

    setAcceptDrops(true);
    // Reopen the last avatar once the window is up, so a slow load never delays the first paint.
    const QString lastAvatar = QSettings().value(kLastAvatarKey).toString();
    if (!lastAvatar.isEmpty() && QFileInfo::exists(lastAvatar)) {
        QTimer::singleShot(0, this, [this, lastAvatar] {
            // An avatar opened explicitly at start-up (e.g. --avatar) takes precedence.
            if (!m_avatarView->hasAvatar() && !m_avatarWindow->hasAvatar())
                openAvatar(lastAvatar, RememberAvatar::Yes);
        });
    }
    updateViewMode();
}

bool MainWindow::openAvatar(const QString &path, RememberAvatar remember)
{
    QApplication::setOverrideCursor(Qt::WaitCursor);
    QString error;
    std::unique_ptr<VrmAvatar> avatar = VrmAvatar::load(path, &error);
    QApplication::restoreOverrideCursor();
    if (!avatar) {
        setError(ErrorSource::Avatar, tr("Could not open %1: %2").arg(QFileInfo(path).fileName(), error));
        return false;
    }
    clearError(ErrorSource::Avatar);
    if (remember == RememberAvatar::Yes)
        QSettings().setValue(kLastAvatarKey, path);
    m_avatarLabel->setText(avatar->description());
    m_avatarLabel->setToolTip(path);
    const QString brows = avatar->browDescription();
    if (brows == QLatin1String("none"))
        m_browLabel->setText(tr("This avatar has no eyebrow shapes, so its eyebrows stay still."));
    else if (brows.startsWith(QLatin1String("Perfect Sync")))
        m_browLabel->setText(tr("This avatar has Perfect Sync eyebrows: each eyebrow moves on its own."));
    else
        m_browLabel->setText(tr("This avatar has VRoid eyebrow shapes: both eyebrows move together."));
    if (avatar->hasHappy() && avatar->hasSad())
        m_moodLabel->setText(tr("This avatar has happy and sad expressions."));
    else if (avatar->hasHappy())
        m_moodLabel->setText(tr("This avatar has a happy expression but no sad one, so sad faces don't show."));
    else if (avatar->hasSad())
        m_moodLabel->setText(tr("This avatar has a sad expression but no happy one, so smiles don't show."));
    else
        m_moodLabel->setText(tr("This avatar has no happy or sad expressions; only the mouth follows you."));
    // A new avatar goes wherever the current one is shown.
    if (avatarPoppedOut())
        m_avatarWindow->setAvatar(std::move(avatar));
    else
        m_avatarView->setAvatar(std::move(avatar));
    updateViewMode();
    return true;
}

bool MainWindow::avatarPoppedOut() const
{
    return m_avatarWindow->isVisible();
}

void MainWindow::popOutAvatar()
{
    if (avatarPoppedOut() || !m_avatarView->hasAvatar())
        return;
    m_avatarWindow->setAvatar(m_avatarView->takeAvatar());
    m_avatarWindow->show();
    m_avatarWindow->raise();
    updateViewMode();
}

void MainWindow::bringAvatarBack()
{
    if (!avatarPoppedOut())
        return;
    m_avatarWindow->hide();
    if (m_avatarWindow->hasAvatar())
        m_avatarView->setAvatar(m_avatarWindow->takeAvatar());
    updateViewMode();
}

void MainWindow::showAppearance()
{
    if (!m_appearance) {
        m_appearance = new AppearanceDialog(this);
        connect(m_appearance, &AppearanceDialog::storeRequested, this, &MainWindow::showStore);
    }
    m_appearance->show(); // not modal: the main window shows every change
    m_appearance->raise();
    m_appearance->activateWindow();
}

void MainWindow::showStore()
{
    if (!m_store) {
        m_store = new StoreDialog(*m_extensionManager, StoreDialog::standardFolder(), currentUiLanguage(), this);
        connect(m_store, &StoreDialog::installRequested, m_extensionsPage, &ExtensionsPage::installFromStore);
        connect(m_store, &StoreDialog::removeRequested, m_extensionsPage, &ExtensionsPage::askToRemove);
    }
    m_store->show(); // not modal: the main window shows every theme
    m_store->raise();
    m_store->activateWindow();
}

void MainWindow::bringToFront()
{
    setWindowState(windowState() & ~Qt::WindowMinimized);
    show();
    raise();
    activateWindow();
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    // The avatar window is a separate top-level; it must not keep the application alive.
    m_avatarWindow->hide();
    QMainWindow::closeEvent(event);
}

void MainWindow::openAvatarDialog()
{
    const QString start = QFileInfo(QSettings().value(kLastAvatarKey).toString()).absolutePath();
    const QString path = QFileDialog::getOpenFileName(this, tr("Open VRM avatar"), start, tr("VRM avatars (*.vrm)"));
    if (!path.isEmpty())
        openAvatar(path, RememberAvatar::Yes);
}

void MainWindow::chooseBackground()
{
    const QColor colour = QColorDialog::getColor(m_avatarView->backgroundColor(), this, tr("Background colour"));
    if (colour.isValid())
        setBackground(colour);
}

void MainWindow::setBackground(const QColor &colour)
{
    m_avatarView->setBackgroundColor(colour);
    m_avatarWindow->setBackdropColour(colour);
    QSettings().setValue(kBackgroundKey, colour);
}

void MainWindow::updateViewMode()
{
    const bool poppedOut = avatarPoppedOut();
    QWidget *page = m_skeletonView;
    if (!m_showSkeletonCheck->isChecked()) {
        if (poppedOut)
            page = m_poppedOutPage;
        else if (m_avatarView->hasAvatar())
            page = m_avatarView;
    }
    m_viewStack->setCurrentWidget(page);
    m_popOutButton->setEnabled(poppedOut || m_avatarView->hasAvatar());
    m_popOutButton->setText(poppedOut ? tr("Bring avatar back") : tr("Pop out avatar"));
    setLookIcon(m_popOutButton, poppedOut ? LookIcon::BringBack : LookIcon::PopOut);
}

void MainWindow::dragEnterEvent(QDragEnterEvent *event)
{
    for (const QUrl &url : event->mimeData()->urls()) {
        if (url.isLocalFile() && (url.toLocalFile().endsWith(QLatin1String(".vrm"), Qt::CaseInsensitive)
                                  || url.toLocalFile().endsWith(kExtensionSuffix, Qt::CaseInsensitive))) {
            event->acceptProposedAction();
            return;
        }
    }
}

void MainWindow::dropEvent(QDropEvent *event)
{
    for (const QUrl &url : event->mimeData()->urls()) {
        const QString path = url.toLocalFile();
        if (path.endsWith(QLatin1String(".vrm"), Qt::CaseInsensitive)) {
            openAvatar(path, RememberAvatar::Yes);
            event->acceptProposedAction();
            return;
        }
        if (path.endsWith(kExtensionSuffix, Qt::CaseInsensitive)) {
            event->acceptProposedAction();
            // Once the drop is over: until then the program it came from waits for the answer to the question.
            QTimer::singleShot(0, this, [this, path] { installExtension(path); });
            return;
        }
    }
}

void MainWindow::startExtensions(bool run)
{
    m_extensionManager->start(run ? ExtensionManager::Launch::Start : ExtensionManager::Launch::KeepOff);
}

void MainWindow::installExtension(const QString &path)
{
    m_settingsTabs->setCurrentIndex(m_settingsTabs->count() - 1); // the Extensions page
    m_extensionsPage->installFile(path);
}

MainWindow::~MainWindow()
{
    m_extensionManager->shutDown(); // while the channel that tells the programs is still there
    stopCamera();
    m_trackingThread.quit();
    m_trackingThread.wait();
}

QWidget *MainWindow::buildCommandBar()
{
    QFrame *bar = makeCard();
    auto *layout = new FlowLayout(kGap / 2, kGap / 2, bar); // wraps when the text is large
    layout->setContentsMargins(kCardPadding, kCardPadding / 2, kCardPadding, kCardPadding / 2);

    // The one primary action (accent colour); everything else is secondary.
    m_startButton = new QPushButton(tr("Start camera"));
    m_startButton->setProperty("accent", true);
    connect(m_startButton, &QPushButton::clicked, this, [this] {
        if (m_cameraState == CameraState::Stopped)
            startCamera();
        else
            stopCamera();
    });

    // Body mode: a segmented control, switchable at any time, also with Ctrl+B or from the avatar window's menu.
    auto *segments = new QWidget;
    segments->setProperty("role", QStringLiteral("page"));
    auto *segment = new QHBoxLayout(segments);
    segment->setContentsMargins(kGap / 2, 0, 0, 0);
    segment->setSpacing(0);
    auto *bodyGroup = new QButtonGroup(bar);
    m_fullBodyButton = new SegmentButton(tr("Full body"));
    m_fullBodyButton->setToolTip(tr("Track your whole body, legs included. Stand back so you are fully in frame. (Ctrl+B)"));
    m_fullBodyButton->setProperty("segment", QStringLiteral("first"));
    m_seatedButton = new SegmentButton(tr("Seated"));
    m_seatedButton->setToolTip(tr("For sitting at a desk: tracks only your upper body, hands and face, and the "
                                  "avatar sits down. The camera only needs to see you from the chest up. (Ctrl+B)"));
    m_seatedButton->setProperty("segment", QStringLiteral("last"));
    for (QPushButton *button : {m_fullBodyButton, m_seatedButton}) {
        button->setCheckable(true);
        bodyGroup->addButton(button);
        segment->addWidget(button);
    }
    m_fullBodyButton->setChecked(true);
    // The group is exclusive, so watching one button sees every change.
    connect(m_seatedButton, &QPushButton::toggled, this, [this](bool seated) {
        QSettings().setValue(kBodyModeKey, seated);
        applyOptions();
        statusBar()->showMessage(seated ? tr("Seated: tracking your upper body, hands and face.")
                                        : tr("Full body: tracking everything the camera sees."),
                                 kInfoMessageMs);
    });
    auto *toggleBody = new QShortcut(QKeySequence(tr("Ctrl+B")), this);
    toggleBody->setContext(Qt::ApplicationShortcut); // also works while the desktop avatar window is focused
    connect(toggleBody, &QShortcut::activated, this, [this] {
        setBodyMode(m_seatedButton->isChecked() ? BodyMode::FullBody : BodyMode::Seated);
    });

    // Seated hand tracking: stop it to rest the avatar's hands on its lap (e.g. while typing), start it again.
    m_seatedHandsButton = new QPushButton;
    connect(m_seatedHandsButton, &QPushButton::clicked, this, [this] { setSeatedHands(!m_seatedHands); });
    auto *toggleHands = new QShortcut(QKeySequence(tr("Ctrl+H")), this);
    toggleHands->setContext(Qt::ApplicationShortcut); // also works while the desktop avatar window is focused
    connect(toggleHands, &QShortcut::activated, this, [this] {
        if (m_solverOptions.bodyMode == BodyMode::Seated)
            setSeatedHands(!m_seatedHands);
        else
            statusBar()->showMessage(tr("Starting and stopping hand tracking works in Seated mode."), kInfoMessageMs);
    });

    m_popOutButton = new QPushButton(tr("Pop out avatar"));
    m_popOutButton->setToolTip(tr("Show only the avatar in a borderless, see-through window on your desktop."));
    connect(m_popOutButton, &QPushButton::clicked, this, [this] {
        if (avatarPoppedOut())
            bringAvatarBack();
        else
            popOutAvatar();
    });

    auto *appearanceButton = new QPushButton(tr("Appearance"));
    appearanceButton->setToolTip(tr("Theme, light or dark, high contrast, font and text size. (Ctrl+,)"));
    connect(appearanceButton, &QPushButton::clicked, this, &MainWindow::showAppearance);
    connect(new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Comma), this), &QShortcut::activated, this, &MainWindow::showAppearance);
    auto *storeButton = new QPushButton(tr("Store"));
    storeButton->setToolTip(tr("Themes and other extras for the app."));
    connect(storeButton, &QPushButton::clicked, this, &MainWindow::showStore);
    auto *languageButton = buildLanguageButton();
    // Text size, with the keys that web browsers use.
    auto stepOnKeys = [this](const QKeySequence &keys, int direction) {
        connect(new QShortcut(keys, this), &QShortcut::activated, this, [this, direction] {
            Theme &theme = Theme::instance();
            if (direction == 0)
                theme.setTextSizePreference(0);
            else
                theme.stepTextSize(direction);
            statusBar()->showMessage(tr("Text size: %1%").arg(std::lround(theme.textScale() * 100.0)), kInfoMessageMs);
        });
    };
    stepOnKeys(QKeySequence(Qt::CTRL | Qt::Key_Plus), 1);
    stepOnKeys(QKeySequence(Qt::CTRL | Qt::Key_Equal), 1); // plus without Shift on many keyboards
    stepOnKeys(QKeySequence(Qt::CTRL | Qt::Key_Minus), -1);
    stepOnKeys(QKeySequence(Qt::CTRL | Qt::Key_0), 0);

    layout->addWidget(m_startButton);
    layout->addWidget(segments);
    layout->addWidget(m_seatedHandsButton);
    layout->setTrailing();
    layout->addWidget(m_popOutButton);
    layout->addWidget(appearanceButton);
    layout->addWidget(storeButton);
    layout->addWidget(languageButton);
    setLookIcon(m_startButton, LookIcon::Camera);
    setLookIcon(m_fullBodyButton, LookIcon::WholeBody);
    setLookIcon(m_seatedButton, LookIcon::UpperBody);
    setLookIcon(m_seatedHandsButton, LookIcon::Hand);
    setLookIcon(m_popOutButton, LookIcon::PopOut);
    setLookIcon(appearanceButton, LookIcon::Appearance);
    setLookIcon(storeButton, LookIcon::Store);
    return bar;
}

// Shows the language's own name and a globe, so that whoever ended up in a language they cannot read finds it.
QPushButton *MainWindow::buildLanguageButton()
{
    auto *button = new QPushButton;
    auto *menu = new QMenu(button);
    auto *choices = new QActionGroup(menu);
    const QString saved = savedUiLanguage();
    auto add = [&](const QString &text, const QString &code) {
        QAction *action = menu->addAction(text);
        action->setCheckable(true);
        action->setChecked(code == saved);
        choices->addAction(action);
        connect(menu, &QMenu::aboutToShow, action, [action, code] { action->setChecked(code == savedUiLanguage()); });
        // Once the menu has closed: chooseLanguage() may open a message box.
        connect(action, &QAction::triggered, this, [this, code] { chooseLanguage(code); }, Qt::QueuedConnection);
    };
    add(tr("Use Windows setting"), QString());
    menu->addSeparator();
    for (const UiLanguage &language : uiLanguages()) {
        const QString name = QString::fromUtf8(language.nativeName);
        add(name, QString::fromLatin1(language.code));
        if (currentUiLanguage() == QLatin1String(language.code))
            button->setText(name);
    }
    button->setMenu(menu);
    button->setToolTip(tr("Language"));
    button->setAccessibleName(QStringLiteral("%1: %2").arg(tr("Language"), button->text()));
    setLookIcon(button, LookIcon::Language);
    return button;
}

void MainWindow::chooseLanguage(const QString &code)
{
    saveUiLanguage(code);
    if (resolveUiLanguage(QString()) == currentUiLanguage())
        return; // it is the one on the screen
    // The interface is built once, at start-up.
    QMessageBox ask(QMessageBox::Question, tr("Language"), tr("The new language is used after the app restarts. Restart now?"),
                    QMessageBox::NoButton, this);
    QPushButton *restart = ask.addButton(tr("Restart now"), QMessageBox::AcceptRole);
    ask.addButton(tr("Later"), QMessageBox::RejectRole);
    ask.exec();
    if (ask.clickedButton() == restart
        && QProcess::startDetached(QCoreApplication::applicationFilePath(), {QStringLiteral("--after-restart")}))
        close();
}

QWidget *MainWindow::buildStatusStrip()
{
    auto *strip = new QWidget;
    strip->setProperty("role", QStringLiteral("page"));
    auto *outer = new QVBoxLayout(strip);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(kGap / 2);

    // Errors: a persistent bar with an icon, text and colour (never colour alone).
    m_errorBar = makeCard("infoCritical");
    auto *errorLayout = new QHBoxLayout(m_errorBar);
    errorLayout->setContentsMargins(kCardPadding, kCardPadding / 2, kCardPadding, kCardPadding / 2);
    QLabel *icon = makeLabel(QStringLiteral("\u26A0"), "criticalIcon");
    icon->setAccessibleName(tr("Error"));
    m_errorLabel = new QLabel;
    m_errorLabel->setWordWrap(true);
    m_errorLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    errorLayout->addWidget(icon, 0, Qt::AlignTop);
    errorLayout->addWidget(m_errorLabel, 1);
    m_errorBar->hide();
    outer->addWidget(m_errorBar);

    QFrame *card = makeCard();
    auto *layout = new QHBoxLayout(card);
    layout->setContentsMargins(kCardPadding, kCardPadding / 2, kCardPadding, kCardPadding / 2);
    layout->setSpacing(kGap);
    // Tracking chips, left side above right side; each pair is one body part. The pairs wrap when the text is large.
    auto *chips = new QWidget;
    chips->setProperty("role", QStringLiteral("page"));
    auto *chipFlow = new FlowLayout(kGap / 2, kGap / 3, chips);
    chipFlow->setContentsMargins(0, 0, 0, 0);
    QVBoxLayout *pair = nullptr;
    for (int i = 0; i < kGateCount; ++i) {
        auto *label = new QLabel(QStringLiteral("\u25CB ") + tr(kGateNames[i]));
        label->setProperty("chip", QStringLiteral("off"));
        label->setAlignment(Qt::AlignCenter);
        m_gateLabels[static_cast<size_t>(i)] = label;
        if (i % kChipRows == 0) {
            auto *box = new QWidget;
            box->setProperty("role", QStringLiteral("page"));
            pair = new QVBoxLayout(box);
            pair->setContentsMargins(0, 0, 0, 0);
            pair->setSpacing(kGap / 3);
            chipFlow->addWidget(box);
        }
        pair->addWidget(label);
    }
    m_statusLabel = makeLabel(tr("Loading models…"), "caption");
    m_statusLabel->setWordWrap(true);
    m_statusLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    // Large text: the status goes below the chips, where it has the whole width.
    auto arrange = [layout] {
        layout->setDirection(Theme::instance().textScale() > kMaxScaleSideBySide ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    };
    arrange();
    connect(&Theme::instance(), &Theme::changed, card, arrange);
    layout->addWidget(chips);
    layout->addWidget(m_statusLabel, 1);
    outer->addWidget(card);
    return strip;
}

QWidget *MainWindow::buildSettings()
{
    QFrame *card = makeCard();
    auto *layout = new QVBoxLayout(card);
    layout->setContentsMargins(kCardPadding, kCardPadding / 2, kCardPadding / 2, kCardPadding / 2);
    layout->setSpacing(kGap / 2);
    auto *tabs = new QTabBar;
    tabs->setExpanding(false);
    tabs->setDrawBase(false);
    tabs->setAccessibleName(tr("Settings"));
    auto *pages = new QStackedWidget;
    layout->addWidget(tabs);
    layout->addWidget(pages, 1);

    // One scrollable page per topic; returns the page's column layout.
    auto addPage = [&](const QString &tab, const QString &title) {
        auto *content = new QWidget;
        content->setProperty("role", QStringLiteral("page"));
        auto *column = new QVBoxLayout(content);
        column->setContentsMargins(0, kGap, kGap / 2, kGap);
        column->setSpacing(kSectionSpacing);
        column->addWidget(makeLabel(title, "subtitle"));
        auto *scroll = new QScrollArea;
        scroll->setProperty("role", QStringLiteral("settingsPage"));
        scroll->setAccessibleName(title);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll->setWidget(content);
        tabs->addTab(tab);
        pages->addWidget(scroll);
        return column;
    };

    // Avatar
    {
        QVBoxLayout *page = addPage(tr("Avatar"), tr("Avatar"));
        m_avatarLabel = makeLabel(tr("No avatar loaded. Open a .vrm or drop one on the window."), "secondary");
        m_avatarLabel->setWordWrap(true);
        auto *openButton = new QPushButton(tr("Open VRM…"));
        connect(openButton, &QPushButton::clicked, this, &MainWindow::openAvatarDialog);
        auto *backgroundButton = new QPushButton(tr("Background…"));
        backgroundButton->setToolTip(tr("Pick a solid colour, e.g. green for chroma keying in OBS."));
        connect(backgroundButton, &QPushButton::clicked, this, &MainWindow::chooseBackground);
        auto *buttons = new ButtonRow({openButton, backgroundButton});
        m_showSkeletonCheck = new ToggleSwitch(tr("Show the tracking skeleton instead"));
        connect(m_showSkeletonCheck, &QCheckBox::toggled, this, &MainWindow::updateViewMode);
        page->addWidget(m_avatarLabel);
        page->addWidget(buttons);
        page->addWidget(m_showSkeletonCheck);
        m_control.add("avatar.showSkeleton", m_showSkeletonCheck, "Show the tracking skeleton in the main window instead of the avatar.");

        // Happy and sad faces (face blendshape model), relative to the user's relaxed face.
        {
            const QSettings moodSettings;
            auto *mood = new QVBoxLayout;
            mood->setSpacing(kFieldSpacing);
            mood->addWidget(makeLabel(tr("Expressions"), "secondary"));
            auto *happyToggle = new ToggleSwitch(tr("Happy when you smile"));
            happyToggle->setToolTip(tr("Smile and the avatar looks happy."));
            happyToggle->setChecked(moodSettings.value(QStringLiteral("face/happy"), true).toBool());
            auto *sadToggle = new ToggleSwitch(tr("Sad when you look sad"));
            sadToggle->setToolTip(tr("Turn the corners of your mouth down (raising the inner eyebrows helps) and the avatar "
                                     "looks sad."));
            sadToggle->setChecked(moodSettings.value(QStringLiteral("face/sad"), true).toBool());
            auto *eyesToggle = new ToggleSwitch(tr("Follow my eyes"));
            eyesToggle->setToolTip(tr("The avatar's eyes look where yours do. Where your eyes rest while you look at "
                                      "the screen is learned in the first second of tracking (and again on Calibrate). "
                                      "Off: the idle animation moves the eyes."));
            eyesToggle->setChecked(moodSettings.value(QStringLiteral("face/eyes"), true).toBool());
            m_solverOptions.eyes = eyesToggle->isChecked();
            connect(eyesToggle, &QCheckBox::toggled, this, [this](bool on) {
                QSettings().setValue(QStringLiteral("face/eyes"), on);
                m_solverOptions.eyes = on;
            });
            auto *glassesToggle = new ToggleSwitch(tr("I wear glasses"));
            glassesToggle->setToolTip(tr("Turn this on if you wear glasses: reflections and frames can hide your eyes from "
                                         "the camera. Blinks then need less eyelid movement and the gaze is steadier. "
                                         "Winks have to be clearer. After changing it, look at the screen for a second."));
            glassesToggle->setChecked(moodSettings.value(QStringLiteral("face/glasses"), false).toBool());
            m_solverOptions.glasses = glassesToggle->isChecked();
            connect(glassesToggle, &QCheckBox::toggled, this, [this](bool on) {
                QSettings().setValue(QStringLiteral("face/glasses"), on);
                m_solverOptions.glasses = on;
            });
            auto *moodSlider = new QSlider(Qt::Horizontal);
            moodSlider->setRange(50, 200);
            moodSlider->setValue(moodSettings.value(QStringLiteral("face/expressionStrength"), 100).toInt());
            moodSlider->setToolTip(tr("How easily a smile or a sad face shows on the avatar."));
            moodSlider->setAccessibleName(tr("Expression sensitivity"));
            m_solverOptions.happy = happyToggle->isChecked();
            m_solverOptions.sad = sadToggle->isChecked();
            m_solverOptions.expressionStrength = static_cast<float>(moodSlider->value()) / 100.0f;
            connect(happyToggle, &QCheckBox::toggled, this, [this](bool on) {
                QSettings().setValue(QStringLiteral("face/happy"), on);
                m_solverOptions.happy = on;
            });
            connect(sadToggle, &QCheckBox::toggled, this, [this](bool on) {
                QSettings().setValue(QStringLiteral("face/sad"), on);
                m_solverOptions.sad = on;
            });
            connect(moodSlider, &QSlider::valueChanged, this, [this](int value) {
                QSettings().setValue(QStringLiteral("face/expressionStrength"), value);
                m_solverOptions.expressionStrength = static_cast<float>(value) / 100.0f;
            });
            m_control.add("face.happy", happyToggle, "The avatar looks happy when the user smiles.");
            m_control.add("face.sad", sadToggle, "The avatar looks sad when the user does.");
            m_control.add("face.eyes", eyesToggle, "The avatar's eyes follow the user's.");
            m_control.add("face.glasses", glassesToggle, "The user wears glasses: steadier gaze, easier blinks.");
            m_control.add("face.expressionSensitivity", moodSlider, "How easily a smile or a sad face shows, in per cent. 100 is usual.");
            mood->addWidget(happyToggle);
            mood->addWidget(sadToggle);
            mood->addWidget(eyesToggle);
            mood->addWidget(glassesToggle);
            auto *sensitivity = new QVBoxLayout;
            sensitivity->setSpacing(0);
            sensitivity->addWidget(makeLabel(tr("Sensitivity"), "caption"));
            sensitivity->addWidget(moodSlider);
            auto *moodEnds = new QHBoxLayout;
            moodEnds->addWidget(sliderEnd(tr("Big expressions only"), Qt::AlignLeft), 1);
            moodEnds->addWidget(sliderEnd(tr("Small expressions too"), Qt::AlignRight), 1);
            sensitivity->addLayout(moodEnds);
            auto *sensitivityField = new QWidget;
            sensitivityField->setProperty("role", QStringLiteral("page"));
            sensitivityField->setLayout(sensitivity);
            mood->addWidget(sensitivityField);
            m_moodLabel = makeLabel(tr("Open an avatar to see whether it has happy and sad expressions."), "caption");
            m_moodLabel->setWordWrap(true);
            mood->addWidget(m_moodLabel);
            page->addLayout(mood);
        }

        // Eyebrows from the face mesh, relative to the user's resting eyebrow height.
        {
            const QSettings browSettings;
            auto *brows = new QVBoxLayout;
            brows->setSpacing(kFieldSpacing);
            brows->addWidget(makeLabel(tr("Eyebrows"), "secondary"));
            auto *browToggle = new ToggleSwitch(tr("Track eyebrows"));
            browToggle->setToolTip(tr("Raise or lower your eyebrows and the avatar follows. Your relaxed eyebrow "
                                      "height is learned in the first second of tracking (and again on Calibrate)."));
            browToggle->setChecked(browSettings.value(QStringLiteral("face/eyebrows"), true).toBool());
            auto *browSlider = new QSlider(Qt::Horizontal);
            browSlider->setRange(0, 200);
            browSlider->setValue(browSettings.value(QStringLiteral("face/eyebrowStrength"), 100).toInt());
            browSlider->setToolTip(tr("How far the avatar's eyebrows move for a given movement of yours."));
            browSlider->setAccessibleName(tr("Eyebrow strength"));
            m_solverOptions.eyebrows = browToggle->isChecked();
            m_solverOptions.eyebrowStrength = static_cast<float>(browSlider->value()) / 100.0f;
            browSlider->setEnabled(browToggle->isChecked());
            connect(browToggle, &QCheckBox::toggled, this, [this, browSlider](bool on) {
                QSettings().setValue(QStringLiteral("face/eyebrows"), on);
                m_solverOptions.eyebrows = on;
                browSlider->setEnabled(on);
            });
            connect(browSlider, &QSlider::valueChanged, this, [this](int value) {
                QSettings().setValue(QStringLiteral("face/eyebrowStrength"), value);
                m_solverOptions.eyebrowStrength = static_cast<float>(value) / 100.0f;
            });
            m_control.add("face.eyebrows", browToggle, "The avatar's eyebrows follow the user's.");
            m_control.add("face.eyebrowStrength", browSlider, "How far the eyebrows move, in per cent. 100 is usual. Needs face.eyebrows.");
            brows->addWidget(browToggle);
            auto *strength = new QVBoxLayout;
            strength->setSpacing(0);
            strength->addWidget(makeLabel(tr("Strength"), "caption"));
            strength->addWidget(browSlider);
            auto *ends = new QHBoxLayout;
            ends->addWidget(sliderEnd(tr("Subtle"), Qt::AlignLeft), 1);
            ends->addWidget(sliderEnd(tr("Strong"), Qt::AlignRight), 1);
            strength->addLayout(ends);
            auto *strengthField = new QWidget;
            strengthField->setProperty("role", QStringLiteral("page"));
            strengthField->setLayout(strength);
            brows->addWidget(strengthField);
            m_browLabel = makeLabel(tr("Open an avatar to see whether it has eyebrow shapes."), "caption");
            m_browLabel->setWordWrap(true);
            brows->addWidget(m_browLabel);
            page->addLayout(brows);
        }

        // Idle animation (VMagicMirror-style). Each behaviour only fills in what tracking does not
        // provide, so tracking always wins.
        auto *idle = new QVBoxLayout;
        idle->setSpacing(kFieldSpacing);
        idle->addWidget(makeLabel(tr("Idle animation"), "secondary"));
        QLabel *idleHelp = makeLabel(tr("Keeps the avatar alive. It only fills in what tracking does not provide, "
                                        "so tracked movement always wins."), "caption");
        idleHelp->setWordWrap(true);
        idle->addWidget(idleHelp);
        const QSettings settings;
        for (const IdleToggle &t : kIdleToggles) {
            auto *toggle = new ToggleSwitch(tr(t.text));
            toggle->setToolTip(tr(t.tip));
            toggle->setChecked(settings.value(QString::fromLatin1(t.key), t.fallback).toBool());
            m_idleOptions.*(t.field) = toggle->isChecked();
            connect(toggle, &QCheckBox::toggled, this, [this, key = QString::fromLatin1(t.key), field = t.field](bool on) {
                QSettings().setValue(key, on);
                m_idleOptions.*field = on;
                m_solver.setIdleOptions(m_idleOptions);
            });
            m_control.add(QByteArray(t.key).replace('/', '.').constData(), toggle, t.tip);
            idle->addWidget(toggle);
        }
        m_solver.setIdleOptions(m_idleOptions);
        page->addLayout(idle);

        // Version, licenses and the log: what a bug report needs.
        auto *about = new QVBoxLayout;
        about->setSpacing(kFieldSpacing);
        about->addWidget(makeLabel(tr("About"), "secondary"));
        QLabel *version = makeLabel(tr("Version %1").arg(QCoreApplication::applicationVersion()), "caption");
        version->setTextInteractionFlags(Qt::TextSelectableByMouse);
        about->addWidget(version);
        auto *licensesButton = new QPushButton(tr("Licenses"));
        connect(licensesButton, &QPushButton::clicked, this, [] {
            const QDir app(QCoreApplication::applicationDirPath());
            QDesktopServices::openUrl(QUrl::fromLocalFile(app.filePath(QStringLiteral("licenses/THIRD-PARTY-NOTICES.txt"))));
        });
        auto *logButton = new QPushButton(tr("Open log folder"));
        logButton->setToolTip(tr("If something goes wrong, the log and crash reports here help to find out why. They stay "
                                 "on this PC."));
        connect(logButton, &QPushButton::clicked, this,
                [] { QDesktopServices::openUrl(QUrl::fromLocalFile(Diagnostics::dataDirectory())); });
        about->addWidget(new ButtonRow({licensesButton, logButton}));
        page->addLayout(about);
        page->addStretch(1);
    }

    // Camera
    {
        QVBoxLayout *page = addPage(tr("Camera"), tr("Camera"));
        m_cameraCombo = new DropDown;
        m_imageCorrectionCombo = new DropDown;
        m_imageCorrectionCombo->addItem(tr("Image as delivered"), static_cast<int>(ImageCorrection::None));
        m_imageCorrectionCombo->addItem(tr("Rotate image 180°"), static_cast<int>(ImageCorrection::Rotate180));
        m_imageCorrectionCombo->addItem(tr("Flip image vertically"), static_cast<int>(ImageCorrection::FlipVertical));
        m_imageCorrectionCombo->setToolTip(tr("Use this if the camera preview is upside down. Remembered per camera."));
        connect(m_imageCorrectionCombo, &QComboBox::currentIndexChanged, this, &MainWindow::applyImageCorrection);
        m_preview = new CameraPreview;
        addField(page, tr("Camera"), m_cameraCombo);
        addField(page, tr("Orientation (if the preview is upside down)"), m_imageCorrectionCombo);
        addField(page, tr("Preview"), m_preview);
        m_control.add("camera.device", m_cameraCombo, "The camera to use. Stop the camera before changing it.");
        m_control.add("camera.orientation", m_imageCorrectionCombo, "For a camera whose picture is upside down. Remembered for each camera.",
                      {QStringLiteral("normal"), QStringLiteral("rotate180"), QStringLiteral("flipVertical")});
        page->addStretch(1);
    }

    // Tracking
    {
        QVBoxLayout *page = addPage(tr("Tracking"), tr("Tracking"));
        m_poseModelCombo = new DropDown;
        m_poseModelCombo->addItem(tr("Lite (fastest)"), static_cast<int>(PoseModel::Lite));
        m_poseModelCombo->addItem(tr("Full"), static_cast<int>(PoseModel::Full));
        m_poseModelCombo->addItem(tr("Heavy (most accurate)"), static_cast<int>(PoseModel::Heavy));
        m_poseModelCombo->setCurrentIndex(1);
        m_deviceCombo = new DropDown;
        m_deviceCombo->addItem(tr("GPU (DirectML)"), static_cast<int>(ExecutionDevice::DirectML));
        m_deviceCombo->addItem(tr("CPU"), static_cast<int>(ExecutionDevice::Cpu));
        connect(m_poseModelCombo, &QComboBox::currentIndexChanged, this, &MainWindow::reloadModels);
        connect(m_deviceCombo, &QComboBox::currentIndexChanged, this, &MainWindow::reloadModels);
        addField(page, tr("Pose model"), m_poseModelCombo);
        addField(page, tr("Run on"), m_deviceCombo);
        m_control.add("tracking.poseModel", m_poseModelCombo, "lite is the fastest, heavy the most accurate. Changing it loads the models again. Not saved.",
                      {QStringLiteral("lite"), QStringLiteral("full"), QStringLiteral("heavy")});
        m_control.add("tracking.runOn", m_deviceCombo, "Graphics card or processor. Changing it loads the models again. Not saved.",
                      {QStringLiteral("gpu"), QStringLiteral("cpu")});

        auto *toggles = new QVBoxLayout;
        toggles->setSpacing(kFieldSpacing);
        toggles->addWidget(makeLabel(tr("Track"), "secondary"));
        auto makeToggle = [&](const QString &text) {
            auto *toggle = new ToggleSwitch(text);
            toggle->setChecked(true);
            connect(toggle, &QCheckBox::toggled, this, &MainWindow::applyOptions);
            toggles->addWidget(toggle);
            return toggle;
        };
        m_mirrorCheck = makeToggle(tr("Mirror (move like a reflection)"));
        m_handsCheck = makeToggle(tr("Hands && fingers"));
        m_faceCheck = makeToggle(tr("Face && head"));
        m_legsCheck = makeToggle(tr("Legs (full body)"));
        m_moveRootCheck = makeToggle(tr("Move with me in the camera image"));
        m_leanCheck = makeToggle(tr("Lean forward and back (seated)"));
        m_groundCheck = makeToggle(tr("Keep feet on the floor"));
        page->addLayout(toggles);
        m_control.add("tracking.mirror", m_mirrorCheck, "The avatar moves like a reflection in a mirror. Not saved, like the other tracking switches.");
        m_control.add("tracking.hands", m_handsCheck, "Track hands and fingers.");
        m_control.add("tracking.face", m_faceCheck, "Track the face and the head.");
        m_control.add("tracking.legs", m_legsCheck, "Track the legs. Only in full body mode.");
        m_control.add("tracking.moveWithMe", m_moveRootCheck, "The avatar moves around as the user does in the camera image.");
        m_control.add("tracking.lean", m_leanCheck, "The avatar leans forward and back with the user. Only in seated mode.");
        m_control.add("tracking.feetOnFloor", m_groundCheck, "Keep the avatar's feet on the floor.");

        m_smoothingSlider = new QSlider(Qt::Horizontal);
        m_smoothingSlider->setRange(0, 100);
        m_smoothingSlider->setValue(50);
        m_smoothingSlider->setAccessibleName(tr("Smoothing"));
        connect(m_smoothingSlider, &QSlider::valueChanged, this, &MainWindow::applyOptions);
        auto *smoothing = new QVBoxLayout;
        smoothing->setSpacing(0);
        smoothing->addWidget(m_smoothingSlider);
        auto *ends = new QHBoxLayout;
        ends->addWidget(sliderEnd(tr("Responsive"), Qt::AlignLeft), 1);
        ends->addWidget(sliderEnd(tr("Steady"), Qt::AlignRight), 1);
        smoothing->addLayout(ends);
        auto *smoothingField = new QWidget;
        smoothingField->setProperty("role", QStringLiteral("page"));
        smoothingField->setLayout(smoothing);
        addField(page, tr("Smoothing"), smoothingField);
        m_control.add("tracking.smoothing", m_smoothingSlider, "0 follows at once, 100 is the steadiest. 50 is usual. Not saved.");

        auto *calibrate = new QPushButton(tr("Calibrate"));
        connect(calibrate, &QPushButton::clicked, this, &MainWindow::calibrate);
        QLabel *calibrateHelp = makeLabel(tr("Look straight at the screen from where the avatar should be centred, "
                                             "sitting as you normally sit and with a relaxed face, then click Calibrate. "
                                             "Keep looking at the screen for a second afterwards."), "caption");
        calibrateHelp->setWordWrap(true);
        auto *calibrateBox = new QVBoxLayout;
        calibrateBox->setSpacing(kFieldSpacing);
        calibrateBox->addWidget(calibrate, 0, Qt::AlignLeft);
        calibrateBox->addWidget(calibrateHelp);
        page->addLayout(calibrateBox);
        page->addStretch(1);
    }

    // Voice (microphone lip sync)
    {
        QVBoxLayout *page = addPage(tr("Voice"), tr("Voice"));
        m_micCheck = new ToggleSwitch(tr("Move the mouth when I talk"));
        m_micCheck->setToolTip(tr("Lip sync from the microphone, together with the camera: while you talk, your voice "
                                  "picks the mouth shape (A, I, U, E, O); when you are silent, the camera drives the mouth."));
        m_micCombo = new DropDown;
        m_micMeter = new QProgressBar;
        m_micMeter->setRange(0, 100);
        m_micMeter->setTextVisible(false);
        m_micMeter->setAccessibleName(tr("Microphone level"));
        m_micStateLabel = makeLabel(tr("Off"), "caption");
        m_micSensitivity = new QSlider(Qt::Horizontal);
        m_micSensitivity->setRange(0, 100);
        m_micSensitivity->setValue(kDefaultMicSensitivity);
        m_micSensitivity->setAccessibleName(tr("Microphone sensitivity"));
        m_micSensitivity->setToolTip(tr("Higher picks up quieter speech; lower ignores more background noise."));
        connect(m_micCheck, &QCheckBox::toggled, this, [this](bool on) {
            QSettings().setValue(kMicEnabledKey, on);
            applyMicrophone();
        });
        connect(m_micCombo, &QComboBox::currentIndexChanged, this, [this] {
            QSettings().setValue(kMicDeviceKey, m_micCombo->currentData().toByteArray());
            applyMicrophone();
        });
        connect(m_micSensitivity, &QSlider::valueChanged, this, [this](int value) {
            QSettings().setValue(kMicSensitivityKey, value);
            m_mic->setSensitivity(static_cast<float>(value) / 100.0f);
        });
        page->addWidget(m_micCheck);
        addField(page, tr("Microphone"), m_micCombo);
        m_control.add("voice.device", m_micCombo, "The microphone for lip sync.");
        m_control.add("voice.sensitivity", m_micSensitivity, "Higher hears quieter speech, lower ignores more noise. 50 is usual.");
        m_control.add("voice.lipSync", m_micCheck, "Move the avatar's mouth with the user's voice. Turns the microphone on or off.");
        auto *meterRow = new QHBoxLayout;
        meterRow->setSpacing(kGap);
        meterRow->addWidget(m_micMeter, 1);
        meterRow->addWidget(m_micStateLabel);
        auto *meterField = new QWidget;
        meterField->setProperty("role", QStringLiteral("page"));
        meterField->setLayout(meterRow);
        addField(page, tr("Level"), meterField);
        auto *sensitivity = new QVBoxLayout;
        sensitivity->setSpacing(0);
        sensitivity->addWidget(m_micSensitivity);
        auto *ends = new QHBoxLayout;
        ends->addWidget(sliderEnd(tr("Ignore more noise"), Qt::AlignLeft), 1);
        ends->addWidget(sliderEnd(tr("Hear quiet speech"), Qt::AlignRight), 1);
        sensitivity->addLayout(ends);
        auto *sensitivityField = new QWidget;
        sensitivityField->setProperty("role", QStringLiteral("page"));
        sensitivityField->setLayout(sensitivity);
        addField(page, tr("Sensitivity"), sensitivityField);
        auto *calibrateVowelsButton = new QPushButton(tr("Calibrate vowels…"));
        calibrateVowelsButton->setToolTip(tr("Say A, I, U, E, O once so the mouth shapes match your own voice."));
        connect(calibrateVowelsButton, &QPushButton::clicked, this, &MainWindow::calibrateVowels);
        m_micDefaultVowelsButton = new QPushButton(tr("Use default vowels"));
        connect(m_micDefaultVowelsButton, &QPushButton::clicked, this, [this] {
            setPersonalVowels(std::nullopt);
            statusBar()->showMessage(tr("Using the built-in vowels."), kInfoMessageMs);
        });
        auto *vowelButtons = new ButtonRow({calibrateVowelsButton, m_micDefaultVowelsButton});
        m_micVowelsLabel = makeLabel(QString(), "caption");
        m_micVowelsLabel->setWordWrap(true);
        auto *vowels = new QVBoxLayout;
        vowels->setSpacing(kFieldSpacing);
        vowels->addWidget(vowelButtons);
        vowels->addWidget(m_micVowelsLabel);
        page->addLayout(vowels);
        page->addStretch(1);
    }

    // Output (VMC Protocol)
    {
        QVBoxLayout *page = addPage(tr("Output"), tr("VMC output"));
        QLabel *about = makeLabel(tr("Stream your pose to VSeeFace, Warudo or VMagicMirror. Turn on their VMC receiver "
                                     "on the same port."), "secondary");
        about->setWordWrap(true);
        m_vmcCheck = new ToggleSwitch(tr("Send over VMC"));
        m_vmcHostEdit = new QLineEdit(QStringLiteral("127.0.0.1"));
        m_vmcPortSpin = new QSpinBox;
        m_vmcPortSpin->setRange(1, 65535);
        m_vmcPortSpin->setValue(VmcSender::kDefaultPort);
        m_vmcPortSpin->setButtonSymbols(QAbstractSpinBox::NoButtons); // type it; arrow keys still step
        connect(m_vmcHostEdit, &QLineEdit::editingFinished, this, &MainWindow::applyVmcTarget);
        connect(m_vmcPortSpin, &QSpinBox::valueChanged, this, &MainWindow::applyVmcTarget);
        // Re-validate whenever output is switched on, so it can never stream to a stale target.
        connect(m_vmcCheck, &QCheckBox::toggled, this, [this](bool on) {
            if (on)
                applyVmcTarget();
        });
        page->addWidget(about);
        page->addWidget(m_vmcCheck);
        addField(page, tr("Host"), m_vmcHostEdit);
        addField(page, tr("Port"), m_vmcPortSpin);
        m_control.add({.key = QStringLiteral("output.vmcHost"), .type = AppControl::Type::Text,
                       .help = QStringLiteral("The computer that receives the pose. 127.0.0.1 is this one. Not saved."),
                       .get = [this] { return QJsonValue(m_vmcHostEdit->text()); },
                       .set = [this](const QJsonValue &value) {
                           QString error;
                           if (!m_vmc->setTarget(value.toString(), static_cast<quint16>(m_vmcPortSpin->value()), &error))
                               throw AppControl::Problem{error, "bad_value"};
                           m_vmcHostEdit->setText(value.toString());
                           applyVmcTarget();
                       },
                       .control = m_vmcHostEdit});
        m_control.add("output.vmcPort", m_vmcPortSpin, "The port on which the other program receives VMC. 39539 is usual. Not saved.");
        m_control.add("output.vmc", m_vmcCheck, "Send the pose to VSeeFace, Warudo, VNyan or VMagicMirror over the VMC Protocol. Not saved.");
        page->addStretch(1);
    }

    // Extensions. Last, because the saved page is a number.
    {
        QVBoxLayout *page = addPage(tr("Extensions"), tr("Extensions"));
        m_extensionsPage = new ExtensionsPage(*m_extensionManager, *m_extensions, currentUiLanguage());
        connect(m_extensionsPage, &ExtensionsPage::storeRequested, this, &MainWindow::showStore);
        page->addWidget(m_extensionsPage);
        page->addStretch(1);
    }

    addWindowSettings();
    m_settingsTabs = tabs;
    connect(tabs, &QTabBar::currentChanged, pages, &QStackedWidget::setCurrentIndex);
    connect(tabs, &QTabBar::currentChanged, this, [](int index) { QSettings().setValue(kSettingsPageKey, index); });
    tabs->setCurrentIndex(std::clamp(QSettings().value(kSettingsPageKey, 0).toInt(), 0, tabs->count() - 1));
    return card;
}

void MainWindow::refreshCameraList()
{
    const QByteArray current = m_cameraCombo->currentData().toByteArray();
    m_cameraCombo->clear();
    const auto inputs = QMediaDevices::videoInputs();
    for (const QCameraDevice &device : inputs)
        m_cameraCombo->addItem(device.description(), device.id());
    const int idx = m_cameraCombo->findData(current);
    m_cameraCombo->setCurrentIndex(idx >= 0 ? idx : 0);
    fitPopupWidth(m_cameraCombo);
    m_startButton->setEnabled(!inputs.isEmpty() || m_cameraState != CameraState::Stopped);
}

void MainWindow::refreshMicrophoneList()
{
    const QByteArray current = m_micCombo->currentData().toByteArray();
    const QSignalBlocker blocker(m_micCombo); // a list refresh is not a user choice
    m_micCombo->clear();
    const QList<QAudioDevice> inputs = QMediaDevices::audioInputs();
    for (const QAudioDevice &device : inputs)
        m_micCombo->addItem(device.description(), device.id());
    int idx = m_micCombo->findData(current);
    if (idx < 0) {
        const QByteArray fallback = QMediaDevices::defaultAudioInput().id();
        idx = m_micCombo->findData(fallback);
    }
    m_micCombo->setCurrentIndex(idx >= 0 ? idx : 0);
    fitPopupWidth(m_micCombo);
    m_micCheck->setEnabled(!inputs.isEmpty());
    // The running microphone may have been unplugged or plugged back in: (re)start or switch as needed.
    if (m_micCheck->isChecked())
        applyMicrophone();
}

void MainWindow::applyMicrophone()
{
    if (!m_micCheck->isChecked() || m_micCombo->count() == 0) {
        m_mic->stop();
        m_micMeter->setValue(0);
        m_micMeterStyle = -1;
        m_micMeter->setProperty("active", false);
        repolish(m_micMeter);
        m_micStateLabel->setText(tr("Off"));
        clearError(ErrorSource::Microphone);
        return;
    }
    switch (qApp->checkPermission(QMicrophonePermission{})) {
    case Qt::PermissionStatus::Undetermined:
        qApp->requestPermission(QMicrophonePermission{}, this, &MainWindow::applyMicrophone);
        return;
    case Qt::PermissionStatus::Denied:
        setError(ErrorSource::Microphone,
                 tr("Microphone access was denied. Allow it in Windows Settings > Privacy > Microphone."));
        return;
    case Qt::PermissionStatus::Granted:
        break;
    }
    const QByteArray id = m_micCombo->currentData().toByteArray();
    QAudioDevice device;
    for (const QAudioDevice &d : QMediaDevices::audioInputs()) {
        if (d.id() == id)
            device = d;
    }
    if (m_mic->isRunning() && m_mic->device().id() == id)
        return;
    QString error;
    if (m_mic->start(device, &error))
        clearError(ErrorSource::Microphone);
    else
        setError(ErrorSource::Microphone, tr("Microphone: %1").arg(error));
}

void MainWindow::calibrateVowels()
{
    if (!m_mic->isRunning()) {
        statusBar()->showMessage(tr("Turn on \"Move the mouth when I talk\" and pick your microphone first."), kInfoMessageMs);
        return;
    }
    VowelCalibrationDialog dialog(m_mic, this);
    if (dialog.exec() == QDialog::Accepted && dialog.result()) {
        setPersonalVowels(dialog.result());
        statusBar()->showMessage(tr("Vowels calibrated to your voice."), kInfoMessageMs);
    }
}

void MainWindow::setPersonalVowels(const std::optional<VoiceAnalyzer::VowelSet> &vowels)
{
    m_mic->analyzer().setPersonalVowels(vowels);
    QSettings settings;
    if (vowels) {
        QVariantList flat;
        flat.reserve(static_cast<qsizetype>(VowelCount) * VoiceAnalyzer::kGrid);
        for (const auto &envelope : *vowels)
            for (float value : envelope)
                flat.append(value);
        settings.setValue(kMicVowelsKey, flat);
        settings.setValue(kMicVowelsGridKey, VoiceAnalyzer::kGrid);
    } else {
        settings.remove(kMicVowelsKey);
        settings.remove(kMicVowelsGridKey);
    }
    m_micVowelsLabel->setText(vowels ? tr("Vowels: calibrated to your voice.") : tr("Vowels: built-in (not calibrated)."));
    m_micDefaultVowelsButton->setEnabled(vowels.has_value());
}

void MainWindow::startCamera()
{
    switch (qApp->checkPermission(QCameraPermission{})) {
    case Qt::PermissionStatus::Undetermined:
        qApp->requestPermission(QCameraPermission{}, this, &MainWindow::startCamera);
        return;
    case Qt::PermissionStatus::Denied:
        setError(ErrorSource::Camera, tr("Camera access was denied. Allow it in Windows Settings > Privacy > Camera."));
        return;
    case Qt::PermissionStatus::Granted:
        break;
    }

    const QByteArray id = m_cameraCombo->currentData().toByteArray();
    QCameraDevice device;
    for (const QCameraDevice &d : QMediaDevices::videoInputs()) {
        if (d.id() == id)
            device = d;
    }
    if (device.isNull()) {
        setError(ErrorSource::Camera, tr("Selected camera is no longer available."));
        refreshCameraList();
        return;
    }

    stopCamera();
    m_camera = new QCamera(device, this);
    const QCameraFormat format = pickFormat(device);
    if (!format.isNull())
        m_camera->setCameraFormat(format);
    connect(m_camera, &QCamera::errorOccurred, this, [this](QCamera::Error, const QString &message) {
        setError(ErrorSource::Camera, tr("Camera error: %1").arg(message));
        stopCamera();
    });
    connect(m_camera, &QCamera::activeChanged, this, [this](bool active) {
        if (active)
            clearError(ErrorSource::Camera);
        setCameraState(active ? CameraState::Running : CameraState::Stopped);
    });
    m_captureSession.setCamera(m_camera);
    setCameraState(CameraState::Starting);
    // Only re-centre the root; the head calibration is the user's choice and survives restarts.
    m_solver.resetRootReference();
    m_camera->start();
}

void MainWindow::stopCamera()
{
    if (m_camera) {
        m_camera->disconnect(this);
        m_camera->stop();
        m_captureSession.setCamera(nullptr);
        m_camera->deleteLater();
        m_camera = nullptr;
    }
    if (m_preview)
        m_preview->clear();
    setCameraState(CameraState::Stopped);
}

void MainWindow::calibrate()
{
    if (m_solver.calibrate())
        statusBar()->showMessage(tr("Calibrated head direction and avatar position; re-measuring your relaxed face and sitting position."),
                                 kInfoMessageMs);
    else
        statusBar()->showMessage(tr("No face tracked: re-centred the avatar but kept the previous head calibration."),
                                 kInfoMessageMs);
}

void MainWindow::publishRemoteState()
{
    if (!m_remote)
        return;
    RemoteControl::State state;
    state.bodyMode = m_solverOptions.bodyMode;
    state.handTracking = m_seatedHands;
    state.camera = m_cameraState == CameraState::Running    ? QStringLiteral("running")
                   : m_cameraState == CameraState::Starting ? QStringLiteral("starting")
                                                            : QStringLiteral("stopped");
    m_remote->setState(state);
    m_extensions->setState(state);
}

void MainWindow::setCameraState(CameraState state)
{
    if (state != m_cameraState && state != CameraState::Starting)
        Accessibility::announce(this, state == CameraState::Running ? tr("Camera started.") : tr("Camera stopped."));
    m_cameraState = state;
    publishRemoteState();
    if (!m_startButton)
        return;
    m_startButton->setText(state == CameraState::Stopped ? tr("Start camera") : tr("Stop camera"));
    setLookIcon(m_startButton, state == CameraState::Stopped ? LookIcon::Camera : LookIcon::Stop);
    // A disabled button loses the focus to its neighbour; give it back, or the next Space presses that one.
    if (state == CameraState::Starting && m_startButton->hasFocus()) {
        m_startButton->setEnabled(false);
        m_focusAfterStart = QApplication::focusWidget();
    } else {
        m_startButton->setEnabled(state != CameraState::Starting);
    }
    if (state != CameraState::Starting) {
        if (m_focusAfterStart && m_focusAfterStart == QApplication::focusWidget())
            m_startButton->setFocus(Qt::OtherFocusReason);
        m_focusAfterStart = nullptr;
    }
    m_cameraCombo->setEnabled(state == CameraState::Stopped);
}

void MainWindow::reloadModels()
{
    m_modelsReady = false;
    m_deviceText.clear();
    m_statusLabel->setText(tr("Loading models…"));
    const auto poseModel = static_cast<PoseModel>(m_poseModelCombo->currentData().toInt());
    const auto device = static_cast<ExecutionDevice>(m_deviceCombo->currentData().toInt());
    TrackingWorker *worker = m_worker;
    QMetaObject::invokeMethod(worker, [worker, poseModel, device] { worker->loadModels(poseModel, device); },
                              Qt::QueuedConnection);
}

void MainWindow::setBodyMode(BodyMode mode)
{
    // Checking a button runs the toggled handler, which saves the choice and applies it.
    (mode == BodyMode::Seated ? m_seatedButton : m_fullBodyButton)->setChecked(true);
}

void MainWindow::setSeatedHands(bool on)
{
    m_seatedHands = on;
    QSettings().setValue(kSeatedHandsKey, on);
    applyOptions();
    statusBar()->showMessage(on ? tr("Hand tracking started.") : tr("Hand tracking stopped: the hands rest on the lap."),
                             kInfoMessageMs);
}

void MainWindow::applyOptions()
{
    m_solverOptions.mirror = m_mirrorCheck->isChecked();
    m_solverOptions.hands = m_handsCheck->isChecked();
    m_solverOptions.face = m_faceCheck->isChecked();
    m_solverOptions.bodyMode = m_seatedButton->isChecked() ? BodyMode::Seated : BodyMode::FullBody;
    m_solverOptions.legs = m_legsCheck->isChecked();
    // Seated never tracks the legs; leave the user's choice untouched for when they stand up again.
    m_legsCheck->setEnabled(m_solverOptions.bodyMode == BodyMode::FullBody);
    m_avatarWindow->setBodyMode(m_solverOptions.bodyMode);
    const bool seated = m_solverOptions.bodyMode == BodyMode::Seated;
    m_solverOptions.seatedHands = m_seatedHands;
    m_avatarWindow->setSeatedHands(m_seatedHands);
    m_seatedHandsButton->setVisible(seated);
    m_seatedHandsButton->setText(m_seatedHands ? tr("Stop hand tracking") : tr("Start hand tracking"));
    m_seatedHandsButton->setToolTip(seated ? tr("Seated: stop tracking your arms and hands (they rest on the lap), "
                                                "or start again. Ctrl+H works from any window.")
                                           : tr("Available in Seated mode."));
    m_solverOptions.moveRoot = m_moveRootCheck->isChecked();
    m_solverOptions.seatedLean = m_leanCheck->isChecked();
    m_leanCheck->setEnabled(seated);
    m_leanCheck->setToolTip(seated ? tr("Lean toward the camera or back in your chair and the avatar leans with you. "
                                        "Your normal sitting distance is measured when you start; Calibrate measures it again.")
                                   : tr("Available in Seated mode (Full body already follows your whole torso)."));
    m_solverOptions.ground = m_groundCheck->isChecked();
    m_solver.setSmoothing(static_cast<float>(m_smoothingSlider->value()) / 100.0f);
    m_preview->setMirrored(m_solverOptions.mirror);
    m_preview->setArmsShown(AvatarSolver::armsTracked(m_solverOptions)); // only draw what moves the avatar

    // Hand inference is skipped while seated hand tracking is stopped (saves GPU time).
    const PipelineOptions pipeline{m_solverOptions.hands && (!seated || m_seatedHands), m_solverOptions.face, seated};
    TrackingWorker *worker = m_worker;
    QMetaObject::invokeMethod(worker, [worker, pipeline] { worker->setOptions(pipeline); }, Qt::QueuedConnection);
    publishRemoteState();
}

void MainWindow::loadImageCorrectionForCamera()
{
    const QSettings settings;
    const QString key = imageCorrectionKey(m_cameraCombo->currentData().toByteArray());
    // Cameras without a saved choice get one automatic upside-down check.
    m_autoOrientationPending = !settings.contains(key);
    m_upsideDownFrames = 0;
    m_uprightFrames = 0;
    const int idx = m_imageCorrectionCombo->findData(settings.value(key, static_cast<int>(ImageCorrection::None)).toInt());
    {
        const QSignalBlocker blocker(m_imageCorrectionCombo); // loading is not a user choice: don't save it
        m_imageCorrectionCombo->setCurrentIndex(idx >= 0 ? idx : 0);
    }
    pushImageCorrection();
}

void MainWindow::applyImageCorrection()
{
    QSettings().setValue(imageCorrectionKey(m_cameraCombo->currentData().toByteArray()),
                         m_imageCorrectionCombo->currentData().toInt());
    m_autoOrientationPending = false;
    pushImageCorrection();
}

void MainWindow::pushImageCorrection()
{
    const auto correction = static_cast<ImageCorrection>(m_imageCorrectionCombo->currentData().toInt());
    TrackingWorker *worker = m_worker;
    QMetaObject::invokeMethod(worker, [worker, correction] { worker->setImageCorrection(correction); },
                              Qt::QueuedConnection);
    // Positions measured in the old orientation are meaningless now; re-centre the root.
    m_solver.resetRootReference();
}

void MainWindow::checkUpsideDown(const TrackingFrame &frame)
{
    if (!m_autoOrientationPending || !frame.pose)
        return;
    const auto &p = frame.pose->image;
    for (int i : {PoseIndex::LeftShoulder, PoseIndex::RightShoulder, PoseIndex::LeftHip, PoseIndex::RightHip}) {
        if (p[static_cast<size_t>(i)].visibility < kOrientationVisibility)
            return;
    }
    const float shouldersY = (p[PoseIndex::LeftShoulder].y + p[PoseIndex::RightShoulder].y) * 0.5f;
    const float hipsY = (p[PoseIndex::LeftHip].y + p[PoseIndex::RightHip].y) * 0.5f;
    if (shouldersY <= hipsY) {
        m_upsideDownFrames = 0;
        if (++m_uprightFrames >= kUprightFramesToStopChecking)
            m_autoOrientationPending = false; // image is upright; stop checking this session
        return;
    }
    if (++m_upsideDownFrames < kUpsideDownFramesToFlip)
        return;
    // Typical cause: a camera delivering bottom-up RGB frames without saying so -> vertical flip.
    m_imageCorrectionCombo->setCurrentIndex(m_imageCorrectionCombo->findData(static_cast<int>(ImageCorrection::FlipVertical)));
    statusBar()->showMessage(tr("The camera image was upside down, so it is now flipped (saved for this camera; "
                                "change it under Camera)."),
                             2 * kInfoMessageMs);
}

void MainWindow::applyVmcTarget()
{
    QString error;
    const bool ok = m_vmc->setTarget(m_vmcHostEdit->text(), static_cast<quint16>(m_vmcPortSpin->value()), &error);
    // Keep the invalid state visible on the field itself, not only in the status area.
    m_vmcHostEdit->setProperty("invalid", !ok);
    repolish(m_vmcHostEdit);
    if (ok) {
        clearError(ErrorSource::Vmc);
        return;
    }
    m_vmcCheck->setChecked(false);
    setError(ErrorSource::Vmc, tr("VMC output: %1").arg(error));
}

void MainWindow::onModelsLoaded(const QString &device)
{
    m_modelsReady = true;
    m_deviceText = device;
    qInfo("Tracking models loaded on %s", qPrintable(device));
    clearError(ErrorSource::Models);
    updateStatus();
}

void MainWindow::onModelLoadFailed(const QString &message)
{
    m_modelsReady = false;
    m_statusLabel->setText(tr("Tracking models are not loaded."));
    setError(ErrorSource::Models, tr("Could not load tracking models: %1").arg(message));
}

void MainWindow::setError(ErrorSource source, const QString &message)
{
    QString &slot = m_errors[static_cast<size_t>(source)];
    if (slot == message)
        return;
    slot = message;
    if (!message.isEmpty()) {
        qWarning("Shown to the user: %s", qPrintable(message));
        Accessibility::announce(this, message, Accessibility::Urgency::Assertive);
    }
    QStringList active;
    for (const QString &e : m_errors) {
        if (!e.isEmpty())
            active << e;
    }
    m_errorLabel->setText(active.join(QLatin1Char('\n')));
    m_errorBar->setVisible(!active.isEmpty());
}

void MainWindow::clearError(ErrorSource source)
{
    setError(source, QString());
}

void MainWindow::onFrameProcessed(const QImage &preview, const TrackingFrame &frame)
{
    if (m_cameraState == CameraState::Stopped)
        return; // a frame that was in flight when the camera stopped
    m_preview->setFrame(preview, frame);
    const qint64 now = m_clock.nsecsElapsed();
    const float dt = m_lastSolveNs ? static_cast<float>(now - m_lastSolveNs) / 1.0e9f : 1.0f / 30.0f;
    const HumanoidRig shown = m_rig;
    m_solver.solve(&frame, dt, m_solverOptions);
    m_rig = shown; // the skeleton view may be drawn before the next tick, which writes the whole rig again
    m_lastSolveNs = now;
    m_lastTimings = frame.timings;
    ++m_framesInWindow;
    checkUpsideDown(frame);
    if (frame.error.isEmpty())
        clearError(ErrorSource::Inference);
    else
        setError(ErrorSource::Inference, tr("Inference failed: %1").arg(frame.error));
}

void MainWindow::onTick()
{
    const qint64 now = m_clock.nsecsElapsed();
    const float dt = m_lastTickNs ? static_cast<float>(now - m_lastTickNs) / 1.0e9f : 0.0f;
    m_lastTickNs = now;

    // Without fresh frames, keep solving with "nothing tracked" so parts fade to the rest pose.
    if (now - m_lastSolveNs > kTrackingStale.count()) {
        m_solver.solve(nullptr, dt, m_solverOptions);
        m_lastSolveNs = now - kTrackingStale.count();
    }
    m_solver.setVoice(m_mic->isRunning() ? std::optional<VoiceState>(m_mic->voice()) : std::nullopt);
    m_solver.tick(dt);
    std::array<bool, kGateCount> tracked{};
    for (int i = 0; i < kGateCount; ++i)
        tracked[static_cast<size_t>(i)] = m_solver.gateWeight(static_cast<GatePart>(i)) > kGateShownActive;
    // Extensions change the rig itself: the solver writes all of it anew at the next tick, so nothing they do
    // finds its way into the tracking.
    const double time = static_cast<double>(now) / 1.0e9;
    Expressions shown = m_solver.expressions();
    m_extensions->publish(PoseStage::Tracked, m_rig, shown, tracked, time, m_solver.headOffset());
    m_extensions->applyOverrides(m_rig, shown, dt, m_solver.seatedAmount());
    m_extensions->publish(PoseStage::Final, m_rig, shown, tracked, time, m_solver.headOffset());
    if (m_mic->isRunning()) {
        const VoiceState &voice = m_mic->voice();
        m_micMeter->setValue(static_cast<int>(std::clamp((voice.loudnessDb - kMeterFloorDb) / -kMeterFloorDb, 0.0f, 1.0f) * 100.0f));
        const int style = voice.speaking ? 1 : 0;
        if (style != m_micMeterStyle) {
            m_micMeterStyle = style;
            m_micMeter->setProperty("active", style == 1);
            repolish(m_micMeter);
            m_micStateLabel->setText(style ? tr("\u25CF Voice detected") : tr("\u25CB Listening"));
        }
    }
    if (avatarPoppedOut())
        m_avatarWindow->updatePose(m_rig, shown, m_solver.seatedAmount(), dt);
    else if (m_viewStack->currentWidget() == m_avatarView)
        m_avatarView->updatePose(m_rig, shown, m_solver.seatedAmount(), dt);
    if (m_viewStack->currentWidget() == m_skeletonView)
        m_skeletonView->update();
    if (m_vmcCheck->isChecked())
        m_vmc->send(m_rig, shown, static_cast<float>(now) / 1.0e9f);

    if (now - m_fpsWindowStartNs > kStatusInterval.count()) {
        m_trackingFps = static_cast<float>(m_framesInWindow) * 1.0e9f / static_cast<float>(now - m_fpsWindowStartNs);
        m_framesInWindow = 0;
        m_fpsWindowStartNs = now;
        updateStatus();
    }
}

void MainWindow::updateStatus()
{
    for (int i = 0; i < kGateCount; ++i) {
        const int active = m_solver.gateWeight(static_cast<GatePart>(i)) > kGateShownActive ? 1 : 0;
        int &shown = m_gateShown[static_cast<size_t>(i)];
        if (active == shown)
            continue; // repolishing is not free; skip when nothing changed
        shown = active;
        QLabel *chip = m_gateLabels[static_cast<size_t>(i)];
        // Filled or hollow dot, so the state never depends on colour alone.
        chip->setText((active ? QStringLiteral("\u25CF ") : QStringLiteral("\u25CB ")) + tr(kGateNames[i]));
        chip->setAccessibleName(active ? tr("%1: tracking").arg(tr(kGateNames[i])) : tr("%1: not tracking").arg(tr(kGateNames[i])));
        chip->setProperty("chip", active ? QStringLiteral("on") : QStringLiteral("off"));
        repolish(chip);
    }
    if (!m_modelsReady)
        return;
    if (m_cameraState != CameraState::Running) {
        m_statusLabel->setText(tr("Models ready on %1. Start the camera to begin tracking.").arg(m_deviceText));
        return;
    }
    m_statusLabel->setText(tr("Tracking at %1 fps on %2\npose %3 ms · hands %4 ms · face %5 ms")
                               .arg(m_trackingFps, 0, 'f', 0)
                               .arg(m_deviceText)
                               .arg(m_lastTimings.poseMs, 0, 'f', 1)
                               .arg(m_lastTimings.handsMs, 0, 'f', 1)
                               .arg(m_lastTimings.faceMs, 0, 'f', 1));
}
