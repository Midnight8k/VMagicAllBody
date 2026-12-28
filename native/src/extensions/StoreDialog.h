#pragma once

#include "extensions/ExtensionManifest.h"

#include "app/ThemeLook.h"

#include <QDialog>
#include <QList>
#include <QPixmap>
#include <QString>

class ExtensionManager;
class QLabel;
class QPushButton;
class QScrollArea;
class QVBoxLayout;
class ThemeGallery;

// The extensions that come with the app, ready to be installed: every .vmabext in its "store" folder
// (native/store). Nothing is downloaded. It only asks for things; the Extensions page does them.
class StoreDialog : public QDialog
{
    Q_OBJECT

public:
    StoreDialog(ExtensionManager &manager, const QString &folder, const QString &language, QWidget *parent = nullptr);

    static QString standardFolder(); // next to the app

signals:
    void installRequested(const QString &path);
    void removeRequested(const QString &id);

protected:
    void showEvent(QShowEvent *event) override;

private:
    struct Item
    {
        QString path;
        ExtensionManifest manifest;
        QList<ThemeLook> themes;
        QPixmap icon;
        QLabel *state = nullptr;
        QPushButton *install = nullptr;
        QPushButton *remove = nullptr;
        ThemeGallery *gallery = nullptr;
        QList<ThemeLook> shown; // in the gallery, so that it is only made anew if they change
        bool wasInstalled = false;
        bool pressed = false; // "Install" was, and it has not happened yet
        bool keepsFocus = false; // "Install" was, so the next button gets the focus
    };

    void readFolder(const QString &folder, const QString &language);
    QWidget *makeCard(Item &item);
    void update();

    ExtensionManager &m_manager;
    QList<Item> m_items;
    QLabel *m_note = nullptr;
    QScrollArea *m_scroll = nullptr;
};
