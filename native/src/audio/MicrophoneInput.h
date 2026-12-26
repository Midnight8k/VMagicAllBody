#pragma once

#include "audio/VoiceAnalyzer.h"

#include <QAudioDevice>
#include <QAudioFormat>
#include <QByteArray>
#include <QObject>

#include <memory>
#include <vector>

class QAudioSource;
class QIODevice;

// Captures one microphone and feeds it to a VoiceAnalyzer on the thread that owns this object
// (the GUI thread: the analysis costs well under 1 ms per 10 ms of audio).
class MicrophoneInput : public QObject
{
    Q_OBJECT

public:
    explicit MicrophoneInput(QObject *parent = nullptr);
    ~MicrophoneInput() override;
    Q_DISABLE_COPY_MOVE(MicrophoneInput)

    // Starts capturing from `device` (stopping any previous one). Returns false and sets `error` on failure.
    bool start(const QAudioDevice &device, QString *error);
    // Reads audio in `format` from `stream` instead of a microphone (the unit tests use this, so that they
    // never listen to the real one). `stream` must be open and outlive the capture.
    void startFrom(QIODevice *stream, const QAudioFormat &format);
    void stop();
    bool isRunning() const { return m_io != nullptr; }
    QAudioDevice device() const { return m_device; }

    void setSensitivity(float amount) { m_analyzer.setSensitivity(amount); }
    const VoiceState &voice() const { return m_analyzer.state(); }
    // For vowel calibration and personal vowels (the analyzer lives as long as this object).
    VoiceAnalyzer &analyzer() { return m_analyzer; }

signals:
    // Capture stopped on its own (device unplugged, access revoked, driver error).
    void failed(const QString &message);

private:
    void readAvailable();

    std::unique_ptr<QAudioSource> m_source;
    QIODevice *m_io = nullptr; // where the audio comes from; m_source owns it, except after startFrom()
    QAudioDevice m_device;
    QAudioFormat m_format;
    VoiceAnalyzer m_analyzer;
    std::vector<float> m_mono;
    QByteArray m_carry; // bytes of an incomplete audio frame from the previous read
};
