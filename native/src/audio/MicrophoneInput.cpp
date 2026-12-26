#include "audio/MicrophoneInput.h"

#include <QAudioSource>
#include <QIODevice>

namespace {

constexpr int kBufferMs = 40; // small device buffer keeps the mouth in step with the voice

} // namespace

MicrophoneInput::MicrophoneInput(QObject *parent)
    : QObject(parent)
{
}

MicrophoneInput::~MicrophoneInput()
{
    stop();
}

bool MicrophoneInput::start(const QAudioDevice &device, QString *error)
{
    stop();
    if (device.isNull()) {
        if (error)
            *error = tr("no microphone selected");
        return false;
    }
    // Prefer mono float at the device's own rate; fall back to whatever the device prefers.
    QAudioFormat format = device.preferredFormat();
    QAudioFormat wanted = format;
    wanted.setChannelCount(1);
    wanted.setSampleFormat(QAudioFormat::Float);
    if (device.isFormatSupported(wanted))
        format = wanted;
    if (!format.isValid() || format.channelCount() < 1) {
        if (error)
            *error = tr("the microphone reports no usable audio format");
        return false;
    }

    auto source = std::make_unique<QAudioSource>(device, format);
    source->setBufferSize(format.bytesForDuration(kBufferMs * 1000));
    QIODevice *io = source->start();
    if (!io || source->error() != QAudio::NoError) {
        if (error)
            *error = tr("the microphone could not be opened (error %1)").arg(static_cast<int>(source->error()));
        return false;
    }
    connect(source.get(), &QAudioSource::stateChanged, this, [this](QAudio::State state) {
        if (state == QAudio::StoppedState && m_source && m_source->error() != QAudio::NoError) {
            const int code = static_cast<int>(m_source->error());
            // Tear down after this signal returns: the source must not be deleted while it is emitting.
            QMetaObject::invokeMethod(this, [this, code] {
                stop();
                emit failed(tr("the microphone stopped (error %1)").arg(code));
            }, Qt::QueuedConnection);
        }
    });
    startFrom(io, format);
    m_source = std::move(source);
    m_device = device;
    return true;
}

void MicrophoneInput::startFrom(QIODevice *stream, const QAudioFormat &format)
{
    stop();
    connect(stream, &QIODevice::readyRead, this, &MicrophoneInput::readAvailable);
    m_io = stream;
    m_format = format;
}

void MicrophoneInput::stop()
{
    if (!m_io)
        return;
    m_io->disconnect(this);
    m_io = nullptr;
    if (m_source) {
        m_source->disconnect(this);
        m_source->stop();
        m_source.reset();
    }
    m_device = QAudioDevice();
    m_carry.clear();
    m_analyzer.reset();
}

void MicrophoneInput::readAvailable()
{
    if (!m_io)
        return;
    const QByteArray data = m_carry + m_io->readAll();
    const int frameBytes = m_format.bytesPerFrame();
    const int sampleBytes = m_format.bytesPerSample();
    const int channels = m_format.channelCount();
    if (frameBytes <= 0 || sampleBytes <= 0 || channels <= 0)
        return;
    const qsizetype frames = data.size() / frameBytes;
    m_carry = data.mid(frames * frameBytes);
    m_mono.resize(static_cast<size_t>(frames));
    const char *p = data.constData();
    for (qsizetype f = 0; f < frames; ++f) {
        float sum = 0.0f;
        for (int c = 0; c < channels; ++c)
            sum += m_format.normalizedSampleValue(p + f * frameBytes + c * sampleBytes);
        m_mono[static_cast<size_t>(f)] = sum / static_cast<float>(channels);
    }
    m_analyzer.push(m_mono, m_format.sampleRate());
}
