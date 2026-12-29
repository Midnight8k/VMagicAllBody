// Themes and the store: theme packages (bad ones too), putting a theme to use, and how readable it all is.
#include "TestSupport.h"

#include "app/Backdrop.h"
#include "app/LookPainter.h"
#include "app/Theme.h"
#include "app/ToggleSwitch.h"
#include "extensions/ExtensionManager.h"
#include "extensions/ExtensionManifest.h"
#include "extensions/ExtensionPackage.h"
#include "extensions/ExtensionServer.h"
#include "extensions/ExtensionsPage.h"
#include "extensions/StoreDialog.h"
#include "extensions/ThemeFile.h"
#include "extensions/ThemeGallery.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFontInfo>
#include <QJsonDocument>
#include <QLabel>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QSettings>
#include <QSignalSpy>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>

using namespace TestSupport;
using State = ExtensionManager::State;

namespace {

const QVersionNumber kApp(9, 8, 7); // as TestSupport::Environment says
const QString kShipped = QStringLiteral("com.vmagicallbody.theme-installer");
const QStringList kLanguages{QStringLiteral("en"), QStringLiteral("pt_BR"), QStringLiteral("es"), QStringLiteral("fr"), QStringLiteral("ja"),
                             QStringLiteral("zh_CN")};

QString shippedFile() { return StoreDialog::standardFolder() + QStringLiteral("/theme-installer.vmabext"); }

const QList<ThemeLook> &shipped()
{
    static const QList<ThemeLook> looks = [] {
        QString error;
        const auto package = ExtensionPackage::open(shippedFile(), QStringLiteral("en"), kApp, &error);
        if (!package)
            qFatal("%s", qPrintable(error));
        return package->themes();
    }();
    return looks;
}

QString keyOf(const char *theme) { return kShipped + QLatin1Char('/') + QLatin1String(theme); }

void writeAll(const QString &path, const QByteArray &data)
{
    QDir().mkpath(QFileInfo(path).path());
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size())
        qFatal("cannot write %s", qPrintable(path));
}

QByteArray toBytes(const QJsonObject &object) { return QJsonDocument(object).toJson(); }

QJsonObject themesManifest(const QJsonArray &themes = {"a/theme.json"})
{
    return {{"manifest", 1}, {"id", "com.example.themes"}, {"name", "Themes"}, {"version", "1.0.0"}, {"author", "Tests"},
            {"description", "For the tests."}, {"api", 1}, {"minAppVersion", "0.2.0"}, {"themes", themes}};
}

QJsonObject goodTheme()
{
    return {{"theme", 1}, {"id", "good"}, {"name", "Good"}, {"description", "Just right."}, {"style", "gloss"}, {"backdrop", "plain"},
            {"light", QJsonObject{{"cardBackground", "#FFFFFF"}, {"textPrimary", "#101010"}}},
            {"dark", QJsonObject{{"cardBackground", "#101010"}, {"textPrimary", "#FFFFFF"}}}};
}

QJsonObject with(QJsonObject object, const char *key, const QJsonValue &value)
{
    object[QLatin1String(key)] = value;
    return object;
}

void answer(const QString &button, QString *asked = nullptr)
{
    whenShown<QMessageBox>([=](QMessageBox *box) {
        if (asked)
            *asked = box->text();
        QCOMPARE(box->textFormat(), Qt::PlainText);
        for (QAbstractButton *b : box->buttons()) {
            if (b->text() == button) {
                b->click();
                return;
            }
        }
        box->reject();
        QTest::qFail("no such button", __FILE__, __LINE__);
    });
}

// The visible button with this text or name for screen readers.
QPushButton *button(const QWidget &window, const QString &text)
{
    for (QPushButton *b : window.findChildren<QPushButton *>()) {
        if (b->isVisibleTo(&window) && (b->text() == text || b->accessibleName() == text))
            return b;
    }
    return nullptr;
}

// The lowest contrast of the colour with any pixel of the picture inside `area`.
double lowestContrast(const QImage &image, const QRect &area, const QColor &text)
{
    double lowest = 21.0;
    for (int y = area.top(); y <= area.bottom(); ++y) {
        for (int x = area.left(); x <= area.right(); ++x)
            lowest = std::min(lowest, Theme::contrast(text, image.pixelColor(x, y)));
    }
    return lowest;
}

// A store with only the themes of the real one.
QString themeStore()
{
    static const QTemporaryDir folder;
    const QString name = QStringLiteral("/theme-installer.vmabext");
    QFile::copy(StoreDialog::standardFolder() + name, folder.path() + name); // once
    return folder.path();
}

// The extension manager, the page and the store, joined as in the main window.
struct App
{
    QTemporaryDir dir;
    ExtensionManager::Folders folders{dir.filePath("programs"), dir.filePath("data"), dir.filePath("logs")};
    ExtensionServer server;
    std::unique_ptr<ExtensionManager> manager = std::make_unique<ExtensionManager>(server, QStringLiteral("en"), folders);
    ExtensionsPage page{*manager, server, QStringLiteral("en")};
    std::unique_ptr<StoreDialog> store;

    explicit App(ExtensionManager::Launch launch = ExtensionManager::Launch::Start)
    {
        QObject::connect(manager.get(), &ExtensionManager::listChanged, &page, [this] { Theme::instance().setLooks(manager->themes()); });
        manager->start(launch);
        openStore(themeStore());
    }
    void openStore(const QString &folder)
    {
        store = std::make_unique<StoreDialog>(*manager, folder, QStringLiteral("en"));
        QObject::connect(store.get(), &StoreDialog::installRequested, &page, &ExtensionsPage::installFromStore);
        QObject::connect(store.get(), &StoreDialog::removeRequested, &page, &ExtensionsPage::askToRemove);
        store->show();
    }
    bool installShipped()
    {
        QPushButton *install = button(*store, QStringLiteral("Install"));
        if (!install)
            return false;
        install->click();
        return QTest::qWaitFor([this] { return button(*store, QStringLiteral("Remove…")) != nullptr; });
    }
};

} // namespace

class ThemesTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void init();

    void shippedThemesAreComplete();
    void shippedFontsAreUsed();
    void refusesBadManifests_data();
    void refusesBadManifests();
    void refusesBadThemes_data();
    void refusesBadThemes();
    void acceptsAGoodTheme();

    void putsALookToUse();
    void remembersTheLook();
    void highContrastWins();
    void theUsersFontWins();
    void textStaysReadable_data();
    void textStaysReadable();
    void drawsEveryControl_data();
    void drawsEveryControl();
    void backdropFollowsTheWindow();

    void storeInstallsAndRemoves();
    void storeUpdates();
    void storeRepairsAndSkips();
    void storeOfASecondCopy();
    void storeAsksAboutPrograms();
    void storeFitsLargeText_data();
    void storeFitsLargeText();
    void asksAboutThemesFromElsewhere();
    void onlyAllowedThemesCountAtStart();

private:
    QTemporaryDir m_dir;
};

void ThemesTest::initTestCase()
{
    Theme::instance().install(*qApp);
}

void ThemesTest::init()
{
    QSettings().remove(QStringLiteral("extensions"));
    Theme &theme = Theme::instance();
    theme.setLooks({});
    theme.resetPreferences();
}

// ------------------------------------------------------------------ theme files

void ThemesTest::shippedThemesAreComplete()
{
    QStringList keys;
    for (const ThemeLook &look : shipped())
        keys.append(look.key);
    QCOMPARE(keys, (QStringList{keyOf("frutiger-aero"), keyOf("handwritten"), keyOf("windows-11"), keyOf("opendyslexic")}));
    QSet<QString> descriptions;
    for (const QString &language : kLanguages) {
        const auto package = ExtensionPackage::open(shippedFile(), language, kApp, nullptr);
        QVERIFY(package);
        QVERIFY(!package->icon().isNull());
        QVERIFY(!package->manifest().hasProgram() && package->manifest().permissions == ExtensionPermissions());
        for (const ThemeLook &look : package->themes()) {
            QVERIFY(!look.name.isEmpty());
            descriptions.insert(look.description);
        }
    }
    QCOMPARE(descriptions.size(), kLanguages.size() * 4); // translated, all of them
}

void ThemesTest::shippedFontsAreUsed()
{
    for (const char *theme : {"handwritten", "opendyslexic"}) {
        const auto look = std::ranges::find(shipped(), keyOf(theme), &ThemeLook::key);
        const QFont font = Theme::fontOf(*look);
        QCOMPARE(font.families().value(0, font.family()), look->fontFamily);
        QCOMPARE(QFontInfo(font).family(), look->fontFamily);
        // Every letter of the app's languages in Latin script.
        const QFontMetrics metrics(font);
        for (const QChar c : QStringLiteral("AZaz09áâãàäçéêèëíîïñóôõöœúûùüÿÁÂÃÀÇÉÊÈÍÎÑÓÔÕÚÛÜ¿¡«».,:;!?%()"))
            QVERIFY2(metrics.inFont(c), qPrintable(QStringLiteral("%1: %2").arg(look->fontFamily, c)));
    }
}

void ThemesTest::refusesBadManifests_data()
{
    QTest::addColumn<QJsonObject>("manifest");
    QTest::addColumn<QString>("message");
    const QJsonObject good = themesManifest();
    QTest::newRow("program") << with(good, "run", QJsonObject{{"program", "a.exe"}}) << "cannot have \"run\"";
    QTest::newRow("permissions") << with(good, "permissions", QJsonArray{"pose.read"}) << "cannot have \"permissions\"";
    QTest::newRow("settings") << with(good, "settings", QJsonArray()) << "cannot have \"settings\"";
    QTest::newRow("no list") << with(good, "themes", "a/theme.json") << "must be a list";
    QTest::newRow("none") << with(good, "themes", QJsonArray()) << "must be a list";
    QTest::newRow("outside") << with(good, "themes", QJsonArray{"../theme.json"}) << "inside the extension";
    QTest::newRow("twice") << with(good, "themes", QJsonArray{"a.json", "a.json"}) << "different files";
    QTest::newRow("not text") << with(good, "themes", QJsonArray{1}) << "inside the extension";
    QJsonArray many;
    for (int i = 0; i < 21; ++i)
        many.append(QStringLiteral("%1.json").arg(i));
    QTest::newRow("many") << with(good, "themes", many) << "1 to 20";
}

void ThemesTest::refusesBadManifests()
{
    QFETCH(const QJsonObject, manifest);
    QFETCH(const QString, message);
    const QString folder = m_dir.filePath(QString::fromLatin1(QTest::currentDataTag()));
    writeAll(folder + QStringLiteral("/manifest.json"), toBytes(manifest));
    QString error;
    QVERIFY(!ExtensionManifest::load(folder, QStringLiteral("en"), kApp, &error));
    QVERIFY2(error.contains(message), qPrintable(error));
}

void ThemesTest::refusesBadThemes_data()
{
    QTest::addColumn<QByteArray>("theme");
    QTest::addColumn<QString>("message");
    const QJsonObject good = goodTheme();
    const auto row = [](const char *name, const QJsonObject &theme, const char *message) {
        QTest::newRow(name) << toBytes(theme) << QString::fromLatin1(message);
    };
    QTest::newRow("no JSON") << QByteArray("{") << "";
    QTest::newRow("large") << toBytes(good) + QByteArray(65'536, ' ') << "larger than 64 KB";
    row("other version", with(good, "theme", 2), "\"theme\" must be 1");
    row("id", with(good, "id", "Good Theme"), "\"id\"");
    row("no name", with(good, "name", QJsonValue()), "\"name\"");
    row("style", with(good, "style", "shiny"), "\"style\" must be one of: flat, gloss, sketch, fluent");
    row("backdrop", with(good, "backdrop", "C:/picture.png"), "\"backdrop\" must be one of");
    row("radius", with(good, "controlRadius", 17), "0 to 16");
    row("no dark", with(good, "dark", QJsonValue()), "\"dark\" must be an object");
    row("unknown colour", with(good, "light", QJsonObject{{"text", "#000000"}}), "unknown colour \"text\"");
    row("no colour", with(good, "light", QJsonObject{{"textPrimary", "black"}}), "must be a colour");
    row("style sheet", with(good, "light", QJsonObject{{"textPrimary", "#000000;} * {"}}), "must be a colour");
    row("see-through text", with(good, "light", QJsonObject{{"textPrimary", "#80000000"}}), "must be a colour");
    row("pale text", with(good, "light", QJsonObject{{"textPrimary", "#C0C0C0"}, {"cardBackground", "#FFFFFF"}}), "contrast");
    row("dark text", with(good, "dark", QJsonObject{{"textPrimary", "#404040"}, {"cardBackground", "#101010"}}), "contrast");
    row("tiny font", with(good, "font", QJsonObject{{"family", "Arial"}, {"size", 0.5}}), "\"size\" must be 0.8 to 1.3");
    row("no font", with(good, "font", QJsonObject{{"family", "X"}, {"files", QJsonArray{"x.ttf"}}}), "is missing");
    row("not a font", with(good, "font", QJsonObject{{"family", "X"}, {"files", QJsonArray{"fake.ttf"}}}), "not a TrueType");
    row("font outside", with(good, "font", QJsonObject{{"family", "X"}, {"files", QJsonArray{"../x.ttf"}}}), "next to the theme file");
    row("many fonts", with(good, "font", QJsonObject{{"family", "X"}, {"files", QJsonArray{"1", "2", "3", "4", "5"}}}), "more than 4");
}

void ThemesTest::refusesBadThemes()
{
    QFETCH(const QByteArray, theme);
    QFETCH(const QString, message);
    const QString folder = m_dir.filePath(QStringLiteral("theme ") + QString::fromLatin1(QTest::currentDataTag()));
    writeAll(folder + QStringLiteral("/manifest.json"), toBytes(themesManifest()));
    writeAll(folder + QStringLiteral("/a/theme.json"), theme);
    writeAll(folder + QStringLiteral("/a/fake.ttf"), "MZ not a font");
    const auto manifest = ExtensionManifest::load(folder, QStringLiteral("en"), kApp, nullptr);
    QVERIFY(manifest);
    QString error;
    QVERIFY(!ThemeFile::readAll(*manifest, ThemeFile::folderReader(folder), QStringLiteral("en"), &error));
    QVERIFY2(error.startsWith(QLatin1String("a/theme.json: ")) && error.contains(message), qPrintable(error));
}

void ThemesTest::acceptsAGoodTheme()
{
    const QString folder = m_dir.filePath(QStringLiteral("good"));
    writeAll(folder + QStringLiteral("/manifest.json"), toBytes(themesManifest({"a/theme.json", "b.json"})));
    writeAll(folder + QStringLiteral("/a/theme.json"), toBytes(goodTheme()));
    writeAll(folder + QStringLiteral("/b.json"), toBytes(with(goodTheme(), "id", "other")));
    const auto manifest = ExtensionManifest::load(folder, QStringLiteral("en"), kApp, nullptr);
    QVERIFY(manifest);
    QString error;
    const auto looks = ThemeFile::readAll(*manifest, ThemeFile::folderReader(folder), QStringLiteral("en"), &error);
    QVERIFY2(looks, qPrintable(error));
    QCOMPARE(looks->size(), 2);
    QCOMPARE(looks->first().key, QStringLiteral("com.example.themes/good"));
    QCOMPARE(looks->first().style, LookStyle::Gloss);
    QCOMPARE(looks->first().light.value(QStringLiteral("textPrimary")), QColor(0x10, 0x10, 0x10));

    writeAll(folder + QStringLiteral("/b.json"), toBytes(goodTheme()));
    QVERIFY(!ThemeFile::readAll(*manifest, ThemeFile::folderReader(folder), QStringLiteral("en"), &error));
    QVERIFY(error.contains(QLatin1String("same \"id\"")));
}

// ------------------------------------------------------------------ the look of the app

void ThemesTest::putsALookToUse()
{
    Theme &theme = Theme::instance();
    theme.setColorSchemePreference(Qt::ColorScheme::Light);
    const QColor usual = theme.tokens().cardBackground;
    theme.setLooks(shipped());
    QCOMPARE(theme.look().key, QString()); // nothing changes by itself
    for (const ThemeLook &look : shipped()) {
        theme.setLookPreference(look.key);
        QCOMPARE(theme.look().key, look.key);
        theme.setColorSchemePreference(Qt::ColorScheme::Dark);
        QCOMPARE(theme.tokens().cardBackground, look.dark.value(QStringLiteral("cardBackground")));
        theme.setColorSchemePreference(Qt::ColorScheme::Light);
        QCOMPARE(theme.tokens().cardBackground, look.light.value(QStringLiteral("cardBackground")));
        QVERIFY(!qApp->styleSheet().contains(QLatin1String("{{"))); // every token has a value
        if (!look.fontFamily.isEmpty())
            QCOMPARE(QFontInfo(qApp->font()).family(), look.fontFamily);
    }
    theme.setLookPreference(QStringLiteral("no.such/theme"));
    QVERIFY(theme.lookPreference().isEmpty());
    QCOMPARE(theme.tokens().cardBackground, usual);
    QCOMPARE(qApp->font().family(), Theme::defaultFontFamily());
}

void ThemesTest::remembersTheLook()
{
    Theme &theme = Theme::instance();
    theme.setLooks(shipped());
    theme.setLookPreference(keyOf("handwritten"));
    theme.install(*qApp); // as at the next start
    theme.setLooks(shipped());
    QCOMPARE(theme.lookPreference(), keyOf("handwritten"));
    theme.setLooks({}); // removed
    QVERIFY(theme.lookPreference().isEmpty());
    QCOMPARE(theme.look().style, LookStyle::Flat);
    theme.setLooks(shipped());
    QVERIFY(theme.lookPreference().isEmpty());
    theme.setLookPreference(keyOf("windows-11"));
    theme.resetPreferences();
    QVERIFY(theme.lookPreference().isEmpty());
}

void ThemesTest::highContrastWins()
{
    Theme &theme = Theme::instance();
    theme.setLooks(shipped());
    theme.setLookPreference(keyOf("opendyslexic"));
    theme.setHighContrastPreference(true);
    QVERIFY(theme.tokens().highContrast);
    QVERIFY(Theme::contrast(theme.tokens().textPrimary, theme.tokens().solidBackgroundBase) > 20.0);
    QCOMPARE(QFontInfo(qApp->font()).family(), QStringLiteral("OpenDyslexic")); // which helps to read
    theme.setLookPreference(keyOf("frutiger-aero"));
    QCOMPARE(theme.look().style, LookStyle::Flat);
    QCOMPARE(theme.look().backdrop, LookBackdrop::Plain);
    theme.setHighContrastPreference(false);
    QCOMPARE(theme.look().style, LookStyle::Gloss);
}

void ThemesTest::theUsersFontWins()
{
    Theme &theme = Theme::instance();
    theme.setLooks(shipped());
    theme.setFontPreference(QStringLiteral("Verdana"));
    theme.setLookPreference(keyOf("handwritten"));
    QCOMPARE(QFontInfo(qApp->font()).family(), QStringLiteral("Verdana"));
    theme.setFontPreference(QString());
    QCOMPARE(QFontInfo(qApp->font()).family(), QStringLiteral("Patrick Hand"));
}

void ThemesTest::textStaysReadable_data()
{
    QTest::addColumn<int>("look");
    QTest::addColumn<bool>("dark");
    for (int i = 0; i < shipped().size(); ++i) {
        QTest::addRow("%s light", qPrintable(shipped()[i].name)) << i << false;
        QTest::addRow("%s dark", qPrintable(shipped()[i].name)) << i << true;
    }
}

// What is really drawn, behind the place where the text goes.
void ThemesTest::textStaysReadable()
{
    QFETCH(const int, look);
    QFETCH(const bool, dark);
    const ThemeLook &chosen = shipped()[look];
    const ThemeTokens t = Theme::tokensOf(chosen, dark);
    QCOMPARE(Theme::readingProblem(chosen, dark), QString());

    const QRect rect(6, 6, 120, 36);
    const QRect text = rect.adjusted(14, 9, -14, -9);
    for (const bool on : {false, true}) {
        for (const int pointer : {0, 1, 2}) { // elsewhere, over the button, pressing it
            QImage image(132, 48, QImage::Format_RGB32);
            image.fill(t.cardBackground);
            QPainter painter(&image);
            LookPainter(painter, t, chosen).button(rect, {.hovered = pointer > 0, .pressed = pointer == 2, .on = on});
            painter.end();
            const double lowest = lowestContrast(image, text, on ? t.textOnAccent : t.textPrimary);
            QVERIFY2(lowest >= 4.45, qPrintable(QStringLiteral("on %1, pointer %2: %3").arg(on).arg(pointer).arg(lowest)));
        }
    }
    QImage page(1320, 860, QImage::Format_RGB32);
    QPainter painter(&page);
    Backdrop::paint(painter, page.size(), chosen, t);
    LookPainter(painter, t, chosen).card({20, 20, 1280, 820});
    painter.end();
    for (const QColor &colour : {t.textPrimary, t.textSecondary, t.criticalForeground}) {
        const double lowest = lowestContrast(page, QRect(32, 32, 1256, 796), colour);
        QVERIFY2(lowest >= 4.45, qPrintable(QStringLiteral("%1 on a card: %2").arg(colour.name()).arg(lowest)));
    }
}

void ThemesTest::drawsEveryControl_data() { textStaysReadable_data(); }

void ThemesTest::drawsEveryControl()
{
    QFETCH(const int, look);
    QFETCH(const bool, dark);
    Theme &theme = Theme::instance();
    theme.setLooks(shipped());
    theme.setLookPreference(shipped()[look].key);
    theme.setColorSchemePreference(dark ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light);

    QWidget window;
    auto *column = new QVBoxLayout(&window);
    auto *push = new QPushButton(QStringLiteral("Push"));
    auto *check = new QCheckBox(QStringLiteral("Check"));
    auto *radio = new QRadioButton(QStringLiteral("Radio"));
    auto *toggle = new ToggleSwitch(QStringLiteral("Toggle"));
    auto *combo = new QComboBox;
    combo->addItem(QStringLiteral("Combo"));
    auto *slider = new QSlider(Qt::Horizontal);
    slider->setValue(40);
    auto *spin = new QSpinBox;
    const QList<QWidget *> controls{push, check, radio, toggle, combo, slider, spin};
    for (QWidget *control : controls)
        column->addWidget(control);
    window.show();
    // For Qt alone: the user's own active window keeps the keyboard.
    QT_WARNING_PUSH
    QT_WARNING_DISABLE_DEPRECATED
    QApplication::setActiveWindow(&window);
    QT_WARNING_POP
    window.setFocus();
    for (QWidget *control : controls) {
        const char *name = control->metaObject()->className();
        const QImage usual = control->grab().toImage();
        QVERIFY2(usual == control->grab().toImage(), name); // hand-drawn lines do not tremble
        control->setFocus(Qt::TabFocusReason);
        window.setAttribute(Qt::WA_KeyboardFocusChange); // as the Tab key does
        QVERIFY2(control->hasFocus(), name);
        QTest::qWait(1);
        QVERIFY2(usual != control->grab().toImage(), name); // the keyboard focus can be seen
        window.setFocus();
        control->setEnabled(false);
        QTest::qWait(1);
        QVERIFY2(usual != control->grab().toImage(), name);
        control->setEnabled(true);
    }
    const auto changes = [](QAbstractButton *b) {
        const QImage off = b->grab().toImage();
        b->setChecked(true);
        QTest::qWait(300); // the switch glides
        return b->grab().toImage() != off;
    };
    QVERIFY(changes(check) && changes(radio) && changes(toggle));
}

void ThemesTest::backdropFollowsTheWindow()
{
    Theme &theme = Theme::instance();
    theme.setColorSchemePreference(Qt::ColorScheme::Light);
    theme.setLooks(shipped());
    theme.setLookPreference(keyOf("frutiger-aero"));
    QWidget window;
    auto *backdrop = new Backdrop(&window);
    window.resize(400, 300);
    window.show();
    QCOMPARE(backdrop->size(), QSize(400, 300));
    window.resize(640, 480);
    QTRY_COMPARE(backdrop->size(), QSize(640, 480));
    window.grab(); // still stretched
    QTest::qWait(300);
    const QImage sharp = window.grab().toImage();
    QImage expected(sharp.size(), QImage::Format_RGB32);
    expected.setDevicePixelRatio(sharp.devicePixelRatio());
    QPainter painter(&expected);
    Backdrop::paint(painter, window.size(), theme.look(), theme.tokens());
    painter.end();
    QCOMPARE(sharp.convertToFormat(QImage::Format_RGB32), expected);
    theme.setLookPreference(QString());
    QCOMPARE(window.grab().toImage().pixelColor(5, 5), theme.tokens().solidBackgroundBase);
}

// ------------------------------------------------------------------ the store

void ThemesTest::storeInstallsAndRemoves()
{
    App app;
    Theme &theme = Theme::instance();
    QVERIFY(!button(*app.store, QStringLiteral("Use Handwritten"))); // only a preview
    QCOMPARE(app.store->focusWidget(), button(*app.store, QStringLiteral("Install")));
    QVERIFY(app.installShipped()); // without another question: it has no program
    QCOMPARE(theme.looks().size(), 4);
    QVERIFY(theme.lookPreference().isEmpty());
    QTRY_COMPARE(app.store->focusWidget(), button(*app.store, QStringLiteral("Remove…")));

    button(*app.store, QStringLiteral("Use Handwritten"))->click();
    QCOMPARE(theme.lookPreference(), keyOf("handwritten"));
    QCOMPARE(button(*app.store, QStringLiteral("Use Handwritten"))->text(), QStringLiteral("✓ In use"));
    QCOMPARE(button(*app.store, QStringLiteral("Use Standard"))->text(), QStringLiteral("Use"));
    button(*app.store, QStringLiteral("Use Handwritten"))->click(); // again
    QCOMPARE(theme.lookPreference(), keyOf("handwritten"));
    QVERIFY(button(*app.store, QStringLiteral("Use Handwritten"))->isChecked());

    QString asked;
    answer(QStringLiteral("Cancel"), &asked);
    button(*app.store, QStringLiteral("Remove…"))->click();
    QVERIFY(asked.contains(QLatin1String("standard look")));
    QCOMPARE(theme.looks().size(), 4);
    answer(QStringLiteral("Remove"));
    button(*app.store, QStringLiteral("Remove…"))->click();
    QTRY_VERIFY(button(*app.store, QStringLiteral("Install")));
    QVERIFY(theme.looks().isEmpty() && theme.lookPreference().isEmpty());
    QVERIFY(!QDir(app.folders.programs + QLatin1Char('/') + kShipped).exists());
    QVERIFY(app.installShipped()); // once more
}

void ThemesTest::storeUpdates()
{
    App app;
    QVERIFY(app.installShipped());
    Theme &theme = Theme::instance();
    theme.setLookPreference(keyOf("windows-11"));
    // An older version is installed than the one in the store.
    const QString file = app.folders.programs + QLatin1Char('/') + kShipped + QStringLiteral("/manifest.json");
    QFile manifest(file);
    QVERIFY(manifest.open(QIODevice::ReadOnly));
    QJsonObject json = QJsonDocument::fromJson(manifest.readAll()).object();
    manifest.close();
    json["version"] = "0.9.0";
    writeAll(file, toBytes(json));
    app.store.reset();
    ExtensionServer server;
    ExtensionManager second(server, QStringLiteral("en"), app.folders);
    connect(&second, &ExtensionManager::listChanged, this, [&second] { Theme::instance().setLooks(second.themes()); });
    second.start(ExtensionManager::Launch::Start);
    ExtensionsPage page(second, server, QStringLiteral("en"));
    StoreDialog store(second, themeStore(), QStringLiteral("en"));
    connect(&store, &StoreDialog::installRequested, &page, &ExtensionsPage::installFromStore);
    store.show();
    QCOMPARE(theme.lookPreference(), keyOf("windows-11"));
    QVERIFY(button(store, QStringLiteral("Update")));
    QSignalSpy changes(&theme, &Theme::changed);
    button(store, QStringLiteral("Update"))->click();
    QTRY_VERIFY(!button(store, QStringLiteral("Update")) && !second.isInstalling());
    QCOMPARE(second.find(kShipped)->manifest.version, QVersionNumber(1, 0, 1));
    QCOMPARE(theme.lookPreference(), keyOf("windows-11")); // the update does not take the theme away
}

void ThemesTest::storeRepairsAndSkips()
{
    App app;
    QVERIFY(app.installShipped());
    const QString folder = m_dir.filePath(QStringLiteral("odd store"));
    writeAll(folder + QStringLiteral("/broken.vmabext"), "not a zip");
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("Store: broken.vmabext cannot be used")));
    app.openStore(folder);
    bool explained = false;
    for (const QLabel *label : app.store->findChildren<QLabel *>())
        explained |= label->text().startsWith(QLatin1String("The store is empty."));
    QVERIFY(explained);
}

void ThemesTest::storeOfASecondCopy()
{
    {
        App first;
        QVERIFY(first.installShipped());
        Theme::instance().setLookPreference(keyOf("handwritten"));
        ExtensionServer server;
        ExtensionManager manager(server, QStringLiteral("en"), first.folders);
        StoreDialog store(manager, themeStore(), QStringLiteral("en")); // never started
        store.show();
        QVERIFY(button(store, QStringLiteral("Install")) && !button(store, QStringLiteral("Install"))->isEnabled());
    }
}

void ThemesTest::storeAsksAboutPrograms()
{
    App app;
    app.openStore(StoreDialog::standardFolder());
    QStringList names;
    for (const QLabel *label : app.store->findChildren<QLabel *>()) {
        if (label->property("role") == QLatin1String("subtitle"))
            names << label->text();
    }
    QCOMPARE(names, (QStringList{"AI control", "Theme installer"}));
    QString asked;
    answer(QStringLiteral("Cancel"), &asked);
    button(*app.store, QStringLiteral("Install"))->click(); // the first one, AI control
    QVERIFY2(asked.contains(QLatin1String("Use the whole app for you")), qPrintable(asked));
    QVERIFY(app.manager->ids().isEmpty());
    QVERIFY(button(*app.store, QStringLiteral("Install"))->isEnabled());
}

void ThemesTest::storeFitsLargeText_data()
{
    QTest::addColumn<int>("look");
    for (int i = 0; i < shipped().size(); ++i)
        QTest::addRow("%s", qPrintable(shipped()[i].name)) << i;
}

void ThemesTest::storeFitsLargeText()
{
    QFETCH(const int, look);
    App app;
    QVERIFY(app.installShipped());
    Theme::instance().setLookPreference(shipped()[look].key);
    Theme::instance().setTextSizePreference(Theme::kMaxTextSize);
    app.store->resize(app.store->minimumSizeHint().expandedTo({480, 480}));
    const auto *scroll = app.store->findChild<QScrollArea *>();
    // The window grows once the texts have their new size.
    QTRY_VERIFY2(scroll->widget()->minimumSizeHint().width() > 400 && scroll->widget()->width() <= scroll->viewport()->width(),
                 qPrintable(QStringLiteral("%1 > %2").arg(scroll->widget()->width()).arg(scroll->viewport()->width())));
    QTest::qWait(200); // and stays so
    QVERIFY(scroll->widget()->width() <= scroll->viewport()->width());
}

void ThemesTest::asksAboutThemesFromElsewhere()
{
    App app;
    QString asked;
    answer(QStringLiteral("Cancel"), &asked);
    app.page.installFile(shippedFile());
    QVERIFY(asked.contains(QStringLiteral("•  Handwritten")));
    QVERIFY(asked.contains(QLatin1String("no program")));
    QVERIFY(!asked.contains(QLatin1String("can do anything on your PC")));
    QVERIFY(!app.manager->find(kShipped));
    answer(QStringLiteral("Install"));
    app.page.installFile(shippedFile());
    QTRY_VERIFY(app.manager->find(kShipped));
    QCOMPARE(app.manager->find(kShipped)->state, State::Off);
    app.manager->setOn(kShipped, true); // there is nothing to run
    QCOMPARE(app.manager->find(kShipped)->state, State::Off);
}

void ThemesTest::onlyAllowedThemesCountAtStart()
{
    App app;
    QVERIFY(app.installShipped());
    QCOMPARE(ExtensionManager::installedThemes(app.folders, QStringLiteral("fr")).size(), 4);
    // Files that somebody else put there.
    const QString other = app.folders.programs + QStringLiteral("/com.example.themes");
    writeAll(other + QStringLiteral("/manifest.json"), toBytes(themesManifest()));
    writeAll(other + QStringLiteral("/a/theme.json"), toBytes(goodTheme()));
    QCOMPARE(ExtensionManager::installedThemes(app.folders, QStringLiteral("en")).size(), 4);
    // A theme that has become unusable is left out, and the app starts.
    writeAll(app.folders.programs + QLatin1Char('/') + kShipped + QStringLiteral("/themes/handwritten/theme.json"), "{");
    QVERIFY(ExtensionManager::installedThemes(app.folders, QStringLiteral("en")).isEmpty());
}

int main(int argc, char **argv)
{
    Environment environment(argc, argv);
    ThemesTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "tst_themes.moc"
