#pragma once

#include "extensions/ExtensionManager.h"
#include "extensions/ExtensionManifest.h"
#include "extensions/ExtensionServer.h"

#include <QHash>
#include <QString>
#include <QStringList>
#include <QWidget>

class QLabel;
class QPushButton;
class QVBoxLayout;
class ToggleSwitch;

// The Extensions page of the settings: installs extensions, and shows a card for each with its switch,
// status, settings and permissions. All the questions to the user about extensions are asked here.
class ExtensionsPage : public QWidget
{
    Q_OBJECT

public:
    // `language` is the interface language, for manifests with texts in several languages.
    ExtensionsPage(ExtensionManager &manager, ExtensionServer &server, QString language, QWidget *parent = nullptr);

    // Asks the user whether to install this package, and does so if they agree. There is no way around the
    // question. Files that arrive while another one is being dealt with wait for their turn.
    void installFile(const QString &path);
    // Developer tools: the same for a folder, which is used where it is. False if it was not loaded.
    bool loadFolder(const QString &folder);
    // What "Copy connection details" copies: PowerShell commands that set the address and the token.
    QString connectionDetails(const QString &id) const;

private:
    struct Card
    {
        QWidget *frame = nullptr;
        ToggleSwitch *onSwitch = nullptr;
        QLabel *status = nullptr;
    };
    struct Question // one that the user has to agree to
    {
        QString title;
        QString text;
        QString button;
        ExtensionPermissions permissions;
        ExtensionPermissions known; // approved before; the others are pointed out. All of them if nothing was
    };

    void chooseFile();
    void chooseFolder();
    void installNext();
    void askToInstall(const QString &path);
    bool agrees(const Question &question);
    void askToApprove(const QString &id);
    void askToRemove(const QString &id);
    void tell(const QString &title, const QString &message, const QString &details);

    void rebuild();
    QWidget *makeCard(const ExtensionManager::Info &info);
    QWidget *makeDetails(const ExtensionManager::Info &info);
    QWidget *makeSetting(const QString &id, const ExtensionSetting &setting, const QJsonValue &value);
    void update(const QString &id);
    static QString statusText(const ExtensionManager::Info &info);
    static QString permissionText(ExtensionPermission permission);

    ExtensionManager &m_manager;
    ExtensionServer &m_server;
    const QString m_language;
    QStringList m_files; // waiting to be installed
    bool m_asking = false;
    QPushButton *m_installButton = nullptr;
    QLabel *m_note = nullptr;
    QHash<QString, Card> m_cards; // by extension id
    QHash<QString, bool> m_open;  // whose details are shown
    QVBoxLayout *m_list = nullptr;
};
