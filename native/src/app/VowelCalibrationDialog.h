#pragma once

#include "audio/VoiceAnalyzer.h"

#include <QDialog>
#include <QTimer>

#include <optional>

class MicrophoneInput;
class QLabel;
class QProgressBar;
class QPushButton;

// Guides the user through saying a, i, u, e, o, recording the envelope of each from the running
// microphone. On accept, result() holds the personal vowels.
class VowelCalibrationDialog : public QDialog
{
    Q_OBJECT

public:
    // `mic` must be running and outlive the dialog.
    explicit VowelCalibrationDialog(MicrophoneInput *mic, QWidget *parent = nullptr);
    Q_DISABLE_COPY_MOVE(VowelCalibrationDialog)

    std::optional<VoiceAnalyzer::VowelSet> result() const { return m_result; }

public slots:
    void reject() override;

private:
    enum class Phase {
        Ready,
        Listening,
        Pause,
        Done,
    };

    void start();
    void poll();
    void showVowel();
    void finish();

    MicrophoneInput *m_mic;
    QTimer m_poll;
    Phase m_phase = Phase::Ready;
    int m_vowel = 0;
    int m_waitedTicks = 0;
    int m_pauseTicks = 0;
    VoiceAnalyzer::VowelSet m_vowels = {};
    std::optional<VoiceAnalyzer::VowelSet> m_result = std::nullopt;

    QLabel *m_step = nullptr;
    QLabel *m_letter = nullptr;
    QLabel *m_hint = nullptr;
    QProgressBar *m_progress = nullptr;
    QLabel *m_status = nullptr;
    QPushButton *m_startButton = nullptr;
    QPushButton *m_useButton = nullptr;
};
