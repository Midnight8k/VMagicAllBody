#pragma once

#include "app/AppControl.h"
#include "audio/VoiceAnalyzer.h"
#include "solver/AvatarSolver.h"
#include "solver/HumanoidRig.h"
#include "tracking/TrackingPipeline.h"
#include "tracking/TrackingTypes.h"

#include <QElapsedTimer>
#include <QImage>
#include <QJsonObject>
#include <QMainWindow>
#include <QMediaCaptureSession>
#include <QMediaDevices>
#include <QPointer>
#include <QThread>
#include <QTimer>

#include <array>
#include <functional>
#include <memory>

class AppearanceDialog;
class AvatarView;
class MicrophoneInput;
class QProgressBar;
class AvatarWindow;
class CameraPreview;
class ExtensionManager;
class ExtensionServer;
class ExtensionsPage;
class StoreDialog;
class QCamera;
class QStackedWidget;
class QTabBar;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSlider;
class QSpinBox;
class QVideoSink;
class SkeletonView;
class TrackingWorker;
class RemoteControl;
class VmcSender;

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;
    Q_DISABLE_COPY_MOVE(MainWindow)

    enum class RememberAvatar { Yes, No, };
    // Opens a .vrm; with RememberAvatar::Yes it is reopened on the next start.
    bool openAvatar(const QString &path, RememberAvatar remember);
    // Moves the loaded avatar into the transparent desktop window (no-op without an avatar).
    void showAvatarOnDesktop() { popOutAvatar(); }
    // Restores the window if it is minimised and puts it in front of the others.
    void bringToFront();
    // Reads the installed extensions and, with `run`, starts them. Only the first copy of the app calls this.
    void startExtensions(bool run);
    // Shows what the extension package asks for, and installs it if the user agrees.
    void installExtension(const QString &path);
    void showStore();

private slots:
    void startCamera();
    void stopCamera();
    void refreshCameraList();
    void reloadModels();
    void applyOptions();
    void setBodyMode(BodyMode mode);
    // Seated mode: start (true) or stop (false) tracking the arms and hands.
    void setSeatedHands(bool on);
    void calibrate();
    // Tells remote controls (the Stream Deck plugin) the current body mode, hand tracking and camera state.
    void publishRemoteState();
    void applyImageCorrection();
    void loadImageCorrectionForCamera();
    void applyVmcTarget();
    void onFrameProcessed(const QImage &preview, const TrackingFrame &frame);
    void onModelsLoaded(const QString &device);
    void onModelLoadFailed(const QString &message);
    void onTick();
    void openAvatarDialog();
    void chooseBackground();
    void showAppearance();
    void updateViewMode();
    void popOutAvatar();
    void bringAvatarBack();
    void refreshMicrophoneList();
    void applyMicrophone();
    void calibrateVowels();
    // Applies (and saves) calibrated vowels; std::nullopt goes back to the built-in ones.
    void setPersonalVowels(const std::optional<VoiceAnalyzer::VowelSet> &vowels);

protected:
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void closeEvent(QCloseEvent *event) override;

private:
    friend class MainWindowTest; // tests/unit: plays camera frames without opening the real camera

    enum class CameraState {
        Stopped,
        Starting,
        Running,
    };
    // Each source keeps at most one current error; it stays visible until that source recovers.
    enum class ErrorSource {
        Camera,
        Models,
        Inference,
        Vmc,
        Avatar,
        Microphone,
        Count,
    };

    QWidget *buildCommandBar();
    QPushButton *buildLanguageButton();
    // Saves the interface language (empty: the one of Windows) and offers the restart that it needs.
    void chooseLanguage(const QString &code);
    QWidget *buildStatusStrip();
    QWidget *buildSettings();
    bool avatarPoppedOut() const;
    void setCameraState(CameraState state);
    void updateStatus();
    void setError(ErrorSource source, const QString &message);
    void clearError(ErrorSource source);
    void pushImageCorrection();
    void checkUpsideDown(const TrackingFrame &frame);

    // For extensions that may manage the app (MainWindowRequests.cpp; the requests are in PROTOCOL.md).
    void addWindowSettings(); // those without a control of their own in the settings pages
    // Carries out one request of the extension `id`. Throws AppControl::Problem if it cannot.
    QJsonObject carryOut(const QString &id, const QString &name, const QJsonObject &arguments);
    QJsonObject statusForExtensions() const;
    QJsonObject openAvatarFor(const QJsonObject &arguments);
    QJsonObject arrangeAvatarWindow(const QJsonObject &arguments);
    QJsonObject turnView(const QJsonObject &arguments);
    QJsonObject takePicture(const QJsonObject &arguments);
    QJsonObject extensionsForExtensions() const;
    QJsonObject changeExtension(const QString &asking, const QJsonObject &arguments);
    void openWindowFor(const QJsonObject &arguments);
    void resetFor(const QJsonObject &arguments);
    void setBackground(const QColor &colour);

    AppControl m_control;
    HumanoidRig m_rig;
    AvatarSolver m_solver = AvatarSolver(m_rig); // declared after m_rig, which it references
    SolverOptions m_solverOptions;
    IdleOptions m_idleOptions;

    QThread m_trackingThread;
    TrackingWorker *m_worker = nullptr; // owned by m_trackingThread (deleteLater on finish)
    QMediaDevices m_mediaDevices;
    QMediaCaptureSession m_captureSession;
    QCamera *m_camera = nullptr;
    QVideoSink *m_videoSink = nullptr;
    VmcSender *m_vmc = nullptr;
    RemoteControl *m_remote = nullptr;
    ExtensionServer *m_extensions = nullptr;
    ExtensionManager *m_extensionManager = nullptr;
    ExtensionsPage *m_extensionsPage = nullptr;
    StoreDialog *m_store = nullptr; // made when it is first opened
    QTabBar *m_settingsTabs = nullptr;
    std::shared_ptr<std::function<void(int)>> m_remoteListen; // retries listening while the port is busy
    MicrophoneInput *m_mic = nullptr;
    QCheckBox *m_micCheck = nullptr;
    QComboBox *m_micCombo = nullptr;
    QProgressBar *m_micMeter = nullptr;
    QSlider *m_micSensitivity = nullptr;
    QLabel *m_micVowelsLabel = nullptr;
    QPushButton *m_micDefaultVowelsButton = nullptr;
    int m_micMeterStyle = -1; // 0 quiet, 1 speaking; avoids restyling every tick
    CameraState m_cameraState = CameraState::Stopped;
    QPointer<QWidget> m_focusAfterStart; // where the focus went when the start button was disabled
    AppearanceDialog *m_appearance = nullptr; // made when first shown; a child of this window

    QTimer m_tickTimer;
    QElapsedTimer m_clock;
    qint64 m_lastTickNs = 0;
    qint64 m_lastSolveNs = 0;
    qint64 m_fpsWindowStartNs = 0;
    int m_framesInWindow = 0;
    float m_trackingFps = 0.0f;
    StageTimings m_lastTimings;
    QString m_deviceText;
    bool m_modelsReady = false;
    bool m_autoOrientationPending = false;
    int m_upsideDownFrames = 0;
    int m_uprightFrames = 0;

    SkeletonView *m_skeletonView = nullptr;
    AvatarView *m_avatarView = nullptr;
    // Separate top-level (no parent) so it stays on the desktop when the main window is minimised.
    std::unique_ptr<AvatarWindow> m_avatarWindow;
    QWidget *m_poppedOutPage = nullptr;
    QPushButton *m_popOutButton = nullptr;
    QStackedWidget *m_viewStack = nullptr;
    QLabel *m_avatarLabel = nullptr;
    QLabel *m_browLabel = nullptr; // which eyebrow shapes the loaded avatar has
    QLabel *m_moodLabel = nullptr; // whether the loaded avatar has happy and sad expressions
    QCheckBox *m_showSkeletonCheck = nullptr;
    CameraPreview *m_preview = nullptr;
    QComboBox *m_cameraCombo = nullptr;
    QComboBox *m_imageCorrectionCombo = nullptr;
    QPushButton *m_startButton = nullptr;
    QComboBox *m_poseModelCombo = nullptr;
    QComboBox *m_deviceCombo = nullptr;
    QPushButton *m_fullBodyButton = nullptr;
    QPushButton *m_seatedButton = nullptr;
    QPushButton *m_seatedHandsButton = nullptr;
    bool m_seatedHands = true;
    QCheckBox *m_mirrorCheck = nullptr;
    QCheckBox *m_handsCheck = nullptr;
    QCheckBox *m_faceCheck = nullptr;
    QCheckBox *m_legsCheck = nullptr;
    QCheckBox *m_moveRootCheck = nullptr;
    QCheckBox *m_leanCheck = nullptr;
    QCheckBox *m_groundCheck = nullptr;
    QSlider *m_smoothingSlider = nullptr;
    QCheckBox *m_vmcCheck = nullptr;
    QLineEdit *m_vmcHostEdit = nullptr;
    QSpinBox *m_vmcPortSpin = nullptr;
    QLabel *m_statusLabel = nullptr;
    QLabel *m_errorLabel = nullptr;
    QWidget *m_errorBar = nullptr;
    QLabel *m_micStateLabel = nullptr;
    std::array<QString, static_cast<size_t>(ErrorSource::Count)> m_errors{};
    std::array<QLabel *, kGateCount> m_gateLabels{};
    std::array<int, kGateCount> m_gateShown = [] { // 1 tracking, 0 not, -1 not shown yet
        std::array<int, kGateCount> a{};
        a.fill(-1); // forces the first update
        return a;
    }();
};
