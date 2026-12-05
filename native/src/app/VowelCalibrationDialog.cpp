#include "app/VowelCalibrationDialog.h"

#include "audio/MicrophoneInput.h"

#include <QDialogButtonBox>
#include <QFont>
#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <chrono>

namespace {

using namespace std::chrono_literals;
constexpr auto kPollInterval = 50ms;
constexpr int kTargetFrames = 100;      // 1 s of voiced speech per vowel (analysis runs every 10 ms)
constexpr int kPauseTicks = 14;         // 0.7 s between vowels, to change the mouth shape
constexpr int kQuietHintTicks = 120;    // after 6 s without enough voice, suggest speaking up
constexpr float kTooAlike = 0.97f;      // two vowels this similar were probably said the same way
constexpr int kLetterPointSize = 40;

struct VowelPrompt
{
    const char *letter;
    const char *hint;
};
const std::array<VowelPrompt, VowelCount> kPrompts{{
    {"A", QT_TRANSLATE_NOOP("VowelCalibrationDialog", "\"ah\", as in \"father\" (Japanese あ)")},
    {"I", QT_TRANSLATE_NOOP("VowelCalibrationDialog", "\"ee\", as in \"see\" (Japanese い)")},
    {"U", QT_TRANSLATE_NOOP("VowelCalibrationDialog", "\"oo\", as in \"food\", lips relaxed (Japanese う)")},
    {"E", QT_TRANSLATE_NOOP("VowelCalibrationDialog", "\"eh\", as in \"bed\" (Japanese え)")},
    {"O", QT_TRANSLATE_NOOP("VowelCalibrationDialog", "\"oh\", as in \"go\", without gliding (Japanese お)")},
}};

} // namespace

VowelCalibrationDialog::VowelCalibrationDialog(MicrophoneInput *mic, QWidget *parent)
    : QDialog(parent)
    , m_mic(mic)
{
    setWindowTitle(tr("Calibrate vowels"));
    auto *layout = new QVBoxLayout(this);
    auto *intro = new QLabel(tr("Say each vowel in your normal voice and hold it steady, as if singing it, "
                                "until the bar is full. The next vowel starts on its own."));
    intro->setWordWrap(true);
    m_step = new QLabel;
    m_letter = new QLabel;
    QFont big = m_letter->font();
    big.setPointSize(kLetterPointSize);
    big.setBold(true);
    m_letter->setFont(big);
    m_letter->setAlignment(Qt::AlignCenter);
    m_hint = new QLabel;
    m_hint->setAlignment(Qt::AlignCenter);
    m_progress = new QProgressBar;
    m_progress->setRange(0, kTargetFrames);
    m_progress->setTextVisible(false);
    m_status = new QLabel;
    m_status->setWordWrap(true);

    auto *buttons = new QDialogButtonBox;
    m_startButton = buttons->addButton(tr("Start"), QDialogButtonBox::ActionRole);
    m_useButton = buttons->addButton(tr("Use these vowels"), QDialogButtonBox::AcceptRole);
    buttons->addButton(QDialogButtonBox::Cancel);
    m_useButton->setEnabled(false);
    connect(m_startButton, &QPushButton::clicked, this, &VowelCalibrationDialog::start);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &VowelCalibrationDialog::reject);

    layout->addWidget(intro);
    layout->addSpacing(8);
    layout->addWidget(m_step);
    layout->addWidget(m_letter);
    layout->addWidget(m_hint);
    layout->addWidget(m_progress);
    layout->addWidget(m_status);
    layout->addWidget(buttons);
    setMinimumWidth(420);

    m_poll.setInterval(kPollInterval);
    connect(&m_poll, &QTimer::timeout, this, &VowelCalibrationDialog::poll);
    showVowel();
    m_status->setText(tr("Press Start when you are ready."));
}

void VowelCalibrationDialog::start()
{
    m_vowel = 0;
    m_result.reset();
    m_useButton->setEnabled(false);
    m_startButton->setEnabled(false);
    m_startButton->setText(tr("Try again"));
    m_phase = Phase::Listening;
    m_waitedTicks = 0;
    showVowel();
    m_status->setText(tr("Listening…"));
    m_mic->analyzer().beginCapture();
    m_poll.start();
}

void VowelCalibrationDialog::showVowel()
{
    const VowelPrompt &p = kPrompts[static_cast<size_t>(m_vowel)];
    m_step->setText(tr("Vowel %1 of %2").arg(m_vowel + 1).arg(VowelCount));
    m_letter->setText(QString::fromLatin1(p.letter));
    m_hint->setText(tr(p.hint));
    m_progress->setValue(0);
}

void VowelCalibrationDialog::poll()
{
    VoiceAnalyzer &analyzer = m_mic->analyzer();
    if (!m_mic->isRunning()) {
        m_poll.stop();
        analyzer.endCapture();
        m_phase = Phase::Ready;
        m_startButton->setEnabled(true);
        m_status->setText(tr("The microphone stopped. Check it in the main window, then try again."));
        return;
    }
    if (m_phase == Phase::Pause) {
        if (++m_pauseTicks >= kPauseTicks) {
            ++m_vowel;
            showVowel();
            m_phase = Phase::Listening;
            m_waitedTicks = 0;
            m_status->setText(tr("Listening…"));
            analyzer.beginCapture();
        }
        return;
    }
    if (m_phase != Phase::Listening)
        return;

    const int frames = analyzer.capturedFrames();
    m_progress->setValue(std::min(frames, kTargetFrames));
    if (++m_waitedTicks == kQuietHintTicks && frames < kTargetFrames / 2)
        m_status->setText(tr("I can barely hear you. Speak a little louder, move closer to the microphone, "
                             "or raise Sensitivity in the main window."));
    if (frames < kTargetFrames)
        return;

    const std::optional<VoiceAnalyzer::Envelope> shape = analyzer.endCapture();
    if (!shape) { // too little usable voice after all: listen again
        analyzer.beginCapture();
        return;
    }
    m_vowels[static_cast<size_t>(m_vowel)] = *shape;
    if (m_vowel + 1 >= VowelCount) {
        finish();
        return;
    }
    m_phase = Phase::Pause;
    m_pauseTicks = 0;
    m_status->setText(tr("Got it. Next vowel…"));
}

void VowelCalibrationDialog::finish()
{
    m_poll.stop();
    m_phase = Phase::Done;
    m_result = m_vowels;
    m_startButton->setEnabled(true);
    m_useButton->setEnabled(true);
    m_step->setText(tr("Done"));
    m_letter->setText(QStringLiteral("✓"));
    m_hint->clear();
    int a = 0, b = 0;
    if (VoiceAnalyzer::closestPair(m_vowels, &a, &b) > kTooAlike) {
        m_status->setText(tr("\"%1\" and \"%2\" sounded almost the same, so the avatar may mix them up. You can use "
                             "these vowels anyway, or try again and exaggerate the mouth shapes a little.")
                              .arg(QString::fromLatin1(kPrompts[static_cast<size_t>(a)].letter),
                                   QString::fromLatin1(kPrompts[static_cast<size_t>(b)].letter)));
    } else {
        m_status->setText(tr("All five vowels recorded. Click \"Use these vowels\" to keep them."));
    }
}

void VowelCalibrationDialog::reject()
{
    m_poll.stop();
    if (m_phase == Phase::Listening)
        m_mic->analyzer().endCapture();
    QDialog::reject();
}
