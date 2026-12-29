#include "extensions/ExtensionsPage.h"

#include "app/Accessibility.h"
#include "app/DropDown.h"
#include "app/FlowLayout.h"
#include "app/LookIcon.h"
#include "app/ToggleSwitch.h"
#include "extensions/ExtensionPackage.h"
#include "extensions/GuideDialog.h"
#include "extensions/ThemeFile.h"

#include <QApplication>
#include <QClipboard>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QSettings>
#include <QSignalBlocker>
#include <QUrl>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <utility>

namespace {

constexpr int kSectionSpacing = 16;
constexpr int kSpacing = 8;
constexpr int kFieldSpacing = 4;
constexpr int kCardPadding = 12;
constexpr int kIconSize = 32;
constexpr int kMaxDecimals = 6;
const QString kDeveloperToolsKey = QStringLiteral("extensions/developerTools");

QVersionNumber appVersion()
{
    return QVersionNumber::fromString(QCoreApplication::applicationVersion());
}

// Extensions write some of these texts, so none of them is ever read as HTML.
QLabel *plainLabel(const QString &text, const char *role = nullptr)
{
    auto *label = new QLabel;
    label->setTextFormat(Qt::PlainText);
    label->setText(text);
    label->setWordWrap(true);
    label->setMinimumWidth(1); // a very long word is cut off rather than making the whole page wider than its panel
    if (role)
        label->setProperty("role", QString::fromLatin1(role));
    return label;
}

// For buttons and switches, where "&" would otherwise underline the next letter.
QString withoutMnemonic(QString text)
{
    return text.replace(QLatin1Char('&'), QLatin1String("&&"));
}

// Digits after the point that `value` needs.
int decimalsOf(double value)
{
    int decimals = 0;
    while (decimals < kMaxDecimals && std::abs(value - std::round(value)) > 1.0e-9 * std::max(1.0, std::abs(value))) {
        value *= 10.0;
        ++decimals;
    }
    return decimals;
}

// Scrolling the page must not change a value that happens to pass under the pointer.
template <typename Widget>
class NoWheel : public Widget
{
public:
    using Widget::Widget;

protected:
    void wheelEvent(QWheelEvent *event) override
    {
        if (this->hasFocus())
            Widget::wheelEvent(event);
        else
            event->ignore();
    }
};

} // namespace

ExtensionsPage::ExtensionsPage(ExtensionManager &manager, ExtensionServer &server, QString language, QWidget *parent)
    : QWidget(parent)
    , m_manager(manager)
    , m_server(server)
    , m_language(std::move(language))
{
    setProperty("role", QStringLiteral("page"));
    auto *column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(kSectionSpacing);
    column->addWidget(plainLabel(tr("Extensions are separate programs that work with your avatar, or themes that change how the app looks."), "secondary"));
    auto *actions = new FlowLayout(kSpacing, kSpacing);
    auto *store = new QPushButton(tr("Open store"));
    setLookIcon(store, LookIcon::Store);
    connect(store, &QPushButton::clicked, this, &ExtensionsPage::storeRequested);
    actions->addWidget(store);
    m_installButton = new QPushButton(tr("Install extension…"));
    setLookIcon(m_installButton, LookIcon::Add);
    connect(m_installButton, &QPushButton::clicked, this, &ExtensionsPage::chooseFile);
    actions->addWidget(m_installButton);
    column->addLayout(actions);
    m_note = plainLabel(QString(), "caption");
    column->addWidget(m_note);
    m_list = new QVBoxLayout;
    m_list->setSpacing(kSpacing);
    column->addLayout(m_list);

    auto *developer = new ToggleSwitch(tr("Developer tools"));
    column->addWidget(developer);
    auto *tools = new QWidget;
    tools->setProperty("role", QStringLiteral("page"));
    auto *toolsColumn = new QVBoxLayout(tools);
    toolsColumn->setContentsMargins(0, 0, 0, 0);
    toolsColumn->setSpacing(kSectionSpacing);
    toolsColumn->addWidget(plainLabel(tr("Load the folder with your extension's manifest.json. Its program is started from there. "
                                         "To run it yourself, switch it off and copy the connection details into a PowerShell window."),
                                      "secondary"));
    auto *load = new QPushButton(tr("Load folder…"));
    setLookIcon(load, LookIcon::Folder);
    connect(load, &QPushButton::clicked, this, &ExtensionsPage::chooseFolder);
    toolsColumn->addWidget(load, 0, Qt::AlignLeft);
    column->addWidget(tools);
    connect(developer, &QCheckBox::toggled, this, [tools](bool on) {
        tools->setVisible(on);
        QSettings().setValue(kDeveloperToolsKey, on);
    });
    const bool open = QSettings().value(kDeveloperToolsKey, false).toBool();
    developer->setChecked(open);
    tools->setVisible(open);

    connect(&m_manager, &ExtensionManager::listChanged, this, &ExtensionsPage::rebuild);
    connect(&m_manager, &ExtensionManager::changed, this, &ExtensionsPage::update);
    // Queued: the manager is not finished when it says so, and a message box runs events.
    connect(&m_manager, &ExtensionManager::installed, this, [this](const QString &name, const QString &error) {
        rebuild();
        if (error.isEmpty())
            Accessibility::announce(this, tr("%1 is installed.").arg(name));
        else
            tell(tr("Install extension"), tr("%1 could not be installed.").arg(name), error);
        installNext();
    }, Qt::QueuedConnection);
    connect(&m_manager, &ExtensionManager::removeFailed, this, [this](const QString &name, const QString &error) {
        tell(tr("Remove extension"), tr("%1 could not be removed.").arg(name), error);
    }, Qt::QueuedConnection);
    connect(&m_server, &ExtensionServer::guideOffered, this, &ExtensionsPage::showGuide);
    rebuild();
}

void ExtensionsPage::showGuide(const QString &id, const ExtensionGuide &guide)
{
    const ExtensionManager::Info *info = m_manager.find(id);
    if (!info)
        return;
    if (m_guide)
        m_guide->close(); // an older one may have a key that no longer works
    m_guide = new GuideDialog(guide, info->manifest.name, window());
    m_guide->setAttribute(Qt::WA_DeleteOnClose);
    m_guide->show(); // not modal: the user goes back and forth between it and other programs
    m_guide->raise();
    m_guide->activateWindow();
}

// ------------------------------------------------------------------ questions

void ExtensionsPage::tell(const QString &title, const QString &message, const QString &details)
{
    QMessageBox box(QMessageBox::Warning, title, QString(), QMessageBox::Ok, this);
    box.setTextFormat(Qt::PlainText);
    box.setText(message + QStringLiteral("\n\n") + details);
    box.exec();
}

bool ExtensionsPage::agrees(const Question &question)
{
    QStringList lines;
    for (ExtensionPermission permission : allPermissions()) {
        if (!question.permissions.testFlag(permission))
            continue;
        const QString text = permissionText(permission);
        lines.append(QStringLiteral("•  ") + (question.known.testFlag(permission) ? text : tr("New: %1").arg(text)));
    }
    if (lines.isEmpty())
        lines.append(QStringLiteral("•  ") + tr("Nothing beyond the app's basic state"));
    QMessageBox box(QMessageBox::Warning, question.title, QString(), QMessageBox::NoButton, this);
    box.setTextFormat(Qt::PlainText);
    box.setText(question.text + QStringLiteral("\n\n") + tr("Through VMagic All Body it will be able to:") + QLatin1Char('\n')
                + lines.join(QLatin1Char('\n')) + QStringLiteral("\n\n")
                + tr("Extensions are programs. This one can do anything on your PC that you can. VMagic All Body has not "
                     "checked it. Allow it only if you trust where you got it."));
    QPushButton *agree = box.addButton(question.button, QMessageBox::AcceptRole);
    QPushButton *cancel = box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(cancel);
    box.setEscapeButton(cancel);
    box.exec();
    return box.clickedButton() == agree;
}

// Themes are only colours, fonts and pictures that the app draws itself, so there is nothing to warn of.
bool ExtensionsPage::agreesToThemes(const Question &question, const QList<ThemeLook> &themes)
{
    QStringList lines;
    for (const ThemeLook &look : themes)
        lines.append(QStringLiteral("•  ") + look.name);
    QMessageBox box(QMessageBox::Question, question.title, QString(), QMessageBox::NoButton, this);
    box.setTextFormat(Qt::PlainText);
    box.setText(question.text + QStringLiteral("\n\n") + tr("It adds these themes:") + QLatin1Char('\n') + lines.join(QLatin1Char('\n'))
                + QStringLiteral("\n\n") + tr("It has no program: it can only change how the app looks."));
    QPushButton *agree = box.addButton(question.button, QMessageBox::AcceptRole);
    box.setEscapeButton(box.addButton(QMessageBox::Cancel));
    box.setDefaultButton(agree);
    box.exec();
    return box.clickedButton() == agree;
}

void ExtensionsPage::chooseFile()
{
    const QStringList files = QFileDialog::getOpenFileNames(this, tr("Install extension"), QString(), tr("Extensions (*.vmabext)"));
    for (const QString &file : files)
        installFile(file);
}

void ExtensionsPage::installFile(const QString &path, Source source)
{
    m_files.append({path, source});
    installNext();
}

void ExtensionsPage::installNext()
{
    while (!m_asking && !m_manager.isInstalling() && !m_files.isEmpty())
        askToInstall(m_files.takeFirst());
    if (!m_asking)
        rebuild(); // the button and the note
}

void ExtensionsPage::askToInstall(const File &file)
{
    const QString &path = file.path;
    const QScopedValueRollback asking(m_asking, true);
    if (!m_manager.isStarted()) {
        tell(tr("Install extension"), tr("This is a second copy of the app."), tr("Install extensions in the first one."));
        return;
    }
    QString error;
    auto package = ExtensionPackage::open(path, m_language, appVersion(), &error);
    if (!package) {
        tell(tr("Install extension"), tr("This file is not a valid extension."), QFileInfo(path).fileName() + QStringLiteral(": ") + error);
        return;
    }
    const ExtensionManifest &manifest = package->manifest();
    const ExtensionManager::Info *old = m_manager.find(manifest.id);
    Question question{tr("Install extension"),
                      tr("Install \"%1\" %2 by %3?").arg(manifest.name, manifest.version.toString(), manifest.author),
                      tr("Install"), manifest.permissions, manifest.permissions};
    if (old && !old->developer && !old->manifest.id.isEmpty()) {
        question.text = tr("Replace \"%1\" %2 by %3 with \"%4\" %5 by %6?")
                            .arg(old->manifest.name, old->manifest.version.toString(), old->manifest.author, manifest.name,
                                 manifest.version.toString(), manifest.author);
        question.button = tr("Replace");
        if (old->state != ExtensionManager::State::NotApproved)
            question.known = old->allowed;
    }
    if (manifest.hasProgram() ? agrees(question) : file.source == Source::Store || agreesToThemes(question, package->themes()))
        m_manager.install(std::move(package));
}

void ExtensionsPage::askToApprove(const QString &id)
{
    const ExtensionManager::Info *info = m_manager.find(id);
    if (!info || m_asking)
        return;
    const QScopedValueRollback asking(m_asking, true);
    const ExtensionManifest manifest = info->manifest;
    const Question question{tr("Allow extension"),
                            tr("Allow \"%1\" %2 by %3?").arg(manifest.name, manifest.version.toString(), manifest.author), tr("Allow"),
                            manifest.permissions, manifest.permissions};
    if (manifest.hasProgram() ? agrees(question) : agreesToThemes(question, QList<ThemeLook>(info->themes)))
        m_manager.approve(id);
}

void ExtensionsPage::askToRemove(const QString &id)
{
    const ExtensionManager::Info *info = m_manager.find(id);
    if (!info || m_asking)
        return;
    if (info->developer) {
        m_manager.remove(id, ExtensionManager::OwnFiles::Keep); // only forgets it
        return;
    }
    const QScopedValueRollback asking(m_asking, true);
    QWidget *asker = QApplication::activeWindow(); // this window, or the store
    QMessageBox box(QMessageBox::Question, tr("Remove extension"), QString(), QMessageBox::NoButton, asker ? asker : this);
    box.setTextFormat(Qt::PlainText);
    const QString name = info->manifest.name.isEmpty() ? id : info->manifest.name;
    const bool onlyThemes = !info->themes.isEmpty();
    box.setText(onlyThemes ? tr("Remove \"%1\" and its themes? If you use one of them, the app goes back to its standard look.").arg(name)
                           : tr("Remove \"%1\"? Its program and its settings are deleted.").arg(name));
    auto *files = new QCheckBox(tr("Also delete the files it has saved"), &box);
    files->setVisible(!onlyThemes);
    if (!onlyThemes)
        box.setCheckBox(files);
    QPushButton *remove = box.addButton(tr("Remove"), QMessageBox::AcceptRole);
    QPushButton *cancel = box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(cancel);
    box.setEscapeButton(cancel);
    box.exec();
    if (box.clickedButton() == remove)
        m_manager.remove(id, files->isChecked() ? ExtensionManager::OwnFiles::Delete : ExtensionManager::OwnFiles::Keep);
}

void ExtensionsPage::chooseFolder()
{
    const QString folder = QFileDialog::getExistingDirectory(this, tr("Load extension folder"));
    if (!folder.isEmpty())
        loadFolder(folder);
}

bool ExtensionsPage::loadFolder(const QString &folder)
{
    if (m_asking)
        return false;
    const QScopedValueRollback asking(m_asking, true);
    QString error;
    const auto manifest = ExtensionManifest::load(folder, m_language, appVersion(), &error);
    if (!manifest) {
        tell(tr("Load extension folder"), tr("This folder has no valid extension."), error);
        return false;
    }
    if (!manifest->hasProgram()) {
        if (!ThemeFile::readAll(*manifest, ThemeFile::folderReader(folder), m_language, &error)) {
            tell(tr("Load extension folder"), tr("This folder has no valid extension."), error);
            return false;
        }
    } else if (!agrees({tr("Load extension folder"),
                        tr("Allow \"%1\" %2 by %3?").arg(manifest->name, manifest->version.toString(), manifest->author), tr("Allow"),
                        manifest->permissions, manifest->permissions})) {
        return false;
    }
    m_open[manifest->id] = true; // the author needs what is in there
    if (!m_manager.load(folder, *manifest)) {
        tell(tr("Load extension folder"), tr("%1 is installed already.").arg(manifest->name), tr("Remove it first."));
        return false;
    }
    return true;
}

QString ExtensionsPage::connectionDetails(const QString &id) const
{
    // Address and token have no characters that PowerShell treats specially; a folder name may have quotes.
    return QStringLiteral("$env:VMAB_EXTENSION_URL = '%1'\r\n$env:VMAB_EXTENSION_TOKEN = '%2'\r\n"
                          "$env:VMAB_EXTENSION_DATA = '%3'\r\n$env:VMAB_LANGUAGE = '%4'\r\n")
        .arg(m_server.url(), m_manager.token(id),
             QDir::toNativeSeparators(m_manager.dataFolder(id)).replace(QLatin1Char('\''), QLatin1String("''")), m_language);
}

// ------------------------------------------------------------------ cards

void ExtensionsPage::rebuild()
{
    m_installButton->setEnabled(m_manager.isStarted() && !m_manager.isInstalling());
    if (!m_manager.isStarted())
        m_note->setText(tr("Extensions run in the first copy of the app, not in this one."));
    else if (m_manager.isInstalling())
        m_note->setText(tr("Installing…"));
    else
        m_note->setText(tr("Or drop a .vmabext file on the window."));

    // Everything anew: an extension may have come back with other settings.
    for (const Card &card : std::as_const(m_cards)) {
        card.frame->hide();
        card.frame->deleteLater(); // one of its own buttons may have led here
    }
    m_cards.clear();
    const QStringList ids = m_manager.ids();
    for (const QString &id : ids) {
        m_list->addWidget(makeCard(*m_manager.find(id)));
        m_cards[id].up->setEnabled(id != ids.first());
        m_cards[id].down->setEnabled(id != ids.last());
        update(id);
    }
}

QWidget *ExtensionsPage::makeCard(const ExtensionManager::Info &info)
{
    const QString id = info.id;
    const bool broken = info.state == ExtensionManager::State::Broken;
    Card card;
    card.frame = new QFrame;
    card.frame->setProperty("role", QStringLiteral("card"));
    auto *column = new QVBoxLayout(card.frame);
    column->setContentsMargins(kCardPadding, kCardPadding, kCardPadding, kCardPadding);
    column->setSpacing(kSpacing);

    auto *header = new QHBoxLayout;
    header->setSpacing(kSpacing);
    if (!info.manifest.icon.isEmpty()) {
        QFile file(info.folder + QLatin1Char('/') + info.manifest.icon);
        if (QPixmap picture = file.open(QIODevice::ReadOnly) ? readExtensionIcon(file) : QPixmap(); !picture.isNull()) {
            auto *icon = new QLabel;
            const qreal ratio = devicePixelRatioF();
            picture = picture.scaled(QSize(kIconSize, kIconSize) * ratio, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            picture.setDevicePixelRatio(ratio);
            icon->setPixmap(picture);
            header->addWidget(icon, 0, Qt::AlignTop);
        }
    }
    const QString title = broken ? id : QStringLiteral("%1 %2").arg(info.manifest.name, info.manifest.version.toString());
    card.onSwitch = new ToggleSwitch(withoutMnemonic(title));
    connect(card.onSwitch, &QCheckBox::clicked, this, [this, id](bool on) { m_manager.setOn(id, on); update(id); });
    header->addWidget(card.onSwitch, 1);
    if (!info.themes.isEmpty()) { // nothing to switch on: its themes are there to be chosen
        card.onSwitch->hide();
        header->addWidget(plainLabel(title), 1);
    }
    column->addLayout(header);
    if (!broken) {
        column->addWidget(plainLabel(tr("by %1").arg(info.manifest.author), "caption"));
        column->addWidget(plainLabel(info.manifest.description, "secondary"));
    }
    card.status = plainLabel(QString());
    column->addWidget(card.status);

    auto *buttons = new FlowLayout(kSpacing, kSpacing); // below each other when the text is large
    if (info.state == ExtensionManager::State::NotApproved) {
        auto *review = new QPushButton(tr("Allow…"));
        connect(review, &QPushButton::clicked, this, [this, id] { askToApprove(id); });
        buttons->addWidget(review);
    }
    QWidget *details = makeDetails(info, card);
    auto *more = new QPushButton(tr("Details"));
    more->setCheckable(true);
    more->setAccessibleName(tr("Details of %1").arg(broken ? id : info.manifest.name));
    connect(more, &QPushButton::toggled, this, [this, id, details, more](bool open) {
        m_open[id] = open;
        details->setVisible(open);
        more->setText(open ? tr("Hide details") : tr("Details"));
    });
    buttons->addWidget(more);
    column->addLayout(buttons);
    column->addWidget(details);
    details->setVisible(false);
    more->setChecked(m_open.value(id));

    m_cards.insert(id, card);
    return card.frame;
}

QWidget *ExtensionsPage::makeDetails(const ExtensionManager::Info &info, Card &card)
{
    const QString id = info.id;
    auto *details = new QWidget;
    details->setProperty("role", QStringLiteral("page"));
    auto *column = new QVBoxLayout(details);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(kSpacing);
    for (const ExtensionSetting &setting : info.manifest.settings)
        column->addWidget(makeSetting(id, setting, info.settings.value(setting.key)));
    if (info.state != ExtensionManager::State::Broken && info.themes.isEmpty()) {
        const bool approved = info.state != ExtensionManager::State::NotApproved;
        column->addWidget(plainLabel(approved ? tr("Allowed:") : tr("Wants to:"), "caption"));
        const ExtensionPermissions permissions = approved ? info.allowed : info.manifest.permissions;
        for (ExtensionPermission permission : allPermissions()) {
            if (permissions.testFlag(permission))
                column->addWidget(plainLabel(QStringLiteral("•  ") + permissionText(permission), "caption"));
        }
        if (!permissions)
            column->addWidget(plainLabel(QStringLiteral("•  ") + tr("Nothing beyond the app's basic state"), "caption"));
    }

    auto *buttons = new FlowLayout(kSpacing, kSpacing);
    if (info.developer) {
        auto *copy = new QPushButton(tr("Copy connection details"));
        copy->setToolTip(tr("Copies the address and a secret token as PowerShell commands. The token works until the app closes; "
                            "whoever has it can connect as this extension."));
        connect(copy, &QPushButton::clicked, this, [this, id] { QGuiApplication::clipboard()->setText(connectionDetails(id)); });
        buttons->addWidget(copy);
    }
    auto *log = new QPushButton(tr("Open log"));
    log->setToolTip(tr("What the extension's program printed."));
    connect(log, &QPushButton::clicked, this, [this, id] {
        if (const QString file = m_manager.logFile(id); QFileInfo::exists(file))
            QDesktopServices::openUrl(QUrl::fromLocalFile(file));
        else
            tell(tr("Open log"), tr("There is no log yet."), tr("It is created when the extension starts."));
    });
    buttons->addWidget(log);
    const QString order = tr("Where two extensions move the same part of the avatar, the one higher in the list wins.");
    card.up = new QPushButton(tr("Move up"));
    card.up->setToolTip(order);
    connect(card.up, &QPushButton::clicked, this, [this, id] { move(id, ExtensionManager::Direction::Up); });
    buttons->addWidget(card.up);
    card.down = new QPushButton(tr("Move down"));
    card.down->setToolTip(order);
    connect(card.down, &QPushButton::clicked, this, [this, id] { move(id, ExtensionManager::Direction::Down); });
    buttons->addWidget(card.down);
    if (!info.themes.isEmpty()) { // neither prints nor moves anything
        for (QPushButton *button : {log, card.up, card.down})
            button->hide();
    }
    auto *remove = new QPushButton(info.developer ? tr("Unload") : tr("Remove…"));
    connect(remove, &QPushButton::clicked, this, [this, id] { askToRemove(id); });
    buttons->addWidget(remove);
    column->addLayout(buttons);
    return details;
}

void ExtensionsPage::move(const QString &id, ExtensionManager::Direction direction)
{
    m_manager.move(id, direction); // builds the cards anew
    const auto card = m_cards.constFind(id);
    if (card == m_cards.constEnd())
        return;
    // The keyboard stays on the button that was pressed, or on the other one at the end of the list.
    QPushButton *pressed = direction == ExtensionManager::Direction::Up ? card->up : card->down;
    QPushButton *other = direction == ExtensionManager::Direction::Up ? card->down : card->up;
    (pressed->isEnabled() ? pressed : other)->setFocus(Qt::OtherFocusReason);
    const QStringList ids = m_manager.ids();
    const QString name = m_manager.find(id)->manifest.name;
    Accessibility::announce(this, tr("%1 is now number %2 of %3.").arg(name.isEmpty() ? id : name).arg(ids.indexOf(id) + 1).arg(ids.size()));
}

QWidget *ExtensionsPage::makeSetting(const QString &id, const ExtensionSetting &setting, const QJsonValue &value)
{
    const QString key = setting.key;
    const auto set = [this, id, key](const QJsonValue &newValue) { m_manager.setSetting(id, key, newValue); };
    QWidget *control = nullptr;
    switch (setting.type) {
    case ExtensionSetting::Type::Toggle: {
        auto *toggle = new ToggleSwitch(withoutMnemonic(setting.label));
        toggle->setChecked(value.toBool());
        connect(toggle, &QCheckBox::toggled, this, [set](bool on) { set(on); });
        return toggle;
    }
    case ExtensionSetting::Type::Action: {
        auto *button = new QPushButton(withoutMnemonic(setting.label));
        button->setMinimumWidth(1);
        connect(button, &QPushButton::clicked, this, [this, id, key] { m_manager.pressAction(id, key); });
        auto *row = new QWidget;
        row->setProperty("role", QStringLiteral("page"));
        auto *layout = new QHBoxLayout(row);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->addWidget(button, 0, Qt::AlignLeft);
        return row;
    }
    case ExtensionSetting::Type::Choice: {
        auto *choice = new NoWheel<DropDown>;
        for (const ExtensionSetting::Option &option : setting.options)
            choice->addItem(option.label, option.value);
        choice->setCurrentIndex(choice->findData(value.toString()));
        connect(choice, &QComboBox::currentIndexChanged, this, [set, choice] { set(choice->currentData().toString()); });
        control = choice;
        break;
    }
    case ExtensionSetting::Type::Number: {
        auto *number = new NoWheel<QDoubleSpinBox>;
        number->setDecimals(std::max({decimalsOf(setting.step), decimalsOf(setting.minimum), decimalsOf(setting.defaultValue.toDouble())}));
        number->setRange(setting.minimum, setting.maximum);
        number->setSingleStep(setting.step);
        number->setValue(value.toDouble());
        number->setKeyboardTracking(false); // not every digit while typing
        connect(number, &QDoubleSpinBox::valueChanged, this, [set](double newValue) { set(newValue); });
        control = number;
        break;
    }
    case ExtensionSetting::Type::Text: {
        auto *edit = new QLineEdit(value.toString());
        edit->setMaxLength(ExtensionSetting::kMaxTextLength);
        connect(edit, &QLineEdit::editingFinished, this, [set, edit] { set(edit->text()); });
        control = edit;
        break;
    }
    }
    control->setMinimumWidth(1);
    control->setFocusPolicy(Qt::StrongFocus);
    control->setAccessibleName(setting.label);
    auto *field = new QWidget;
    field->setProperty("role", QStringLiteral("page"));
    auto *column = new QVBoxLayout(field);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(kFieldSpacing);
    column->addWidget(plainLabel(setting.label));
    column->addWidget(control);
    return field;
}

void ExtensionsPage::update(const QString &id)
{
    const ExtensionManager::Info *info = m_manager.find(id);
    const auto card = m_cards.constFind(id);
    if (!info || card == m_cards.constEnd())
        return;
    using State = ExtensionManager::State;
    {
        const QSignalBlocker blocker(card->onSwitch);
        card->onSwitch->setChecked(info->isOn());
    }
    card->onSwitch->setEnabled(info->state != State::Broken && info->state != State::NotApproved);
    card->status->setText(statusText(*info));
}

// A filled, hollow or warning sign and words: the state never depends on colour.
QString ExtensionsPage::statusText(const ExtensionManager::Info &info)
{
    using State = ExtensionManager::State;
    const QString on = QStringLiteral("● ");
    const QString off = QStringLiteral("○ ");
    const QString warning = QStringLiteral("⚠ ");
    if (info.connected && !info.report.isEmpty())
        return (info.level == ExtensionStatus::Ok ? on : warning) + info.report;
    if (!info.themes.isEmpty() && info.state != State::NotApproved)
        return on + tr("Themes: %1. Choose one in the store or under Appearance.").arg(info.themes.size());
    const QString because = info.problem.isEmpty() ? QString() : QStringLiteral(" (") + info.problem + QLatin1Char(')');
    switch (info.state) {
    case State::Broken:
        return warning + tr("Cannot be used") + because;
    case State::NotApproved:
        return warning + tr("Not allowed yet");
    case State::Off:
        return info.connected ? on + tr("Connected") : off + tr("Off");
    case State::Starting:
        return off + tr("Starting…");
    case State::Running:
        return info.connected ? on + tr("Running") : warning + tr("Running, but not connected");
    case State::Restarting:
        return warning + tr("Stopped; starting again…");
    case State::Stopping:
        return off + tr("Stopping…");
    case State::StoppedWorking:
        return warning + tr("Stopped working");
    case State::DidNotStart:
        return warning + tr("Did not start") + because;
    case State::TooMany:
        return warning + tr("Off: up to %1 extensions can run at once").arg(ExtensionManager::kMaxRunning);
    }
    return {};
}

QString ExtensionsPage::permissionText(ExtensionPermission permission)
{
    switch (permission) {
    case ExtensionPermission::PoseRead:
        return tr("See your movements and facial expressions");
    case ExtensionPermission::PoseWrite:
        return tr("Move your avatar and change its expressions");
    case ExtensionPermission::AppControl:
        return tr("Switch body mode and hand tracking, and calibrate");
    case ExtensionPermission::AppManage:
        return tr("Use the whole app for you: camera, microphone, avatar files, every setting and your other extensions, and see pictures of your avatar");
    }
    return {};
}
