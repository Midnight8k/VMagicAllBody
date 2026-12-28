#pragma once

#include <QDialog>

class QCheckBox;
class QComboBox;
class QLabel;
class QScrollArea;

// Theme, contrast, font and text size. Everything applies to the whole app at once, so the main window behind
// it is the preview; nothing has to be confirmed.
class AppearanceDialog : public QDialog
{
    Q_OBJECT

public:
    explicit AppearanceDialog(QWidget *parent = nullptr);

    // Installed fonts that are easy to read, the best first (some of them are made for low vision or dyslexia).
    static QStringList readableFonts();
    // The other installed fonts that can show Latin text, in alphabetical order.
    static QStringList otherFonts();

signals:
    void storeRequested();

protected:
    void showEvent(QShowEvent *event) override;

private:
    void showChoices(); // from the theme, without changing it
    void fitToContent();

    QComboBox *m_look = nullptr;
    QComboBox *m_scheme = nullptr;
    QCheckBox *m_highContrast = nullptr;
    QLabel *m_windowsContrast = nullptr;
    QComboBox *m_font = nullptr;
    QComboBox *m_textSize = nullptr;
    QScrollArea *m_scroll = nullptr;
};
