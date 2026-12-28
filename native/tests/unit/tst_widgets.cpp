// The app's own widgets, theme and style, the avatar view, the desktop avatar window and the vowel dialog.
#include "TestSupport.h"

#include "app/Accessibility.h"
#include "app/AppearanceDialog.h"
#include "app/AvatarView.h"
#include "app/AvatarWindow.h"
#include "app/CameraPreview.h"
#include "app/DropDown.h"
#include "app/FlowLayout.h"
#include "app/ModernStyle.h"
#include "app/SkeletonView.h"
#include "app/Theme.h"
#include "app/ToggleSwitch.h"
#include "app/VowelCalibrationDialog.h"
#include "audio/MicrophoneInput.h"
#include "avatar/VrmAvatar.h"

#include <QAccessible>
#include <QBuffer>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QSettings>
#include <QSignalSpy>
#include <QStyleHints>
#include <QStyleOption>
#include <QToolTip>
#include <QWheelEvent>

#include <algorithm>

using namespace TestSupport;

namespace {

void wheel(QWidget &widget, int steps, Qt::KeyboardModifiers modifiers = Qt::NoModifier, bool sideways = false)
{
    const QPointF at(widget.width() / 2.0, widget.height() / 2.0);
    const QPoint delta = sideways ? QPoint(120 * steps, 0) : QPoint(0, 120 * steps);
    QWheelEvent event(at, widget.mapToGlobal(at), QPoint(), delta, Qt::NoButton, modifiers, Qt::NoScrollPhase, false);
    QApplication::sendEvent(&widget, &event);
}

void drag(QWidget &widget, Qt::MouseButton button, const QPoint &by)
{
    const QPoint from = widget.rect().center();
    QMouseEvent press(QEvent::MouseButtonPress, from, widget.mapToGlobal(QPointF(from)), button, button, Qt::NoModifier);
    QApplication::sendEvent(&widget, &press);
    QMouseEvent move(QEvent::MouseMove, from + by, widget.mapToGlobal(QPointF(from + by)), Qt::NoButton, button, Qt::NoModifier);
    QApplication::sendEvent(&widget, &move);
    QMouseEvent release(QEvent::MouseButtonRelease, from + by, widget.mapToGlobal(QPointF(from + by)), button, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&widget, &release);
}

QImage picture(QWidget &widget) { return widget.grab().toImage().convertToFormat(QImage::Format_ARGB32); }

int countPixels(const QImage &image, const std::function<bool(const QColor &)> &wanted)
{
    int n = 0;
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x)
            n += wanted(image.pixelColor(x, y)) ? 1 : 0;
    return n;
}

bool near(const QColor &a, const QColor &b)
{
    return std::abs(a.red() - b.red()) + std::abs(a.green() - b.green()) + std::abs(a.blue() - b.blue()) < 24;
}

QAction *findAction(QMenu *menu, const QString &text)
{
    for (QAction *action : menu->findChildren<QAction *>() + menu->actions()) {
        if (action->text().startsWith(text))
            return action;
    }
    return nullptr;
}

} // namespace

class WidgetsTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase() { Theme::instance().install(*qApp); }

    void themeIsReadable_data();
    void themeIsReadable();
    void themeRemembersTheChoice();
    void themeChangesFontAndTextSize();
    void themeStepsTheTextSize();
    void appearanceDialogChangesTheApp();
    void appearanceDialogOffersReadableFonts();
    void styleDrawsIndicators();
    void styleDrawsArrowsAndFocus();
    void styleKeepsMouseFocusAway();

    void toggleSwitchSwitches();
    void toggleSwitchWrapsItsLabel();
    void skeletonTurnsAndZooms();
    void keyboardTurnsAndZooms();
    void previewDrawsLandmarks();
    void previewMirrors();
    void dropDownHasAnArrow();
    void flowLayoutWraps();
    void picturesHaveNames();
    void keyboardShowsToolTips();
    void announcesMessages();

    void avatarViewDrawsAndMoves();
    void avatarViewHandsTheAvatarOver();
    void avatarWindowDraws();
    void avatarWindowKeepsItsPlace();
    void avatarWindowMenu_data();
    void avatarWindowMenu();
    void avatarWindowKeysAndWheel();
    void avatarWindowReturnsInsteadOfClosing();

    void vowelDialogRecordsFiveVowels();
    void vowelDialogWarnsAboutAlikeVowels();
    void vowelDialogNoticesAStoppedMicrophone();

private:
    std::unique_ptr<VrmAvatar> avatar()
    {
        QString error;
        std::unique_ptr<VrmAvatar> a = VrmAvatar::load(testVrm(false).save(m_dir, QStringLiteral("a.vrm")), &error);
        if (!a)
            qFatal("%s", qPrintable(error));
        return a;
    }
    QTemporaryDir m_dir;
};

// ------------------------------------------------------------------ theme and style

void WidgetsTest::themeIsReadable_data()
{
    QTest::addColumn<int>("scheme");
    QTest::addColumn<bool>("highContrast");
    QTest::newRow("light") << static_cast<int>(Qt::ColorScheme::Light) << false;
    QTest::newRow("dark") << static_cast<int>(Qt::ColorScheme::Dark) << false;
    QTest::newRow("light, high contrast") << static_cast<int>(Qt::ColorScheme::Light) << true;
    QTest::newRow("dark, high contrast") << static_cast<int>(Qt::ColorScheme::Dark) << true;
}

void WidgetsTest::themeIsReadable()
{
    QFETCH(int, scheme);
    QFETCH(bool, highContrast);
    if (Theme::windowsHighContrast())
        QSKIP("A Windows contrast theme is on: its colours are used instead");
    Theme &theme = Theme::instance();
    QSignalSpy changed(&theme, &Theme::changed);
    theme.setColorSchemePreference(static_cast<Qt::ColorScheme>(scheme));
    theme.setHighContrastPreference(highContrast);
    QVERIFY(!changed.isEmpty());
    const ThemeTokens &t = theme.tokens();
    QCOMPARE(t.dark, scheme == static_cast<int>(Qt::ColorScheme::Dark));
    QCOMPARE(t.highContrast, highContrast);
    const double enough = highContrast ? 7.0 : 4.5; // WCAG AAA and AA
    for (const QColor &text : {t.textPrimary, t.textSecondary, t.accentFill, t.successForeground, t.criticalForeground}) {
        QVERIFY2(Theme::contrast(text, t.cardBackground) >= enough, qPrintable(text.name()));
        QVERIFY2(Theme::contrast(text, t.solidBackgroundBase) >= enough, qPrintable(text.name()));
    }
    for (const QColor &fill : {t.controlFill, t.controlFillHover, t.controlFillPressed, t.subtleFillHover, t.criticalBackground})
        QVERIFY2(Theme::contrast(t.textPrimary, fill) >= enough, qPrintable(fill.name()));
    for (const QColor &fill : {t.accentFill, t.accentFillHover, t.accentFillPressed})
        QVERIFY2(Theme::contrast(t.textOnAccent, fill) >= enough, qPrintable(fill.name()));
    QVERIFY(Theme::contrast(t.controlStroke, t.cardBackground) >= 3.0);
    QVERIFY(Theme::contrast(t.focusStroke, t.cardBackground) >= 3.0);
    QVERIFY(Theme::contrast(t.viewportText, t.viewportBackground) >= enough);
    for (const QColor &bone : {t.boneLeft, t.boneRight, t.boneCentre, t.faceDirection})
        QVERIFY2(Theme::contrast(bone, t.viewportBackground) >= 3.0, qPrintable(bone.name()));
    QCOMPARE(QApplication::palette().color(QPalette::WindowText), t.textPrimary);
    QVERIFY(!qApp->styleSheet().contains(QLatin1String("{{"))); // every placeholder was filled in
    QCOMPARE(Theme::contrast(Qt::black, Qt::white), 21.0);
    theme.setHighContrastPreference(false);
}

void WidgetsTest::themeRemembersTheChoice()
{
    Theme &theme = Theme::instance();
    theme.setColorSchemePreference(Qt::ColorScheme::Light);
    QCOMPARE(QSettings().value(QStringLiteral("ui/colorScheme")).toInt(), static_cast<int>(Qt::ColorScheme::Light));
    theme.install(*qApp); // as at the next start
    QCOMPARE(theme.colorSchemePreference(), Qt::ColorScheme::Light);
    QVERIFY(!theme.tokens().dark);
    theme.setColorSchemePreference(Qt::ColorScheme::Dark);
}

void WidgetsTest::themeChangesFontAndTextSize()
{
    Theme &theme = Theme::instance();
    const QString usual = QApplication::font().family();
    QCOMPARE(usual, Theme::defaultFontFamily());
    QLabel caption(QStringLiteral("Caption"));
    caption.setProperty("role", QStringLiteral("caption"));
    caption.ensurePolished();

    theme.setFontPreference(QStringLiteral("Verdana"));
    theme.setTextSizePreference(150);
    QCOMPARE(QApplication::font().family(), QStringLiteral("Verdana"));
    QCOMPARE(QApplication::font().pointSizeF(), TypeScale::body * 1.5);
    caption.ensurePolished();
    QCOMPARE(caption.font().family(), QStringLiteral("Verdana"));
    QVERIFY(std::abs(caption.font().pointSizeF() - TypeScale::caption * 1.5) < 0.1);

    theme.install(*qApp); // as at the next start
    QCOMPARE(theme.fontPreference(), QStringLiteral("Verdana"));
    QCOMPARE(theme.textSizePreference(), 150);
    // A font that was uninstalled since.
    theme.setFontPreference(QStringLiteral("No Such Font"));
    QCOMPARE(QApplication::font().family(), usual);
    theme.setTextSizePreference(5000);
    QCOMPARE(theme.textSizePreference(), Theme::kMaxTextSize);

    theme.setHighContrastPreference(true);
    theme.resetPreferences();
    QCOMPARE(QApplication::font().family(), usual);
    QCOMPARE(theme.textScale(), Theme::windowsTextSize() / 100.0);
    QVERIFY(!theme.highContrastPreference());
    QCOMPARE(theme.colorSchemePreference(), Qt::ColorScheme::Unknown);
    for (const char *key : {"ui/font", "ui/textSize", "ui/highContrast", "ui/colorScheme"})
        QVERIFY2(!QSettings().contains(QLatin1String(key)), key);
    theme.setColorSchemePreference(Qt::ColorScheme::Dark);
}

void WidgetsTest::themeStepsTheTextSize()
{
    Theme &theme = Theme::instance();
    theme.setTextSizePreference(100);
    theme.stepTextSize(-1); // the smallest already
    QCOMPARE(theme.textSizePreference(), 100);
    QList<int> sizes;
    for (int i = 0; i < 7; ++i) {
        theme.stepTextSize(1);
        sizes << theme.textSizePreference();
    }
    QCOMPARE(sizes, QList<int>({110, 125, 150, 175, 200, 200, 200}));
    theme.setTextSizePreference(140); // between two steps
    theme.stepTextSize(-1);
    QCOMPARE(theme.textSizePreference(), 125);
    theme.setTextSizePreference(0);
}

void WidgetsTest::appearanceDialogChangesTheApp()
{
    Theme &theme = Theme::instance();
    AppearanceDialog dialog;
    dialog.show();
    auto listWith = [&dialog](const QString &entry) {
        for (QComboBox *c : dialog.findChildren<QComboBox *>()) {
            if (c->findText(entry) >= 0)
                return c;
        }
        qFatal("no list with %s", qPrintable(entry));
        std::abort(); // qFatal() does not return, but the compiler does not know
    };
    listWith(QStringLiteral("Light"))->setCurrentText(QStringLiteral("Light"));
    QCOMPARE(theme.colorSchemePreference(), Qt::ColorScheme::Light);
    listWith(QStringLiteral("Verdana"))->setCurrentText(QStringLiteral("Verdana"));
    QCOMPARE(QApplication::font().family(), QStringLiteral("Verdana"));
    const int before = dialog.width();
    listWith(QStringLiteral("150%"))->setCurrentText(QStringLiteral("150%"));
    QCOMPARE(theme.textScale(), 1.5);
    QTRY_VERIFY(dialog.width() > before); // it grows with the text
    dialog.findChild<QCheckBox *>()->click();
    QVERIFY(theme.highContrastPreference());
    // Changes made elsewhere (Ctrl+Plus) show up.
    theme.stepTextSize(1);
    QCOMPARE(listWith(QStringLiteral("150%"))->currentText(), QStringLiteral("175%"));
    for (QPushButton *b : dialog.findChildren<QPushButton *>()) {
        if (b->text() == QLatin1String("Reset"))
            b->click();
    }
    QCOMPARE(theme.colorSchemePreference(), Qt::ColorScheme::Unknown);
    QVERIFY(theme.fontPreference().isEmpty());
    QCOMPARE(theme.textSizePreference(), 0);
    QVERIFY(!dialog.findChild<QCheckBox *>()->isChecked());
    theme.setColorSchemePreference(Qt::ColorScheme::Dark);
}

void WidgetsTest::appearanceDialogOffersReadableFonts()
{
    const QStringList readable = AppearanceDialog::readableFonts();
    const QStringList others = AppearanceDialog::otherFonts();
    QVERIFY(readable.contains(QLatin1String("Verdana")));
    for (const char *symbols : {"Wingdings", "Webdings", "Marlett", "Symbol"})
        QVERIFY2(!others.contains(QLatin1String(symbols)), symbols);
    for (const QString &family : others)
        QVERIFY2(!readable.contains(family) && family != Theme::defaultFontFamily(), qPrintable(family)); // each only once
}

void WidgetsTest::styleDrawsIndicators()
{
    const ModernStyle style;
    const ThemeTokens &t = Theme::instance().tokens();
    auto drawn = [&](QStyle::PrimitiveElement element, QStyle::State state) {
        QImage image(20, 20, QImage::Format_ARGB32);
        image.fill(t.cardBackground);
        QPainter painter(&image);
        QStyleOption option;
        option.rect = image.rect();
        option.state = state;
        style.drawPrimitive(element, &option, &painter);
        painter.end();
        return image;
    };
    for (QStyle::PrimitiveElement element : {QStyle::PE_IndicatorCheckBox, QStyle::PE_IndicatorRadioButton}) {
        const QImage off = drawn(element, QStyle::State_Enabled | QStyle::State_Off);
        const QImage on = drawn(element, QStyle::State_Enabled | QStyle::State_On);
        const QImage disabled = drawn(element, QStyle::State_On);
        auto accent = [&](const QColor &c) { return near(c, t.accentFill); };
        QCOMPARE(countPixels(off, accent), 0);
        QVERIFY(countPixels(on, accent) > 100);
        QCOMPARE(countPixels(disabled, accent), 0);
    }
    const QImage partly = drawn(QStyle::PE_IndicatorCheckBox, QStyle::State_Enabled | QStyle::State_NoChange);
    QVERIFY(partly != drawn(QStyle::PE_IndicatorCheckBox, QStyle::State_Enabled | QStyle::State_On));
    QCOMPARE(style.pixelMetric(QStyle::PM_IndicatorWidth), 20);
    QCOMPARE(style.styleHint(QStyle::SH_ComboBox_AllowWheelScrolling), 0);
}

void WidgetsTest::styleDrawsArrowsAndFocus()
{
    const ModernStyle style;
    QList<QImage> images;
    for (QStyle::PrimitiveElement element : {QStyle::PE_IndicatorArrowDown, QStyle::PE_IndicatorArrowUp, QStyle::PE_IndicatorArrowLeft,
                                             QStyle::PE_IndicatorArrowRight, QStyle::PE_FrameFocusRect}) {
        QImage image(24, 24, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        QStyleOption option;
        option.rect = image.rect();
        option.state = QStyle::State_Enabled;
        style.drawPrimitive(element, &option, &painter);
        painter.end();
        QVERIFY(countPixels(image, [](const QColor &c) { return c.alpha() > 100; }) > 5);
        QVERIFY(!images.contains(image)); // each looks different
        images << image;
    }
    QCOMPARE(images[0].flipped(Qt::Vertical).pixelColor(12, 12).alpha() > 0, images[1].pixelColor(12, 12).alpha() > 0);
}

void WidgetsTest::styleKeepsMouseFocusAway()
{
    QPushButton button(QStringLiteral("b"));
    QComboBox combo;
    button.ensurePolished();
    combo.ensurePolished();
    QCOMPARE(button.focusPolicy(), Qt::TabFocus);
    QCOMPARE(combo.focusPolicy(), Qt::TabFocus);
}

// ------------------------------------------------------------------ small widgets

void WidgetsTest::toggleSwitchSwitches()
{
    ToggleSwitch toggle(QStringLiteral("Track eyebrows"));
    toggle.resize(toggle.sizeHint());
    const QImage off = picture(toggle);
    toggle.show();
    QSignalSpy toggled(&toggle, &QCheckBox::toggled);
    QTest::mouseClick(&toggle, Qt::LeftButton, Qt::NoModifier, QPoint(toggle.width() - 6, toggle.height() / 2)); // on the label
    QCOMPARE(toggled.size(), 1);
    QVERIFY(toggle.isChecked());
    const QColor accent = Theme::instance().tokens().accentFill;
    auto isAccent = [&](const QColor &c) { return near(c, accent); };
    QCOMPARE(countPixels(off, isAccent), 0);
    QTRY_VERIFY(countPixels(picture(toggle), isAccent) > 200); // after the knob has moved over
    QEnterEvent enter(QPointF(5, 5), QPointF(5, 5), QPointF(5, 5));
    QApplication::sendEvent(&toggle, &enter);
    const QImage hovered = picture(toggle);
    QEvent leave(QEvent::Leave);
    QApplication::sendEvent(&toggle, &leave);
    QVERIFY(hovered != picture(toggle));
    toggle.setEnabled(false);
    QCOMPARE(countPixels(picture(toggle), isAccent), 0);
    toggle.setChecked(false);
    QVERIFY(!picture(toggle).isNull());
}

void WidgetsTest::toggleSwitchWrapsItsLabel()
{
    const ToggleSwitch toggle(QStringLiteral("A very long description of a setting that does not fit in one line of the settings panel"));
    QVERIFY(toggle.hasHeightForWidth());
    const int oneLine = toggle.sizeHint().height();
    QCOMPARE(toggle.heightForWidth(toggle.sizeHint().width() + 50), oneLine);
    QVERIFY(toggle.heightForWidth(240) > oneLine * 3 / 2);
    QVERIFY(toggle.minimumSizeHint().width() < toggle.sizeHint().width());
    const ToggleSwitch bare{QString()};
    QCOMPARE(bare.minimumSizeHint(), bare.sizeHint());
    QCOMPARE(bare.heightForWidth(10), bare.sizeHint().height());
}

void WidgetsTest::skeletonTurnsAndZooms()
{
    HumanoidRig rig;
    SkeletonView view(rig);
    view.resize(view.minimumSizeHint());
    QImage last = picture(view);
    auto changed = [&] {
        const QImage now = picture(view);
        const bool different = now != last;
        last = now;
        return different;
    };
    // Left limbs are blue, right ones orange.
    QVERIFY(countPixels(last, [](const QColor &c) { return near(c, QColor(106, 168, 255)); }) > 50);
    QVERIFY(countPixels(last, [](const QColor &c) { return near(c, QColor(255, 170, 90)); }) > 50);
    drag(view, Qt::LeftButton, {60, 20});
    QVERIFY(changed());
    drag(view, Qt::RightButton, {60, 20});
    QVERIFY(!changed());
    wheel(view, 2);
    QVERIFY(changed());
    rig.setLocalRotation(Bone::LeftUpperArm, QQuaternion::fromAxisAndAngle(0, 0, 1, 60));
    QVERIFY(changed());
    wheel(view, 100); // as close as it goes
    QVERIFY(changed());
    wheel(view, 5);
    QVERIFY(!changed());
}

void WidgetsTest::keyboardTurnsAndZooms()
{
    HumanoidRig rig;
    SkeletonView view(rig);
    view.resize(400, 400);
    QCOMPARE(view.focusPolicy(), Qt::TabFocus);
    const QImage start = picture(view);
    QImage last = start;
    for (int key : {Qt::Key_Left, Qt::Key_Up, Qt::Key_Plus, Qt::Key_Down, Qt::Key_Right, Qt::Key_Minus}) {
        QTest::keyClick(&view, static_cast<Qt::Key>(key));
        const QImage now = picture(view);
        QVERIFY2(now != last, qPrintable(QKeySequence(key).toString()));
        last = now;
    }
    QTest::keyClick(&view, Qt::Key_Equal);
    QTest::keyClick(&view, Qt::Key_Home);
    QCOMPARE(picture(view), start);
    QTest::keyClick(&view, Qt::Key_A);
    QCOMPARE(picture(view), start);

    CameraControl camera;
    for (int key : {Qt::Key_Left, Qt::Key_Up, Qt::Key_Plus, Qt::Key_PageUp})
        QVERIFY(moveCameraByKey(camera, key, 1.6f));
    QVERIFY(camera.yawDeg < 0.0f && camera.pitchDeg < CameraControl{}.pitchDeg && camera.zoom < 1.0f && camera.panY > 0.0f);
    for (int key : {Qt::Key_Right, Qt::Key_Down, Qt::Key_Minus, Qt::Key_PageDown})
        QVERIFY(moveCameraByKey(camera, key, 1.6f));
    QVERIFY(std::abs(camera.yawDeg) < 1e-4f && std::abs(camera.zoom - 1.0f) < 1e-4f && std::abs(camera.panY) < 0.02f);
    for (int i = 0; i < 100; ++i)
        moveCameraByKey(camera, Qt::Key_Down, 1.6f);
    QVERIFY(camera.pitchDeg < 90.0f);
    QVERIFY(moveCameraByKey(camera, Qt::Key_Home, 1.6f));
    QCOMPARE(camera.pitchDeg, CameraControl{}.pitchDeg);
    QVERIFY(!moveCameraByKey(camera, Qt::Key_A, 1.6f));
}

void WidgetsTest::dropDownHasAnArrow()
{
    DropDown list;
    list.addItem(QStringLiteral("One"));
    list.resize(200, 36);
    const QColor text = Theme::instance().tokens().textSecondary;
    const QImage arrow = picture(list).copy(list.width() - 28, 6, 22, list.height() - 12);
    QVERIFY(countPixels(arrow, [&](const QColor &c) { return near(c, text); }) > 3);
}

void WidgetsTest::flowLayoutWraps()
{
    QWidget box;
    auto *flow = new FlowLayout(10, 5, &box);
    flow->setContentsMargins(0, 0, 0, 0);
    QList<QWidget *> items;
    for (int i = 0; i < 4; ++i) {
        auto *item = new QWidget;
        item->setFixedSize(100, 20);
        if (i == 3)
            flow->setTrailing();
        flow->addWidget(item);
        items << item;
    }
    QCOMPARE(flow->sizeHint(), QSize(430, 20));
    QCOMPARE(flow->minimumSize(), QSize(100, 20));
    QCOMPARE(flow->heightForWidth(430), 20);
    QCOMPARE(flow->heightForWidth(429), 45);
    QCOMPARE(flow->heightForWidth(100), 95);
    flow->setGeometry(QRect(0, 0, 600, 20));
    QCOMPARE(items[2]->x(), 220);
    QCOMPARE(items[3]->x(), 500); // at the right edge
    flow->setGeometry(QRect(0, 0, 220, 100));
    QCOMPARE(items[1]->pos(), QPoint(110, 0));
    QCOMPARE(items[2]->pos(), QPoint(0, 25));
    items[0]->hide(); // takes no room
    QCOMPARE(flow->sizeHint(), QSize(320, 20));
    QCOMPARE(flow->takeAt(9), nullptr);
    delete flow->takeAt(0);
    QCOMPARE(flow->count(), 3);
    flow->setGeometry(QRect(0, 0, 600, 20));
    QCOMPARE(items[3]->x(), 500);
}

void WidgetsTest::picturesHaveNames()
{
    HumanoidRig rig;
    SkeletonView skeleton(rig);
    CameraPreview preview;
    AvatarView view;
    AvatarWindow window;
    for (QWidget *widget : std::initializer_list<QWidget *>{&skeleton, &preview, &view, &window}) {
        const QAccessibleInterface *accessible = QAccessible::queryAccessibleInterface(widget);
        QVERIFY(accessible);
        QCOMPARE(accessible->role(), QAccessible::Graphic);
        QVERIFY(!accessible->text(QAccessible::Name).isEmpty());
    }
    QVERIFY(QAccessible::queryAccessibleInterface(&view)->text(QAccessible::Description).contains(QLatin1String("Arrow keys")));
}

void WidgetsTest::keyboardShowsToolTips()
{
    Accessibility::installKeyboardToolTips();
    Accessibility::installKeyboardToolTips(); // no second one
    QPushButton button(QStringLiteral("b"));
    button.setToolTip(QStringLiteral("What it does"));
    button.show();
    auto focusBy = [&button](Qt::FocusReason reason) {
        // Sent directly: the test's windows need not be the active one.
        QFocusEvent event(QEvent::FocusIn, reason);
        QApplication::sendEvent(&button, &event);
    };
    focusBy(Qt::MouseFocusReason);
    QTest::qWait(900);
    QVERIFY(!QToolTip::isVisible());
    // Another window, such as one of a test that runs at the same time, may take the keyboard away before the
    // tip is due. Then there must be none, so this tries again.
    bool interrupted = false;
    connect(qApp, &QApplication::focusChanged, &button, [&interrupted] { interrupted = true; });
    constexpr int kTries = 10;
    for (int i = 0; i < kTries && !QToolTip::isVisible(); ++i) {
        button.activateWindow();
        QTest::qWait(100); // becoming the active window moves the focus as well
        button.setFocus(Qt::TabFocusReason);
        interrupted = !button.hasFocus();
        focusBy(Qt::TabFocusReason);
        QVERIFY(QTest::qWaitFor([&interrupted] { return QToolTip::isVisible() || interrupted; }));
    }
    if (!QToolTip::isVisible())
        QSKIP("Another window has the keyboard");
    QCOMPARE(QToolTip::text(), QStringLiteral("What it does"));
    QTest::keyClick(&button, Qt::Key_Escape);
    QTRY_VERIFY(!QToolTip::isVisible());
}

void WidgetsTest::announcesMessages()
{
    static QStringList heard;
    static QList<QAccessible::AnnouncementPoliteness> how;
    const bool active = QAccessible::isActive();
    auto *previous = QAccessible::installUpdateHandler([](QAccessibleEvent *event) {
        if (event->type() == QAccessible::Announcement) {
            heard << static_cast<QAccessibleAnnouncementEvent *>(event)->message();
            how << static_cast<QAccessibleAnnouncementEvent *>(event)->politeness();
        }
    });
    QWidget widget;
    QAccessible::setActive(true);
    Accessibility::announce(&widget, QStringLiteral("Saved"));
    Accessibility::announce(&widget, QString());
    Accessibility::announce(&widget, QStringLiteral("Broken"), Accessibility::Urgency::Assertive);
    QAccessible::setActive(active);
    QAccessible::installUpdateHandler(previous);
    QCOMPARE(heard, QStringList({QStringLiteral("Saved"), QStringLiteral("Broken")}));
    QCOMPARE(how[0], QAccessible::AnnouncementPoliteness::Polite);
    QCOMPARE(how[1], QAccessible::AnnouncementPoliteness::Assertive);
}

void WidgetsTest::previewDrawsLandmarks()
{
    CameraPreview preview;
    preview.resize(preview.sizeHint());
    QCOMPARE(preview.heightForWidth(320), 180);
    const QImage empty = picture(preview);
    QImage camera(640, 360, QImage::Format_RGB888);
    camera.fill(Qt::black);
    const TrackingFrame person = standingPerson();
    preview.setFrame(camera, person);
    const auto body = [](const QColor &c) { return c.blue() > 150 && c.red() < 130; };
    const auto hand = [](const QColor &c) { return c.green() > 150 && c.blue() < 170 && c.red() < 110; };
    const auto face = [](const QColor &c) { return c.red() > 120 && c.blue() < 90; };
    const QImage all = picture(preview);
    QVERIFY(countPixels(all, body) > 100);
    QVERIFY(countPixels(all, hand) > 20);
    QVERIFY(countPixels(all, face) > 20);
    preview.setArmsShown(false);
    QVERIFY(countPixels(picture(preview), body) < countPixels(all, body));
    TrackingFrame hidden = person;
    for (Landmark &l : hidden.pose->image)
        l.visibility = 0.1f;
    hidden.leftHand.reset();
    hidden.rightHand.reset();
    hidden.face.reset();
    preview.setFrame(camera, hidden);
    QCOMPARE(countPixels(picture(preview), body), 0);
    preview.clear();
    QCOMPARE(picture(preview), empty);
}

void WidgetsTest::previewMirrors()
{
    CameraPreview preview;
    preview.resize(320, 180);
    QImage camera(320, 180, QImage::Format_RGB888);
    camera.fill(Qt::black);
    QPainter(&camera).fillRect(0, 0, 160, 180, Qt::red); // red on the left
    preview.setFrame(camera, TrackingFrame());
    QCOMPARE(picture(preview).pixelColor(20, 90), QColor(Qt::black)); // mirrored by default
    preview.setMirrored(false);
    QCOMPARE(picture(preview).pixelColor(20, 90), QColor(Qt::red));
}

// ------------------------------------------------------------------ avatar view and window

void WidgetsTest::avatarViewDrawsAndMoves()
{
    AvatarView view;
    QSignalSpy failed(&view, &AvatarView::renderFailed);
    view.resize(320, 320);
    view.setBackgroundColor(Qt::green);
    QCOMPARE(view.backgroundColor(), QColor(Qt::green));
    view.show();
    const auto background = [](const QColor &c) { return near(c, Qt::green); };
    auto shown = [&] { return view.grabFramebuffer(); };
    const QImage empty = shown();
    QCOMPARE(countPixels(empty, background), empty.width() * empty.height());

    view.setAvatar(avatar());
    QVERIFY(view.hasAvatar());
    const HumanoidRig rig;
    view.updatePose(rig, Expressions(), 0.0f, 0.0f);
    const QImage front = shown();
    QVERIFY(countPixels(front, background) < countPixels(empty, background));
    drag(view, Qt::LeftButton, {90, 0});
    const QImage turned = shown();
    QVERIFY(turned != front);
    drag(view, Qt::RightButton, {0, 60});
    const QImage panned = shown();
    QVERIFY(panned != turned);
    drag(view, Qt::MiddleButton, {50, 50});
    QCOMPARE(shown(), panned);
    wheel(view, 3);
    QVERIFY(shown() != panned);
    QTest::mouseDClick(&view, Qt::LeftButton);
    QCOMPARE(shown(), front);
    view.updatePose(rig, Expressions(), 1.0f, 0.0f); // seated: closer
    QVERIFY(shown() != front);
    QVERIFY(failed.isEmpty());
}

void WidgetsTest::avatarViewHandsTheAvatarOver()
{
    AvatarView view;
    view.updatePose(HumanoidRig(), Expressions(), 0.0f, 0.0f); // empty: nothing happens
    view.resize(320, 320);
    view.show();
    view.setAvatar(avatar());
    view.grabFramebuffer();
    const std::unique_ptr<VrmAvatar> taken = view.takeAvatar();
    QVERIFY(taken);
    QVERIFY(!view.hasAvatar());
    QVERIFY(!view.takeAvatar());
    const QImage empty = view.grabFramebuffer();
    QCOMPARE(countPixels(empty, [&](const QColor &c) { return near(c, view.backgroundColor()); }), empty.width() * empty.height());
}

void WidgetsTest::avatarWindowDraws()
{
    AvatarWindow window;
    window.resize(300, 500);
    QSignalSpy failed(&window, &AvatarWindow::renderFailed);
    const HumanoidRig rig;
    window.updatePose(rig, Expressions(), 0.0f, 0.0f); // empty: nothing happens
    window.setAvatar(avatar());
    QVERIFY(window.hasAvatar());
    window.show();
    window.updatePose(rig, Expressions(), 0.0f, 0.0f);
    QVERIFY(failed.isEmpty());
    // Around the avatar the window is empty; the avatar itself is solid.
    const QImage image = picture(window);
    QCOMPARE(image.pixelColor(2, 2).alpha(), 0);
    const auto solid = [](const QColor &c) { return c.alpha() == 255; };
    QVERIFY(countPixels(image, solid) > 500);
    // For OBS: the same on a solid colour.
    window.setSolidBackdrop(true);
    QVERIFY(window.solidBackdrop());
    window.setBackdropColour(Qt::magenta);
    QVERIFY(window.isVisible());
    QVERIFY(near(picture(window).pixelColor(2, 2), Qt::magenta));
    QVERIFY(QSettings().value(QStringLiteral("avatarWindow/solidBackdrop")).toBool());
    window.setSolidBackdrop(true); // no change
    window.setSolidBackdrop(false);
    window.setAvatar(avatar()); // another one
    window.updatePose(rig, Expressions(), 0.0f, 0.0f);
    QVERIFY(window.takeAvatar());
    QVERIFY(!window.hasAvatar());
    QCOMPARE(countPixels(picture(window), solid), 0);
}

void WidgetsTest::avatarWindowKeepsItsPlace()
{
    QSettings().remove(QStringLiteral("avatarWindow"));
    QRect place;
    {
        AvatarWindow window;
        QCOMPARE(window.size(), QSize(420, 760));
        window.show();
        window.setGeometry(120, 130, 300, 400);
        place = window.geometry();
        window.hide();
    }
    AvatarWindow again;
    QCOMPARE(again.geometry(), place);
}

void WidgetsTest::avatarWindowMenu_data()
{
    QTest::addColumn<QString>("item");
    QTest::addColumn<QString>("result");
    QTest::newRow("on top") << "Always on top" << "on top";
    QTest::newRow("reset") << "Reset view" << "";
    QTest::newRow("solid") << "Solid colour" << "solid";
    QTest::newRow("transparent") << "Transparent" << "";
    QTest::newRow("seated") << "Seated" << "full body";
    QTest::newRow("hands") << "Track hands" << "hands off";
    QTest::newRow("back") << "Back to main window" << "return";
}

void WidgetsTest::avatarWindowMenu()
{
    QFETCH(QString, item);
    QFETCH(QString, result);
    QSettings().remove(QStringLiteral("avatarWindow"));
    AvatarWindow window;
    window.setBodyMode(BodyMode::Seated);
    window.setSeatedHands(true);
    window.setAvatar(avatar());
    window.show();
    QString happened;
    connect(&window, &AvatarWindow::bodyModeRequested, this, [&](BodyMode mode) { happened = mode == BodyMode::FullBody ? "full body" : "seated"; });
    connect(&window, &AvatarWindow::seatedHandsRequested, this, [&](bool on) { happened = on ? "hands on" : "hands off"; });
    connect(&window, &AvatarWindow::returnRequested, this, [&] { happened = "return"; });
    const bool onTop = window.windowFlags().testFlag(Qt::WindowStaysOnTopHint);
    whenShown<QMenu>([&](QMenu *menu) {
        QAction *action = findAction(menu, item);
        QVERIFY2(action, qPrintable(item));
        action->trigger();
    });
    QContextMenuEvent event(QContextMenuEvent::Mouse, QPoint(10, 10), window.mapToGlobal(QPoint(10, 10)));
    QApplication::sendEvent(&window, &event);
    if (window.windowFlags().testFlag(Qt::WindowStaysOnTopHint) != onTop)
        happened = "on top";
    if (window.solidBackdrop())
        happened = "solid";
    QCOMPARE(happened, result);
    QVERIFY(window.isVisible());
}

void WidgetsTest::avatarWindowKeysAndWheel()
{
    QSettings().remove(QStringLiteral("avatarWindow"));
    AvatarWindow window;
    window.setAvatar(avatar());
    window.setGeometry(300, 200, 300, 400);
    window.show();
    const HumanoidRig rig;
    window.updatePose(rig, Expressions(), 0.0f, 0.0f);
    const QImage first = picture(window);
    wheel(window, 2); // zoom in
    const QImage zoomed = picture(window);
    QVERIFY(zoomed != first);
    wheel(window, 3, Qt::ShiftModifier, true); // turn; Windows sends Shift+wheel sideways
    QVERIFY(picture(window) != zoomed);
    QTest::mouseDClick(&window, Qt::LeftButton);
    QCOMPARE(picture(window), first);
    const QRect before = window.geometry();
    wheel(window, 1, Qt::ControlModifier);
    QVERIFY(window.width() > before.width() && window.height() > before.height());
    QCOMPARE(window.y() + window.height(), before.y() + before.height()); // the feet stay in place
    QSignalSpy back(&window, &AvatarWindow::returnRequested);
    QTest::keyClick(&window, Qt::Key_A);
    QCOMPARE(back.size(), 0);
    QTest::keyClick(&window, Qt::Key_Escape);
    QCOMPARE(back.size(), 1);
}

void WidgetsTest::avatarWindowReturnsInsteadOfClosing()
{
    AvatarWindow window;
    window.show();
    QSignalSpy back(&window, &AvatarWindow::returnRequested);
    QVERIFY(!window.close());
    QCOMPARE(back.size(), 1);
    QVERIFY(window.isVisible());
}

// ------------------------------------------------------------------ vowel calibration

namespace {

QPushButton *button(QWidget &window, const QString &text)
{
    for (QPushButton *b : window.findChildren<QPushButton *>()) {
        if (b->text() == text)
            return b;
    }
    return nullptr;
}

bool showsText(const QWidget &window, const QString &part)
{
    return std::ranges::any_of(window.findChildren<QLabel *>(), [&](const QLabel *l) { return l->text().contains(part); });
}

} // namespace

void WidgetsTest::vowelDialogRecordsFiveVowels()
{
    MicrophoneInput mic;
    VowelCalibrationDialog dialog(&mic);
    dialog.show();
    const Singer singer(mic, dialog);
    QVERIFY(showsText(dialog, QStringLiteral("Vowel 1 of 5")));
    QPushButton *use = button(dialog, QStringLiteral("Use these vowels"));
    QVERIFY(use && !use->isEnabled());
    button(dialog, QStringLiteral("Start"))->click();
    QTRY_VERIFY_WITH_TIMEOUT(use->isEnabled(), 20000);
    QVERIFY(showsText(dialog, QStringLiteral("All five vowels recorded")));
    use->click();
    QCOMPARE(dialog.QDialog::result(), static_cast<int>(QDialog::Accepted));
    const std::optional<VoiceAnalyzer::VowelSet> vowels = dialog.result();
    QVERIFY(vowels);
    int a = 0, b = 0;
    QVERIFY(VoiceAnalyzer::closestPair(*vowels, &a, &b) < 0.97f);
}

void WidgetsTest::vowelDialogWarnsAboutAlikeVowels()
{
    MicrophoneInput mic;
    VowelCalibrationDialog dialog(&mic);
    dialog.show();
    const Singer singer(mic, dialog, true);
    button(dialog, QStringLiteral("Start"))->click();
    QTRY_VERIFY_WITH_TIMEOUT(showsText(dialog, QStringLiteral("sounded almost the same")), 20000);
    QVERIFY(button(dialog, QStringLiteral("Try again"))->isEnabled());
    dialog.reject();
}

void WidgetsTest::vowelDialogNoticesAStoppedMicrophone()
{
    MicrophoneInput mic;
    QBuffer silence;
    silence.open(QIODevice::ReadOnly);
    mic.startFrom(&silence, voiceFormat());
    VowelCalibrationDialog dialog(&mic);
    dialog.show();
    button(dialog, QStringLiteral("Start"))->click();
    QVERIFY(!button(dialog, QStringLiteral("Try again"))->isEnabled());
    // Nothing is said for a while.
    QTRY_VERIFY_WITH_TIMEOUT(showsText(dialog, QStringLiteral("barely hear you")), 12000);
    mic.stop();
    QTRY_VERIFY(showsText(dialog, QStringLiteral("The microphone stopped")));
    mic.startFrom(&silence, voiceFormat());
    button(dialog, QStringLiteral("Try again"))->click();
    dialog.reject();
    QCOMPARE(dialog.QDialog::result(), static_cast<int>(QDialog::Rejected));
    QVERIFY(!dialog.result());
}

VMAB_TEST_MAIN(WidgetsTest)
#include "tst_widgets.moc"
