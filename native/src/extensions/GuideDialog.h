#pragma once

#include "extensions/ExtensionGuide.h"

#include <QDialog>
#include <QList>

class CodeBox;
class QStackedWidget;
class QTabBar;
class ToggleSwitch;

// Shows the instructions of an extension, page by page, with a button to copy each piece of code. A secret in
// them stays hidden until the user asks for it: this window may well be on a stream. Copying always gives the
// real one.
class GuideDialog : public QDialog
{
    Q_OBJECT

public:
    // `extension` is the name of the extension that wrote it.
    GuideDialog(const ExtensionGuide &guide, const QString &extension, QWidget *parent = nullptr);

protected:
    void showEvent(QShowEvent *event) override;

private:
    QWidget *makePage(const ExtensionGuide::Page &page);
    void showSecret(bool shown);

    const ExtensionGuide m_guide;
    QList<std::pair<CodeBox *, QString>> m_codes; // and what is copied
    QTabBar *m_tabs = nullptr;
    QStackedWidget *m_pages = nullptr;
};
