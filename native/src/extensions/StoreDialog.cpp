#include "extensions/StoreDialog.h"

#include "app/Accessibility.h"
#include "app/FlowLayout.h"
#include "app/Theme.h"
#include "extensions/ExtensionManager.h"
#include "extensions/ExtensionPackage.h"
#include "extensions/ThemeGallery.h"

#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QDir>
#include <QFrame>
#include <QLabel>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QShowEvent>
#include <QVBoxLayout>

#include <algorithm>

namespace {

constexpr int kSpacing = 8;
constexpr int kSectionSpacing = 16;
constexpr int kCardPadding = 16;
constexpr int kIconSize = 48;
constexpr QSize kUsualSize(900, 760); // room for three themes side by side
constexpr double kScreenShare = 0.9;

QLabel *plainLabel(const QString &text, const char *role)
{
    auto *label = new QLabel;
    label->setTextFormat(Qt::PlainText); // extensions write some of these
    label->setText(text);
    label->setWordWrap(true);
    label->setProperty("role", QString::fromLatin1(role));
    return label;
}

// Never narrower than its page, so that nothing is cut off at the side: there is no horizontal scroll bar.
class PageArea : public QScrollArea
{
public:
    QSize minimumSizeHint() const override
    {
        const int page = widget() ? widget()->minimumSizeHint().width() : 0;
        return {page + verticalScrollBar()->sizeHint().width() + 2 * frameWidth(), QScrollArea::minimumSizeHint().height()};
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() == QEvent::LayoutRequest)
            updateGeometry();
        return QScrollArea::eventFilter(watched, event);
    }
};

} // namespace

QString StoreDialog::standardFolder()
{
    return QCoreApplication::applicationDirPath() + QStringLiteral("/store");
}

StoreDialog::StoreDialog(ExtensionManager &manager, const QString &folder, const QString &language, QWidget *parent)
    : QDialog(parent)
    , m_manager(manager)
{
    setWindowTitle(tr("Store"));
    readFolder(folder, language);

    auto *content = new QWidget;
    content->setProperty("role", QStringLiteral("page"));
    auto *column = new QVBoxLayout(content);
    column->setSpacing(kSectionSpacing);
    column->addWidget(plainLabel(tr("Extras for VMagic All Body. They came with the app, so nothing is downloaded."), "secondary"));
    m_note = plainLabel(QString(), "secondary");
    column->addWidget(m_note);
    for (Item &item : m_items)
        column->addWidget(makeCard(item));
    if (m_items.isEmpty())
        column->addWidget(plainLabel(tr("The store is empty. Installing the app again brings its extras back."), "secondary"));
    column->addStretch(1);

    m_scroll = new PageArea;
    m_scroll->setProperty("role", QStringLiteral("settingsPage"));
    m_scroll->setAccessibleName(windowTitle());
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroll->setWidget(content);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::close);
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(m_scroll, 1);
    layout->addWidget(buttons);

    connect(&m_manager, &ExtensionManager::listChanged, this, &StoreDialog::update);
    connect(&m_manager, &ExtensionManager::installed, this, [this] {
        for (Item &item : m_items)
            item.pressed = false;
        update();
    }, Qt::QueuedConnection); // the manager is not finished when it says so
    update();
}

void StoreDialog::readFolder(const QString &folder, const QString &language)
{
    const QDir store(folder);
    const auto version = QVersionNumber::fromString(QCoreApplication::applicationVersion());
    for (const QString &name : store.entryList({QStringLiteral("*.vmabext")}, QDir::Files, QDir::Name)) {
        QString error;
        const auto package = ExtensionPackage::open(store.filePath(name), language, version, &error);
        if (!package) {
            qWarning("Store: %s cannot be used: %s", qPrintable(name), qPrintable(error));
            continue;
        }
        Item item;
        item.path = store.filePath(name);
        item.manifest = package->manifest();
        item.themes = package->themes();
        item.icon = package->icon();
        m_items.append(item);
    }
}

QWidget *StoreDialog::makeCard(Item &item)
{
    auto *card = new QFrame;
    card->setProperty("role", QStringLiteral("card"));
    auto *column = new QVBoxLayout(card);
    column->setContentsMargins(kCardPadding, kCardPadding, kCardPadding, kCardPadding);
    column->setSpacing(kSpacing);

    auto *header = new QHBoxLayout;
    header->setSpacing(kCardPadding);
    if (!item.icon.isNull()) {
        auto *icon = new QLabel;
        const qreal ratio = devicePixelRatioF();
        QPixmap picture = item.icon.scaled(QSize(kIconSize, kIconSize) * ratio, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        picture.setDevicePixelRatio(ratio);
        icon->setPixmap(picture);
        header->addWidget(icon, 0, Qt::AlignTop);
    }
    auto *texts = new QVBoxLayout;
    texts->setSpacing(kSpacing / 2);
    texts->addWidget(plainLabel(item.manifest.name, "subtitle"));
    texts->addWidget(plainLabel(tr("%1 by %2").arg(item.manifest.version.toString(), item.manifest.author), "caption"));
    texts->addWidget(plainLabel(item.manifest.description, "secondary"));
    header->addLayout(texts, 1);
    column->addLayout(header);

    auto *row = new FlowLayout(kSpacing, kSpacing);
    const QString &id = item.manifest.id;
    item.install = new QPushButton;
    item.install->setProperty("accent", true);
    connect(item.install, &QPushButton::clicked, this, [this, id] {
        const auto found = std::ranges::find_if(m_items, [&id](const Item &i) { return i.manifest.id == id; });
        found->pressed = true;
        found->keepsFocus = true;
        const QString path = found->path;
        emit installRequested(path);
        if (!m_manager.isInstalling()) // refused, or the user said no
            found->pressed = false;
        update();
    });
    row->addWidget(item.install);
    item.remove = new QPushButton(tr("Remove…"));
    connect(item.remove, &QPushButton::clicked, this, [this, id] { emit removeRequested(id); });
    row->addWidget(item.remove);
    item.state = new QLabel;
    item.state->setProperty("role", QStringLiteral("secondary"));
    row->addWidget(item.state);
    column->addLayout(row);

    if (!item.themes.isEmpty()) {
        item.gallery = new ThemeGallery;
        column->addWidget(item.gallery);
    }
    return card;
}

void StoreDialog::update()
{
    const bool usable = m_manager.isStarted();
    m_note->setVisible(!usable);
    m_note->setText(tr("This is a second copy of the app. Install extensions in the first one."));
    for (Item &item : m_items) {
        const ExtensionManager::Info *installed = m_manager.find(item.manifest.id);
        if (installed && installed->state == ExtensionManager::State::NotApproved)
            installed = nullptr; // files that the user never agreed to, which installing replaces
        const bool broken = installed && installed->state == ExtensionManager::State::Broken;
        const bool newer = installed && !broken && installed->manifest.version < item.manifest.version;
        const bool offer = !installed || newer || broken;
        const bool removed = item.remove == focusWidget() && !installed;
        item.install->setText(!offer || !item.pressed ? (newer ? tr("Update") : broken ? tr("Repair") : tr("Install")) : tr("Installing…"));
        item.install->setVisible(offer);
        item.install->setEnabled(usable && !item.pressed && !m_manager.isInstalling());
        item.remove->setVisible(installed);
        item.remove->setEnabled(usable);
        item.state->setText(QStringLiteral("✓ ") + (newer ? tr("Installed, version %1").arg(installed->manifest.version.toString()) : tr("Installed")));
        item.state->setVisible(installed && !broken);
        if (item.gallery) {
            const bool choose = installed && !installed->themes.isEmpty();
            const QList<ThemeLook> themes = choose ? installed->themes : item.themes;
            if (item.shown != themes || item.wasInstalled != choose) {
                item.gallery->show(themes, choose ? ThemeGallery::Mode::Choose : ThemeGallery::Mode::Preview);
                item.shown = themes;
                item.wasInstalled = choose;
            }
        }
        // The keyboard stays at the same extension, although the button that was pressed is gone or was off for a while.
        if (removed || (item.keepsFocus && !item.pressed && !m_manager.isInstalling())) {
            (offer ? item.install : item.remove)->setFocus(Qt::OtherFocusReason);
            item.keepsFocus = false;
        }
    }
}

void StoreDialog::showEvent(QShowEvent *event)
{
    if (!event->spontaneous() && !testAttribute(Qt::WA_Resized)) {
        const QSize available = screen()->availableSize() * kScreenShare;
        resize((QSizeF(kUsualSize) * std::max(1.0, Theme::instance().textScale() * 0.85)).toSize().boundedTo(available));
    }
    if (!event->spontaneous() && !m_items.isEmpty()) // not the page as a whole
        (m_items.first().install->isVisibleTo(this) ? m_items.first().install : m_items.first().remove)->setFocus(Qt::OtherFocusReason);
    QDialog::showEvent(event);
}
