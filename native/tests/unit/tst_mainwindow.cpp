// The main window: every setting, opening avatars, the desktop window, and what it does with camera frames.
// The real camera and microphone are never opened: frames and sound are played into the window instead.
#include "TestSupport.h"

#include "app/AppControl.h"
#include "app/AppearanceDialog.h"
#include "app/AvatarView.h"
#include "app/AvatarWindow.h"
#include "app/CameraPreview.h"
#include "app/Language.h"
#include "app/MainWindow.h"
#include "app/SkeletonView.h"
#include "app/Theme.h"
#include "app/TrackingWorker.h"
#include "app/VowelCalibrationDialog.h"
#include "audio/MicrophoneInput.h"
#include "extensions/ExtensionManager.h"
#include "extensions/ExtensionServer.h"
#include "extensions/StoreDialog.h"
#include "output/VmcSender.h"

#include <QAccessible>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDesktopServices>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QNetworkDatagram>
#include <QProgressBar>
#include <QRegularExpression>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QShortcut>
#include <QSignalSpy>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTabBar>
#include <QUdpSocket>
#include <QWebSocket>
#include <QtEndian>

using namespace TestSupport;

class MainWindowTest : public QObject
{
    Q_OBJECT

public slots:
    void openedUrl(const QUrl &url) { m_openedUrls << url; }

private slots:
    void initTestCase();
    void init();
    void cleanupTestCase();

    void loadsTheModels();
    void switchesAreSaved_data();
    void switchesAreSaved();
    void slidersAreSaved();
    void trackingSwitchesReachTheSolver();
    void bodyModeAndHands();
    void shortcuts();
    void settingsPages();
    void themeAndLanguage();
    void textSizeKeys();
    void largeTextFits_data();
    void largeTextFits();
    void everyControlHasAName();
    void aboutButtons();

    void opensAvatars();
    void describesAvatars();
    void opensDroppedAvatars();
    void takesExtensions();
    void picksFilesAndColours();
    void popsTheAvatarOut();
    void comesToTheFront();

    void tracksCameraFrames();
    void fixesUpsideDownCameras();
    void correctsTheImage();
    void showsErrorsUntilTheyAreGone();
    void sendsVmc();
    void extensionsMoveTheAvatar();
    void extensionsUseEverySetting();
    void extensionsChangeSettings();
    void extensionsSeeTheStatus();
    void extensionsOpenAvatars();
    void extensionsArrangeTheAvatar();
    void extensionsManageExtensions();
    void extensionsOpenWindows();
    void refusesBadRequests_data();
    void refusesBadRequests();
    void movesTheMouthWithTheVoice();
    void calibratesVowels();
    void restoresTheSettings();

private:
    template <typename T>
    T *withText(const QString &text) const
    {
        for (T *w : m_window->findChildren<T *>()) {
            if (w->text() == text)
                return w;
        }
        qFatal("no control \"%s\"", qPrintable(text));
        std::abort(); // qFatal() does not return, but the compiler does not know
    }
    QString avatarFile(const char *name, const std::function<void(Glb &)> &change = {})
    {
        Glb glb = testVrm(false);
        if (change)
            change(glb);
        return glb.save(m_dir, QString::fromLatin1(name));
    }
    void answerMessageBox(const QString &buttonText);
    // What an extension that may manage the app gets for a request.
    const QJsonObject request(const char *name, const QJsonObject &arguments = {})
    {
        return m_window->carryOut(QStringLiteral("com.example.manager"), QString::fromLatin1(name), arguments);
    }
    QString refusal(const char *name, const QJsonObject &arguments = {}) // its code; empty if there is none
    {
        try {
            request(name, arguments);
        } catch (const AppControl::Problem &problem) {
            return problem.text.isEmpty() ? QStringLiteral("no text") : QString::fromLatin1(problem.code);
        }
        return {};
    }

    QTemporaryDir m_dir;
    std::unique_ptr<MainWindow> m_window;
    QList<QUrl> m_openedUrls;
};

void MainWindowTest::initTestCase()
{
    Theme::instance().install(*qApp);
    QDesktopServices::setUrlHandler(QStringLiteral("file"), this, "openedUrl"); // instead of opening folders
    m_window = std::make_unique<MainWindow>();
    m_window->show();
}

void MainWindowTest::init()
{
    // Every test starts with the camera off, standing, without an avatar on the desktop.
    m_window->stopCamera();
    m_window->setBodyMode(BodyMode::FullBody);
    m_window->bringAvatarBack();
}

void MainWindowTest::cleanupTestCase()
{
    m_window.reset();
    QDesktopServices::unsetUrlHandler(QStringLiteral("file"));
}

void MainWindowTest::answerMessageBox(const QString &buttonText)
{
    whenShown<QMessageBox>([buttonText](QMessageBox *box) {
        for (QAbstractButton *b : box->buttons()) {
            if (b->text() == buttonText) {
                b->click();
                return;
            }
        }
        box->reject();
        QTest::qFail("no such button", __FILE__, __LINE__);
    });
}

// ------------------------------------------------------------------ settings

void MainWindowTest::loadsTheModels()
{
    QTRY_VERIFY_WITH_TIMEOUT(m_window->m_modelsReady, 60000);
    QVERIFY(m_window->m_statusLabel->text().startsWith(QLatin1String("Models ready on ")));
    QVERIFY(!m_window->m_errorBar->isVisible());
    // The CPU instead of the graphics card.
    m_window->m_deviceCombo->setCurrentIndex(1);
    QVERIFY(!m_window->m_modelsReady);
    QTRY_VERIFY_WITH_TIMEOUT(m_window->m_modelsReady, 60000);
    QVERIFY(m_window->m_statusLabel->text().contains(QLatin1String("CPU")));
}

void MainWindowTest::switchesAreSaved_data()
{
    QTest::addColumn<QString>("label");
    QTest::addColumn<QString>("key");
    QTest::newRow("happy") << "Happy when you smile" << "face/happy";
    QTest::newRow("sad") << "Sad when you look sad" << "face/sad";
    QTest::newRow("eyes") << "Follow my eyes" << "face/eyes";
    QTest::newRow("glasses") << "I wear glasses" << "face/glasses";
    QTest::newRow("eyebrows") << "Track eyebrows" << "face/eyebrows";
    QTest::newRow("auto-blink") << "Auto-blink when not tracked" << "idle/autoBlink";
    QTest::newRow("breathing") << "Breathing" << "idle/breathing";
}

void MainWindowTest::switchesAreSaved()
{
    QFETCH(QString, label);
    QFETCH(QString, key);
    const std::map<QString, bool SolverOptions::*> options = {{"face/happy", &SolverOptions::happy}, {"face/sad", &SolverOptions::sad},
                                                              {"face/eyes", &SolverOptions::eyes}, {"face/glasses", &SolverOptions::glasses},
                                                              {"face/eyebrows", &SolverOptions::eyebrows}};
    const std::map<QString, bool IdleOptions::*> idle = {{"idle/autoBlink", &IdleOptions::autoBlink}, {"idle/breathing", &IdleOptions::breathing}};
    auto *toggle = withText<QCheckBox>(label);
    const bool before = toggle->isChecked();
    for (bool on : {!before, before}) {
        toggle->click();
        QCOMPARE(QSettings().value(key).toBool(), on);
        if (options.contains(key))
            QCOMPARE(m_window->m_solverOptions.*options.at(key), on);
        else
            QCOMPARE(m_window->m_idleOptions.*idle.at(key), on);
    }
}

void MainWindowTest::slidersAreSaved()
{
    auto slider = [this](const char *name) {
        for (QSlider *s : m_window->findChildren<QSlider *>()) {
            if (s->accessibleName() == QLatin1String(name))
                return s;
        }
        qFatal("no slider %s", name);
        std::abort(); // qFatal() does not return, but the compiler does not know
    };
    slider("Expression sensitivity")->setValue(150);
    QCOMPARE(QSettings().value(QStringLiteral("face/expressionStrength")).toInt(), 150);
    QCOMPARE(m_window->m_solverOptions.expressionStrength, 1.5f);
    slider("Eyebrow strength")->setValue(20);
    QCOMPARE(QSettings().value(QStringLiteral("face/eyebrowStrength")).toInt(), 20);
    QCOMPARE(m_window->m_solverOptions.eyebrowStrength, 0.2f);
    m_window->m_micSensitivity->setValue(80);
    QCOMPARE(QSettings().value(QStringLiteral("microphone/sensitivity")).toInt(), 80);
    m_window->m_smoothingSlider->setValue(70);
}

void MainWindowTest::trackingSwitchesReachTheSolver()
{
    const std::vector<std::pair<QCheckBox *, bool SolverOptions::*>> switches = {
        {m_window->m_mirrorCheck, &SolverOptions::mirror}, {m_window->m_handsCheck, &SolverOptions::hands}, {m_window->m_faceCheck, &SolverOptions::face},
        {m_window->m_legsCheck, &SolverOptions::legs}, {m_window->m_moveRootCheck, &SolverOptions::moveRoot}, {m_window->m_groundCheck, &SolverOptions::ground}};
    for (const auto &[toggle, field] : switches) {
        QVERIFY(toggle->isChecked());
        toggle->click();
        QVERIFY(!(m_window->m_solverOptions.*field));
        toggle->click();
        QVERIFY(m_window->m_solverOptions.*field);
    }
}

void MainWindowTest::bodyModeAndHands()
{
    QVERIFY(!m_window->m_seatedHandsButton->isVisibleTo(m_window.get()));
    m_window->m_seatedButton->click();
    QCOMPARE(m_window->m_solverOptions.bodyMode, BodyMode::Seated);
    QVERIFY(QSettings().value(QStringLiteral("tracking/seated")).toBool());
    QVERIFY(m_window->statusBar()->currentMessage().startsWith(QLatin1String("Seated")));
    QVERIFY(!m_window->m_legsCheck->isEnabled()); // the legs are never tracked while seated
    QVERIFY(m_window->m_leanCheck->isEnabled());
    QVERIFY(m_window->m_seatedHandsButton->isVisibleTo(m_window.get()));
    QCOMPARE(m_window->m_seatedHandsButton->text(), QStringLiteral("Stop hand tracking"));
    m_window->m_seatedHandsButton->click();
    QVERIFY(!m_window->m_solverOptions.seatedHands);
    QCOMPARE(m_window->m_seatedHandsButton->text(), QStringLiteral("Start hand tracking"));
    QVERIFY(!QSettings().value(QStringLiteral("tracking/seatedHands")).toBool());
    m_window->m_seatedHandsButton->click();
    m_window->m_fullBodyButton->click();
    QCOMPARE(m_window->m_solverOptions.bodyMode, BodyMode::FullBody);
    QVERIFY(m_window->m_legsCheck->isEnabled());
}

void MainWindowTest::shortcuts()
{
    auto press = [this](const char *keys) {
        for (QShortcut *s : m_window->findChildren<QShortcut *>()) {
            if (s->key() == QKeySequence(QLatin1String(keys)))
                emit s->activated();
        }
    };
    press("Ctrl+H");
    QVERIFY(m_window->statusBar()->currentMessage().contains(QLatin1String("works in Seated mode")));
    press("Ctrl+B");
    QCOMPARE(m_window->m_solverOptions.bodyMode, BodyMode::Seated);
    press("Ctrl+H");
    QVERIFY(!m_window->m_seatedHands);
    press("Ctrl+H");
    QVERIFY(m_window->m_seatedHands);
    press("Ctrl+B");
    QCOMPARE(m_window->m_solverOptions.bodyMode, BodyMode::FullBody);
    withText<QPushButton>(QStringLiteral("Calibrate"))->click();
    QVERIFY(m_window->statusBar()->currentMessage().startsWith(QLatin1String("No face tracked")));
}

void MainWindowTest::settingsPages()
{
    auto *tabs = m_window->findChild<QTabBar *>();
    QCOMPARE(tabs->count(), 6);
    for (int i = tabs->count() - 1; i >= 0; --i) {
        tabs->setCurrentIndex(i);
        QCOMPARE(QSettings().value(QStringLiteral("ui/settingsPage")).toInt(), i);
        QVERIFY(!m_window->grab().isNull());
    }
    // Buttons that do not fit side by side go below each other.
    m_window->resize(m_window->minimumSizeHint());
    QVERIFY(!m_window->grab().isNull());
    m_window->resize(1320, 860);
}

void MainWindowTest::themeAndLanguage()
{
    auto comboWith = [this](const QString &entry) {
        for (QComboBox *c : m_window->findChildren<QComboBox *>()) {
            if (c->findText(entry) >= 0)
                return c;
        }
        qFatal("no list with %s", qPrintable(entry));
        std::abort(); // qFatal() does not return, but the compiler does not know
    };
    withText<QPushButton>(QStringLiteral("Appearance"))->click();
    QVERIFY(m_window->m_appearance->isVisible());
    QComboBox *theme = comboWith(QStringLiteral("Dark"));
    theme->setCurrentText(QStringLiteral("Light"));
    QVERIFY(!Theme::instance().tokens().dark);
    theme->setCurrentText(QStringLiteral("Dark"));
    QVERIFY(Theme::instance().tokens().dark);
    m_window->m_appearance->close();

    // The language button has the name of the language on the screen and a globe, in every theme.
    auto *language = withText<QPushButton>(QStringLiteral("English"));
    QVERIFY(!language->icon().isNull());
    auto choose = [language](const QString &name) {
        for (QAction *action : language->menu()->actions()) {
            if (action->text() == name)
                return action->trigger();
        }
        qFatal("no language %s", qPrintable(name));
    };
    const QString key = QStringLiteral("general/language");
    for (const char *name : {"Português (Brasil)", "Español", "Français", "日本語", "简体中文"}) {
        QSettings().remove(key);
        answerMessageBox(QStringLiteral("Later"));
        choose(QString::fromUtf8(name));
        QTRY_VERIFY(QSettings().contains(key));
        QVERIFY(m_window->isVisible());
    }
    QCOMPARE(savedUiLanguage(), QStringLiteral("zh_CN"));
    choose(QStringLiteral("English")); // on the screen already: there is no question
    QTRY_COMPARE(savedUiLanguage(), QStringLiteral("en"));
    QCoreApplication::processEvents();
    QVERIFY(!QApplication::activeModalWidget());
    QSettings().remove(key);
    if (resolveUiLanguage(QString()) != currentUiLanguage())
        answerMessageBox(QStringLiteral("Later"));
    saveUiLanguage(QStringLiteral("es"));
    choose(QStringLiteral("Use Windows setting"));
    QTRY_VERIFY(!QSettings().contains(key));
}

void MainWindowTest::textSizeKeys()
{
    auto press = [this](const QKeySequence &keys) {
        for (QShortcut *s : m_window->findChildren<QShortcut *>()) {
            if (s->key() == keys)
                emit s->activated();
        }
    };
    Theme &theme = Theme::instance();
    theme.setTextSizePreference(100);
    press(QKeySequence(Qt::CTRL | Qt::Key_Plus));
    press(QKeySequence(Qt::CTRL | Qt::Key_Equal));
    QCOMPARE(theme.textSizePreference(), 125);
    QCOMPARE(m_window->statusBar()->currentMessage(), QStringLiteral("Text size: 125%"));
    press(QKeySequence(Qt::CTRL | Qt::Key_Minus));
    QCOMPARE(theme.textSizePreference(), 110);
    press(QKeySequence(Qt::CTRL | Qt::Key_0));
    QCOMPARE(theme.textSizePreference(), 0);
    press(QKeySequence(Qt::CTRL | Qt::Key_Comma));
    QVERIFY(m_window->m_appearance->isVisible());
    m_window->m_appearance->close();
}

void MainWindowTest::largeTextFits_data()
{
    QTest::addColumn<QString>("font");
    QTest::addColumn<int>("size");
    QTest::addColumn<QSize>("window");
    QTest::newRow("usual") << QString() << 100 << QSize(1320, 860);
    QTest::newRow("large") << QString() << 200 << QSize(1320, 860);
    QTest::newRow("large and wide") << QStringLiteral("Verdana") << 200 << QSize(1320, 860);
    QTest::newRow("large in a small window") << QString() << 200 << QSize(900, 700);
}

// No control is cut off at the edges of the bars or the settings pages.
void MainWindowTest::largeTextFits()
{
    QFETCH(QString, font);
    QFETCH(int, size);
    QFETCH(QSize, window);
    m_window->setBodyMode(BodyMode::Seated); // with the most buttons
    Theme::instance().setFontPreference(font);
    Theme::instance().setTextSizePreference(size);
    m_window->resize(window);
    auto *tabs = m_window->findChild<QTabBar *>();
    for (int page = 0; page < tabs->count(); ++page) {
        tabs->setCurrentIndex(page);
        QTest::qWait(20);
        for (QAbstractButton *b : m_window->findChildren<QAbstractButton *>()) {
            if (!b->isVisible() || b->window() != m_window.get() || qobject_cast<QTabBar *>(b->parentWidget()))
                continue;
            QVERIFY2(b->width() >= b->minimumSizeHint().width(), qPrintable(b->text()));
            QVERIFY2(b->parentWidget()->rect().contains(b->geometry()), qPrintable(b->text()));
        }
        for (QScrollArea *area : m_window->findChildren<QScrollArea *>()) {
            if (area->isVisible())
                QVERIFY2(area->widget()->width() <= area->viewport()->width(), qPrintable(area->accessibleName()));
        }
    }
    Theme::instance().setFontPreference(QString());
    Theme::instance().setTextSizePreference(0);
    m_window->resize(1320, 860);
}

// Whatever the Tab key reaches says what it is to a screen reader.
void MainWindowTest::everyControlHasAName()
{
    m_window->showAppearance();
    int controls = 0;
    for (const QWidget *widget : m_window->findChildren<QWidget *>()) {
        // Parts of a control (the open list of a drop-down, the field in a number box) go by the control's name.
        if (!(widget->focusPolicy() & Qt::TabFocus) || qobject_cast<const QComboBox *>(widget->parentWidget())
            || qobject_cast<const QAbstractSpinBox *>(widget->parentWidget()) || widget->inherits("QComboBoxListView"))
            continue;
        const QAccessibleInterface *accessible = QAccessible::queryAccessibleInterface(const_cast<QWidget *>(widget));
        QVERIFY(accessible);
        QVERIFY2(!accessible->text(QAccessible::Name).isEmpty(), widget->metaObject()->className());
        ++controls;
    }
    QVERIFY(controls > 40);
    m_window->m_appearance->close();
}

void MainWindowTest::aboutButtons()
{
    withText<QLabel>(QStringLiteral("Version 9.8.7"));
    m_openedUrls.clear();
    withText<QPushButton>(QStringLiteral("Licenses"))->click();
    withText<QPushButton>(QStringLiteral("Open log folder"))->click();
    QCOMPARE(m_openedUrls.size(), 2);
    QVERIFY(m_openedUrls[0].path().endsWith(QLatin1String("licenses/THIRD-PARTY-NOTICES.txt")));
    QVERIFY(m_openedUrls[1].path().endsWith(QLatin1String("/VMagicAllBody")));
}

// ------------------------------------------------------------------ avatars

void MainWindowTest::opensAvatars()
{
    QVERIFY(!m_window->openAvatar(m_dir.filePath(QStringLiteral("missing.vrm")), MainWindow::RememberAvatar::Yes));
    QVERIFY(m_window->m_errorBar->isVisible());
    QVERIFY(m_window->m_errorLabel->text().contains(QLatin1String("missing.vrm")));
    QVERIFY(!QSettings().contains(QStringLiteral("avatar/lastPath")));
    const QString path = avatarFile("one.vrm");
    QVERIFY(m_window->openAvatar(path, MainWindow::RememberAvatar::No));
    QVERIFY(!m_window->m_errorBar->isVisible());
    QVERIFY(!QSettings().contains(QStringLiteral("avatar/lastPath")));
    QVERIFY(m_window->openAvatar(path, MainWindow::RememberAvatar::Yes));
    QCOMPARE(QSettings().value(QStringLiteral("avatar/lastPath")).toString(), path);
    QCOMPARE(m_window->m_avatarLabel->text(), QStringLiteral("Test Avatar by Tester (VRM 1.0)"));
    QCOMPARE(m_window->m_viewStack->currentWidget(), m_window->m_avatarView);
    m_window->m_showSkeletonCheck->click();
    QCOMPARE(m_window->m_viewStack->currentWidget(), m_window->m_skeletonView);
    m_window->onTick();
    m_window->m_showSkeletonCheck->click();
    QCOMPARE(m_window->m_viewStack->currentWidget(), m_window->m_avatarView);
}

void MainWindowTest::describesAvatars()
{
    const QVariantList presets{"extensions", "VRMC_vrm", "expressions", "preset"};
    auto without = [&](const QStringList &names) {
        return [=](Glb &glb) {
            for (const QString &name : names)
                setJson(glb.json, presets + QVariantList{name}, QJsonObject());
            setJson(glb.json, {"extensions", "VRMC_vrm", "expressions", "custom"}, QJsonObject());
        };
    };
    m_window->openAvatar(avatarFile("full.vrm"), MainWindow::RememberAvatar::No);
    QVERIFY(m_window->m_moodLabel->text().contains(QLatin1String("happy and sad expressions")));
    QVERIFY(m_window->m_browLabel->text().contains(QLatin1String("Perfect Sync")));
    m_window->openAvatar(avatarFile("nosad.vrm", without({"sad"})), MainWindow::RememberAvatar::No);
    QVERIFY(m_window->m_moodLabel->text().contains(QLatin1String("no sad one")));
    QVERIFY(m_window->m_browLabel->text().contains(QLatin1String("no eyebrow shapes")));
    m_window->openAvatar(avatarFile("nohappy.vrm", without({"happy"})), MainWindow::RememberAvatar::No);
    QVERIFY(m_window->m_moodLabel->text().contains(QLatin1String("no happy one")));
    m_window->openAvatar(avatarFile("vroid.vrm", [&](Glb &glb) {
        without({"happy", "sad"})(glb);
        setJson(glb.json, {"meshes", 0, "extras", "targetNames", 0}, "Fcl_BRW_Angry");
    }), MainWindow::RememberAvatar::No);
    QVERIFY(m_window->m_moodLabel->text().contains(QLatin1String("no happy or sad")));
    QVERIFY(m_window->m_browLabel->text().contains(QLatin1String("VRoid")));
}

void MainWindowTest::opensDroppedAvatars()
{
    const QString path = avatarFile("dropped.vrm");
    auto offer = [this](const QList<QUrl> &urls) {
        QMimeData data;
        data.setUrls(urls);
        QDragEnterEvent enter(QPoint(50, 50), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
        enter.ignore();
        QApplication::sendEvent(m_window.get(), &enter);
        if (enter.isAccepted()) {
            QDropEvent drop(QPointF(50, 50), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(m_window.get(), &drop);
        }
        return enter.isAccepted();
    };
    QVERIFY(!offer({QUrl::fromLocalFile(QStringLiteral("C:/picture.png")), QUrl(QStringLiteral("https://example.com/a.vrm"))}));
    QVERIFY(offer({QUrl::fromLocalFile(path)}));
    QCOMPARE(m_window->m_avatarLabel->toolTip(), path);
}

// Building a window starts no extension; a package dropped on it leads to the Extensions page.
void MainWindowTest::takesExtensions()
{
    QVERIFY(!m_window->m_extensionManager->isStarted());
    QVERIFY(m_window->m_extensions->url().isEmpty());
    m_window->m_settingsTabs->setCurrentIndex(0);
    const QString path = m_dir.filePath(QStringLiteral("broken.VMABEXT"));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.close();
    QMimeData data;
    data.setUrls({QUrl::fromLocalFile(path)});
    QDragEnterEvent enter(QPoint(50, 50), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
    enter.ignore();
    QApplication::sendEvent(m_window.get(), &enter);
    QVERIFY(enter.isAccepted());
    bool asked = false;
    whenShown<QMessageBox>([&asked](QMessageBox *box) { asked = true; box->accept(); });
    QDropEvent drop(QPointF(50, 50), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(m_window.get(), &drop);
    QVERIFY(!asked); // the drop itself does not wait
    QTRY_VERIFY(asked);
    QCOMPARE(m_window->m_settingsTabs->currentIndex(), m_window->m_settingsTabs->count() - 1);
    m_window->m_settingsTabs->setCurrentIndex(0);
}

void MainWindowTest::picksFilesAndColours()
{
    const QString path = avatarFile("picked.vrm");
    whenShown<QFileDialog>([path](QFileDialog *dialog) {
        dialog->selectFile(path);
        dialog->findChild<QLineEdit *>(QStringLiteral("fileNameEdit"))->setText(QDir::toNativeSeparators(path));
        QMetaObject::invokeMethod(dialog, "accept");
    });
    withText<QPushButton>(QStringLiteral("Open VRM…"))->click();
    QCOMPARE(QFileInfo(m_window->m_avatarLabel->toolTip()), QFileInfo(path));
    whenShown<QFileDialog>([](QFileDialog *dialog) { dialog->reject(); });
    withText<QPushButton>(QStringLiteral("Open VRM…"))->click();
    QCOMPARE(QFileInfo(m_window->m_avatarLabel->toolTip()), QFileInfo(path));

    whenShown<QColorDialog>([](QColorDialog *dialog) {
        dialog->setCurrentColor(QColor(0, 200, 0));
        dialog->accept();
    });
    withText<QPushButton>(QStringLiteral("Background…"))->click();
    QCOMPARE(m_window->m_avatarView->backgroundColor(), QColor(0, 200, 0));
    QCOMPARE(QSettings().value(QStringLiteral("avatar/background")).value<QColor>(), QColor(0, 200, 0));
    whenShown<QColorDialog>([](QColorDialog *dialog) { dialog->reject(); });
    withText<QPushButton>(QStringLiteral("Background…"))->click();
    QCOMPARE(m_window->m_avatarView->backgroundColor(), QColor(0, 200, 0));
}

void MainWindowTest::popsTheAvatarOut()
{
    m_window->openAvatar(avatarFile("out.vrm"), MainWindow::RememberAvatar::No);
    m_window->m_popOutButton->click();
    QVERIFY(m_window->m_avatarWindow->isVisible());
    QVERIFY(m_window->m_avatarWindow->hasAvatar());
    QVERIFY(!m_window->m_avatarView->hasAvatar());
    QCOMPARE(m_window->m_viewStack->currentWidget(), m_window->m_poppedOutPage);
    QCOMPARE(m_window->m_popOutButton->text(), QStringLiteral("Bring avatar back"));
    m_window->onTick();
    m_window->showAvatarOnDesktop(); // already there
    // A new avatar goes where the old one is; choices from the window's menu reach the app.
    m_window->openAvatar(avatarFile("out2.vrm"), MainWindow::RememberAvatar::No);
    QVERIFY(m_window->m_avatarWindow->hasAvatar());
    emit m_window->m_avatarWindow->bodyModeRequested(BodyMode::Seated);
    QCOMPARE(m_window->m_solverOptions.bodyMode, BodyMode::Seated);
    m_window->m_popOutButton->click();
    QVERIFY(!m_window->m_avatarWindow->isVisible());
    QVERIFY(m_window->m_avatarView->hasAvatar());
    // If the desktop window cannot draw, the avatar comes back by itself.
    m_window->showAvatarOnDesktop();
    emit m_window->m_avatarWindow->renderFailed(QStringLiteral("no graphics"));
    QVERIFY(m_window->m_avatarView->hasAvatar());
    QVERIFY(m_window->m_errorLabel->text().contains(QLatin1String("no graphics")));
    m_window->openAvatar(avatarFile("out.vrm"), MainWindow::RememberAvatar::No);
    QVERIFY(!m_window->m_errorBar->isVisible());
}

void MainWindowTest::comesToTheFront()
{
    m_window->setWindowState(Qt::WindowMinimized);
    m_window->bringToFront();
    QVERIFY(!m_window->isMinimized());
    QVERIFY(m_window->isVisible());
}

// ------------------------------------------------------------------ camera, output, voice

void MainWindowTest::tracksCameraFrames()
{
    QImage picture(640, 360, QImage::Format_RGB888);
    picture.fill(Qt::darkBlue);
    const TrackingFrame person = standingPerson();
    m_window->onFrameProcessed(picture, person); // the camera is off: too late
    QCOMPARE(m_window->m_framesInWindow, 0);
    m_window->setCameraState(MainWindow::CameraState::Starting);
    QVERIFY(!m_window->m_startButton->isEnabled());
    m_window->setCameraState(MainWindow::CameraState::Running);
    QCOMPARE(m_window->m_startButton->text(), QStringLiteral("Stop camera"));
    QVERIFY(!m_window->m_cameraCombo->isEnabled());
    for (int i = 0; i < 40; ++i) {
        m_window->onFrameProcessed(picture, person);
        QTest::qWait(10);
    }
    QTRY_VERIFY(m_window->m_statusLabel->text().startsWith(QLatin1String("Tracking at ")));
    QVERIFY(m_window->m_statusLabel->text().contains(QLatin1String("pose 10.0 ms")));
    QCOMPARE(m_window->m_gateLabels[0]->accessibleName(), QStringLiteral("Torso: tracking"));
    withText<QPushButton>(QStringLiteral("Calibrate"))->click();
    QVERIFY(m_window->statusBar()->currentMessage().startsWith(QLatin1String("Calibrated")));

    TrackingFrame broken = person;
    broken.error = QStringLiteral("pose: out of memory");
    m_window->onFrameProcessed(picture, broken);
    QVERIFY(m_window->m_errorLabel->text().contains(QLatin1String("out of memory")));
    m_window->onFrameProcessed(picture, person);
    QVERIFY(!m_window->m_errorBar->isVisible());
    // No more frames: the avatar goes back to rest.
    QTRY_COMPARE_WITH_TIMEOUT(m_window->m_gateLabels[0]->accessibleName(), QStringLiteral("Torso: not tracking"), 10000);
    m_window->m_startButton->click(); // stops it
    QCOMPARE(m_window->m_cameraState, MainWindow::CameraState::Stopped);
}

void MainWindowTest::fixesUpsideDownCameras()
{
    const QImage picture(64, 36, QImage::Format_RGB888);
    auto reset = [this] {
        QSettings().remove(QStringLiteral("camera"));
        m_window->loadImageCorrectionForCamera();
        m_window->setCameraState(MainWindow::CameraState::Running);
    };
    auto play = [&](const TrackingFrame &frame, int times) {
        for (int i = 0; i < times; ++i)
            m_window->onFrameProcessed(picture, frame);
    };
    const TrackingFrame upright = standingPerson();
    TrackingFrame upsideDown = upright;
    turnUpsideDown(upsideDown);
    TrackingFrame unsure = upsideDown;
    unsure.pose->image[PoseIndex::LeftHip].visibility = 0.2f;
    auto correction = [this] { return static_cast<ImageCorrection>(m_window->m_imageCorrectionCombo->currentData().toInt()); };

    reset();
    play(unsure, 40);
    play(upsideDown, 14);
    QCOMPARE(correction(), ImageCorrection::None);
    play(upright, 1); // starts counting again
    play(upsideDown, 14);
    QCOMPARE(correction(), ImageCorrection::None);
    play(upsideDown, 1);
    QCOMPARE(correction(), ImageCorrection::FlipVertical);
    // Once the image is known to be upright, someone doing a handstand is left alone.
    reset();
    QCOMPARE(correction(), ImageCorrection::None);
    play(upright, 30);
    play(upsideDown, 40);
    QCOMPARE(correction(), ImageCorrection::None);
}

void MainWindowTest::correctsTheImage()
{
    m_window->m_imageCorrectionCombo->setCurrentIndex(1);
    m_window->m_imageCorrectionCombo->setCurrentIndex(0);
    m_window->m_imageCorrectionCombo->setCurrentIndex(1);
    m_window->loadImageCorrectionForCamera(); // remembered for this camera
    QCOMPARE(m_window->m_imageCorrectionCombo->currentIndex(), 1);
    QVERIFY(!m_window->m_autoOrientationPending);
    m_window->m_imageCorrectionCombo->setCurrentIndex(0);
    m_window->refreshCameraList();
    m_window->refreshMicrophoneList();
}

void MainWindowTest::showsErrorsUntilTheyAreGone()
{
    m_window->onModelLoadFailed(QStringLiteral("file is damaged"));
    QCOMPARE(m_window->m_statusLabel->text(), QStringLiteral("Tracking models are not loaded."));
    m_window->m_vmcHostEdit->setText(QStringLiteral("nonsense"));
    m_window->applyVmcTarget();
    QVERIFY(m_window->m_vmcHostEdit->property("invalid").toBool());
    const QString both = m_window->m_errorLabel->text();
    QVERIFY(both.contains(QLatin1String("file is damaged")) && both.contains(QLatin1String("nonsense")));
    m_window->onModelsLoaded(QStringLiteral("CPU"));
    QVERIFY(!m_window->m_errorLabel->text().contains(QLatin1String("damaged")));
    QVERIFY(m_window->m_errorBar->isVisible());
    m_window->m_vmcHostEdit->setText(QStringLiteral("127.0.0.1"));
    m_window->applyVmcTarget();
    QVERIFY(!m_window->m_errorBar->isVisible());
    emit m_window->m_vmc->sendFailed(QStringLiteral("network is down"));
    QVERIFY(m_window->m_errorLabel->text().contains(QLatin1String("network is down")));
    emit m_window->m_vmc->sendRecovered();
    emit m_window->m_mic->failed(QStringLiteral("unplugged"));
    QCOMPARE(m_window->m_errorLabel->text(), QStringLiteral("Microphone: unplugged"));
    m_window->applyMicrophone(); // it is switched off, so it cannot be a problem
    QVERIFY(!m_window->m_errorBar->isVisible());
}

void MainWindowTest::sendsVmc()
{
    QUdpSocket receiver;
    QVERIFY(receiver.bind(QHostAddress::LocalHost));
    m_window->m_vmcPortSpin->setValue(receiver.localPort());
    QTest::qWait(50);
    QVERIFY(!receiver.hasPendingDatagrams()); // not switched on yet
    m_window->m_vmcCheck->click();
    QTRY_VERIFY(receiver.hasPendingDatagrams());
    QVERIFY(receiver.receiveDatagram().data().contains("/VMC/Ext/"));
    m_window->m_vmcCheck->click();
    m_window->m_vmcPortSpin->setValue(VmcSender::kDefaultPort);
}

// What an extension does shows on the avatar and goes out over VMC, but never gets into the tracking.
void MainWindowTest::extensionsMoveTheAvatar()
{
    ExtensionServer &server = *m_window->m_extensions;
    QVERIFY(server.start(nullptr));
    ExtensionManifest manifest;
    manifest.id = QStringLiteral("com.example.wave");
    manifest.permissions = ExtensionPermission::PoseWrite;
    const auto remove = qScopeGuard([&] { server.removeExtension(manifest.id); });
    const QString token = server.addExtension(manifest, ExtensionPermission::PoseWrite);
    QWebSocket extension;
    QSignalSpy answers(&extension, &QWebSocket::textMessageReceived);
    extension.open(QUrl(server.url()));
    QTRY_COMPARE(extension.state(), QAbstractSocket::ConnectedState);
    extension.sendTextMessage(QStringLiteral(R"({"type":"hello","api":1,"token":"%1"})").arg(token));
    QTRY_COMPARE(answers.size(), 1);

    QUdpSocket receiver;
    QVERIFY(receiver.bind(QHostAddress::LocalHost));
    m_window->m_vmcPortSpin->setValue(receiver.localPort());
    m_window->m_vmcCheck->click();
    const auto stopVmc = qScopeGuard([&] {
        m_window->m_vmcCheck->click();
        m_window->m_vmcPortSpin->setValue(VmcSender::kDefaultPort);
    });
    float joy = -1.0f; // kept, as QTRY_COMPARE asks once more when it has seen what it wants
    const auto joySent = [&] { // the newest value of the "Joy" blend shape
        while (receiver.hasPendingDatagrams()) {
            const QByteArray data = receiver.receiveDatagram().data();
            const qsizetype name = data.indexOf(QByteArray("Joy\0", 4));
            if (name >= 0)
                joy = qFromBigEndian<float>(data.constData() + name + 4);
        }
        return joy;
    };
    const auto turn = [&] { // of the neck, in the rig
        return std::abs(m_window->m_rig.localRotation(Bone::Neck).z());
    };
    QTRY_VERIFY(turn() < 0.05f);
    QTRY_COMPARE(joySent(), 0.0f);
    extension.sendTextMessage(QStringLiteral(R"({"type":"setPose","bones":{"Neck":[0,0,1,0]},"holdMs":5000})"));
    extension.sendTextMessage(QStringLiteral(R"({"type":"setExpressions","values":{"happy":1},"holdMs":5000})"));
    QTRY_VERIFY(turn() > 0.99f);
    QTRY_COMPARE(joySent(), 1.0f);
    QCOMPARE(m_window->m_solver.expressions().happy, 0.0f);
    extension.abort(); // as if it had crashed: back to the tracked pose long before the hold ends
    QTRY_VERIFY_WITH_TIMEOUT(turn() < 0.05f, 1500);
    QTRY_COMPARE(joySent(), 0.0f);
}

// ------------------------------------------------------------------ extensions that manage the app

void MainWindowTest::extensionsUseEverySetting()
{
    const QJsonArray settings = request("getSettings")["settings"].toArray();
    QStringList keys, labels;
    for (const QJsonValue &setting : settings) {
        labels << setting["label"].toString();
        const QString key = setting["key"].toString();
        QVERIFY2(QRegularExpression(QStringLiteral("^[a-z][A-Za-z]+\\.[a-z][A-Za-z]+$")).match(key).hasMatch(), qPrintable(key));
        QVERIFY2(!keys.contains(key), qPrintable(key));
        keys << key;
        QVERIFY2(!setting["help"].toString().isEmpty(), qPrintable(key));
        if (setting["type"].toString() != QLatin1String("choice"))
            continue;
        QStringList values;
        for (const QJsonValue &option : setting["options"].toArray())
            values << option["value"].toString();
        QVERIFY2(setting["value"].isNull() || values.contains(setting["value"].toString()), qPrintable(key));
    }
    // Every control on the settings pages that keeps a value can be reached: a new one must be added too.
    const QStringList other{QStringLiteral("Full body"), QStringLiteral("Seated"), // tracking.bodyMode and
                            QStringLiteral("Track arms and hands"),                // tracking.seatedHands
                            QStringLiteral("Developer tools")};                    // only for people who make extensions
    int controls = 0;
    const QWidget *pages = m_window->m_settingsTabs->parentWidget();
    for (const QWidget *w : pages->findChildren<QWidget *>()) {
        const auto *button = qobject_cast<const QAbstractButton *>(w);
        if (!(button && button->isCheckable()) && !qobject_cast<const QSlider *>(w) && !qobject_cast<const QComboBox *>(w) && !qobject_cast<const QSpinBox *>(w))
            continue;
        const QString name = QAccessible::queryAccessibleInterface(const_cast<QWidget *>(w))->text(QAccessible::Name);
        ++controls;
        QVERIFY2(labels.contains(name) || other.contains(name), qPrintable(name));
    }
    QVERIFY(controls > 25);
}

void MainWindowTest::extensionsChangeSettings()
{
    const auto value = [this](const char *key) {
        for (const QJsonValue &setting : request("getSettings")["settings"].toArray()) {
            if (setting["key"].toString() == QLatin1String(key))
                return setting["value"];
        }
        return QJsonValue(QJsonValue::Undefined);
    };
    const auto change = [this](const QJsonObject &values) { return request("setSettings", {{"values", values}})["values"].toObject(); };
    const QJsonObject wanted{{"tracking.bodyMode", "seated"},      {"tracking.seatedHands", false},   {"tracking.smoothing", 70},
                             {"face.glasses", true},               {"idle.breathing", false},         {"avatar.background", "#102030"},
                             {"avatarWindow.seeThrough", false},   {"avatarWindow.alwaysOnTop", false}, {"appearance.lightOrDark", "dark"},
                             {"appearance.highContrast", true},    {"appearance.textSize", "150"},    {"appearance.language", "fr"},
                             {"output.vmcPort", 40000}};
    QJsonObject before;
    for (const QString &key : wanted.keys())
        before.insert(key, value(key.toLatin1()));
    QCOMPARE(change(wanted), wanted);
    QCOMPARE(m_window->m_solverOptions.bodyMode, BodyMode::Seated);
    QVERIFY(!m_window->m_solverOptions.seatedHands);
    QVERIFY(m_window->m_solverOptions.glasses);
    QVERIFY(!m_window->m_idleOptions.breathing);
    QCOMPARE(m_window->m_avatarView->backgroundColor(), QColor(0x10, 0x20, 0x30));
    QVERIFY(Theme::instance().highContrastPreference());
    QCOMPARE(savedUiLanguage(), QStringLiteral("fr"));
    QCOMPARE(m_window->m_vmcPortSpin->value(), 40000);
    QCOMPARE(change(before), before);
    QVERIFY(savedUiLanguage().isEmpty());

    // One wrong value, and nothing changes.
    QCOMPARE(refusal("setSettings", {{"values", QJsonObject{{"face.glasses", !before["face.glasses"].toBool()}, {"tracking.smoothing", 101}}}}),
             QStringLiteral("bad_value"));
    QCOMPARE(value("face.glasses"), before["face.glasses"]);
    QCOMPARE(refusal("setSettings", {{"values", QJsonObject{{"appearance.font", "No Such Font"}}}}), QStringLiteral("failed"));
}

void MainWindowTest::extensionsSeeTheStatus()
{
    QVERIFY(m_window->openAvatar(avatarFile("status.vrm"), MainWindow::RememberAvatar::No));
    const QJsonObject status = request("getStatus");
    QCOMPARE(status["app"].toString(), QCoreApplication::applicationVersion());
    QCOMPARE(status["camera"]["state"].toString(), QStringLiteral("stopped"));
    QCOMPARE(status["avatar"]["loaded"].toBool(), true);
    QVERIFY(status["avatar"]["description"].toString().contains(QLatin1String("Test Avatar")));
    QCOMPARE(status["avatarWindow"]["shown"].toBool(true), false);
    QCOMPARE(status["tracking"]["parts"].toObject().size(), kGateCount);
    QVERIFY(status["problems"].toArray().isEmpty());
    // Switching the camera off when it is off is fine. On would open the real one.
    QCOMPARE(request("setCamera", {{"on", false}})["camera"]["state"].toString(), QStringLiteral("stopped"));
    QCOMPARE(request("calibrate")["face"].toBool(true), false); // nobody there
}

void MainWindowTest::extensionsOpenAvatars()
{
    const QString path = avatarFile("asked.vrm");
    const QJsonObject avatar = request("openAvatar", {{"path", QDir::toNativeSeparators(path)}});
    QVERIFY(avatar["loaded"].toBool());
    QCOMPARE(QSettings().value(QStringLiteral("avatar/lastPath")).toString(), path);
    QFile broken(m_dir.filePath(QStringLiteral("broken.vrm")));
    QVERIFY(broken.open(QIODevice::WriteOnly) && broken.write("x") == 1);
    broken.close();
    QCOMPARE(refusal("openAvatar", {{"path", broken.fileName()}}), QStringLiteral("failed"));
    QCOMPARE(refusal("openAvatar", {{"path", m_dir.filePath(QStringLiteral("missing.vrm"))}}), QStringLiteral("failed"));
    // Looking at a network path would give the user's Windows login away.
    for (const char *other : {"//example.com/share/a.vrm", R"(\\example.com\share\a.vrm)", "a.vrm", "C:/Windows/notepad.exe", ""})
        QCOMPARE(refusal("openAvatar", {{"path", other}}), QStringLiteral("bad_value"));
    QVERIFY(m_window->openAvatar(path, MainWindow::RememberAvatar::No)); // also clears the error
}

void MainWindowTest::extensionsArrangeTheAvatar()
{
    QVERIFY(m_window->openAvatar(avatarFile("arranged.vrm"), MainWindow::RememberAvatar::No));
    const QJsonObject view = request("setView", {{"turn", 30}, {"zoom", 200}});
    QCOMPARE(view["turn"].toDouble(), 30.0);
    QCOMPARE(view["zoom"].toDouble(), 200.0);
    QCOMPARE(m_window->m_avatarView->camera().yawDeg, 30.0f);
    QCOMPARE(request("setView", {{"tilt", 10}})["turn"].toDouble(), 30.0); // the rest stays

    const QJsonObject shown = request("setAvatarWindow", {{"show", true}, {"width", 400}, {"height", 500}});
    QVERIFY(shown["shown"].toBool() && m_window->avatarPoppedOut());
    QCOMPARE(m_window->m_avatarWindow->size(), QSize(400, 500));
    QCOMPARE(refusal("setAvatarWindow", {{"x", 30000}}), QStringLiteral("bad_value"));
    QCOMPARE(m_window->m_avatarWindow->size(), QSize(400, 500));
    request("setView", {{"turn", -45}});
    QCOMPARE(m_window->m_avatarWindow->camera().yawDeg, -45.0f);
    request("reset", {{"what", "view"}});
    QCOMPARE(m_window->m_avatarWindow->camera().yawDeg, 0.0f);
    QVERIFY(!request("setAvatarWindow", {{"show", false}})["shown"].toBool(true));

    const QJsonObject picture = request("getPicture", {{"size", 200}});
    const QImage image = QImage::fromData(QByteArray::fromBase64(picture["png"].toString().toLatin1()));
    QCOMPARE(std::max(image.width(), image.height()), 200);
    QCOMPARE(image.width(), picture["width"].toInt());
}

void MainWindowTest::extensionsManageExtensions()
{
    QVERIFY(request("getExtensions")["extensions"].toArray().isEmpty()); // tst_extension_install has some
    QCOMPARE(refusal("setExtension", {{"id", "com.example.gone"}, {"on", true}}), QStringLiteral("bad_value"));
}

void MainWindowTest::extensionsOpenWindows()
{
    bool appearance = false;
    whenShown<AppearanceDialog>([&](AppearanceDialog *dialog) { appearance = true; dialog->close(); });
    request("showWindow", {{"name", "appearance"}});
    QVERIFY(!appearance); // the answer does not wait for the user
    QTRY_VERIFY(appearance);
    bool store = false;
    whenShown<StoreDialog>([&](StoreDialog *dialog) { store = true; dialog->close(); });
    request("showWindow", {{"name", "store"}});
    QTRY_VERIFY(store);
    QVERIFY(!m_window->m_mic->isRunning());
    QCOMPARE(refusal("showWindow", {{"name", "vowelCalibration"}}), QStringLiteral("failed"));
    QVERIFY(refusal("showWindow", {{"name", "main"}}).isEmpty());
    Theme::instance().setHighContrastPreference(true);
    request("reset", {{"what", "appearance"}});
    QVERIFY(!Theme::instance().highContrastPreference());
}

void MainWindowTest::refusesBadRequests_data()
{
    QTest::addColumn<QByteArray>("name");
    QTest::addColumn<QJsonObject>("arguments");
    const auto row = [](const char *title, const char *name, const QJsonObject &arguments = {}) { QTest::newRow(title) << QByteArray(name) << arguments; };
    row("unknown", "formatDisk");
    row("no values", "setSettings");
    row("unknown setting", "setSettings", {{"values", QJsonObject{{"nose.size", 1}}}});
    row("toggle as number", "setSettings", {{"values", QJsonObject{{"face.happy", 1}}}});
    row("half a step", "setSettings", {{"values", QJsonObject{{"tracking.smoothing", 1.5}}}});
    row("unknown choice", "setSettings", {{"values", QJsonObject{{"tracking.bodyMode", "lying"}}}});
    row("not a colour", "setSettings", {{"values", QJsonObject{{"avatar.background", "greenish"}}}});
    row("long text", "setSettings", {{"values", QJsonObject{{"appearance.font", QString(501, QLatin1Char('x'))}}}});
    row("camera without on", "setCamera");
    row("camera maybe", "setCamera", {{"on", "maybe"}});
    row("small window", "setAvatarWindow", {{"width", 10}});
    row("steep view", "setView", {{"tilt", 81}});
    row("zoom of text", "setView", {{"zoom", "a lot"}});
    row("huge picture", "getPicture", {{"size", 5000}});
    row("unknown window", "showWindow", {{"name", "kitchen"}});
    row("package without path", "showWindow", {{"name", "installExtension"}});
    row("unknown reset", "reset", {{"what", "everything"}});
}

void MainWindowTest::refusesBadRequests()
{
    QFETCH(const QByteArray, name);
    QFETCH(const QJsonObject, arguments);
    if (name == "setView")
        QVERIFY(m_window->openAvatar(avatarFile("bad.vrm"), MainWindow::RememberAvatar::No));
    QCOMPARE(refusal(name, arguments), QStringLiteral("bad_value"));
}

void MainWindowTest::movesTheMouthWithTheVoice()
{
    FakeMicrophone sound;
    m_window->m_mic->startFrom(&sound, voiceFormat());
    m_window->onTick();
    QCOMPARE(m_window->m_micStateLabel->text(), QStringLiteral("○ Listening"));
    for (int i = 0; i < 20; ++i) {
        sound.play(rawBytes(vowel(750, 1250, 130, voiceFormat().sampleRate(), 0.05f)));
        m_window->onTick();
        QTest::qWait(5);
    }
    QCOMPARE(m_window->m_micStateLabel->text(), QStringLiteral("● Voice detected"));
    QVERIFY(m_window->m_micMeter->value() > 20);
    QVERIFY(m_window->m_solver.expressions().aa > 0.1f);
    m_window->applyMicrophone(); // the switch is off
    QCOMPARE(m_window->m_micStateLabel->text(), QStringLiteral("Off"));
    QVERIFY(!m_window->m_mic->isRunning());
}

void MainWindowTest::calibratesVowels()
{
    auto *calibrate = withText<QPushButton>(QStringLiteral("Calibrate vowels…"));
    calibrate->click(); // needs a microphone first
    QVERIFY(m_window->statusBar()->currentMessage().contains(QLatin1String("pick your microphone first")));
    FakeMicrophone silence;
    m_window->m_mic->startFrom(&silence, voiceFormat());
    whenShown<VowelCalibrationDialog>([this](VowelCalibrationDialog *dialog) {
        new Singer(*m_window->m_mic, *dialog, false, dialog);
        auto *hurry = new QTimer(dialog); // presses each button as soon as it can be
        connect(hurry, &QTimer::timeout, dialog, [dialog] {
            for (QPushButton *b : dialog->findChildren<QPushButton *>()) {
                if (b->isEnabled() && (b->text() == QLatin1String("Start") || b->text() == QLatin1String("Use these vowels")))
                    b->click();
            }
        });
        hurry->start(10);
        QTimer::singleShot(30000, dialog, &QDialog::reject); // rather fail than hang
    });
    calibrate->click();
    QCOMPARE(m_window->m_micVowelsLabel->text(), QStringLiteral("Vowels: calibrated to your voice."));
    QVERIFY(m_window->m_mic->analyzer().hasPersonalVowels());
    QCOMPARE(QSettings().value(QStringLiteral("microphone/vowels")).toList().size(), VowelCount * VoiceAnalyzer::kGrid);
    m_window->m_mic->stop();
}

void MainWindowTest::restoresTheSettings()
{
    // As left by the tests above, plus some more; then the app starts again.
    const QString path = avatarFile("last.vrm");
    QSettings().setValue(QStringLiteral("avatar/lastPath"), path);
    QSettings().setValue(QStringLiteral("tracking/seated"), true);
    QSettings().setValue(QStringLiteral("tracking/seatedHands"), false);
    QSettings().setValue(QStringLiteral("face/glasses"), true);
    QSettings().setValue(QStringLiteral("microphone/enabled"), false);
    QSettings().setValue(QStringLiteral("microphone/sensitivity"), 33);
    QVERIFY(QSettings().contains(QStringLiteral("microphone/vowels")));
    m_window->close();
    m_window = std::make_unique<MainWindow>();
    m_window->show();
    QCOMPARE(m_window->m_solverOptions.bodyMode, BodyMode::Seated);
    QVERIFY(!m_window->m_solverOptions.seatedHands);
    QVERIFY(m_window->m_solverOptions.glasses);
    QCOMPARE(m_window->m_micSensitivity->value(), 33);
    QVERIFY(m_window->m_mic->analyzer().hasPersonalVowels());
    QTRY_VERIFY(m_window->m_avatarView->hasAvatar());
    QCOMPARE(m_window->m_avatarLabel->toolTip(), path);
    withText<QPushButton>(QStringLiteral("Use default vowels"))->click();
    QVERIFY(!m_window->m_mic->analyzer().hasPersonalVowels());
    QVERIFY(!QSettings().contains(QStringLiteral("microphone/vowels")));
}

VMAB_TEST_MAIN(MainWindowTest)
#include "tst_mainwindow.moc"
