#include "audio/VoiceAnalyzer.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>
#include <numeric>

namespace {

constexpr int kFrame = 400;         // 25 ms analysis window at 16 kHz
constexpr int kHop = 160;           // 10 ms between analyses
constexpr int kLpcOrder = 14;
constexpr float kPreEmphasis = 0.97f;
constexpr float kMinPitchHz = 70.0f;
constexpr float kMaxPitchHz = 400.0f;
constexpr float kOctavePeakFraction = 0.9f;
constexpr double kMinLagWindowHz = 60.0;
constexpr double kLagWindowPitchFraction = 0.5; // smoothing grows with the harmonic spacing

// Speech gate.
constexpr float kVoicedClarity = 0.45f;    // normalized autocorrelation needed to call a frame voiced
constexpr float kMinSpeechDb = -65.0f;     // nothing quieter than this is speech, whatever the room
constexpr float kGateOffDb = 4.0f;         // speech ends this far below the start threshold
constexpr int kOnsetFrames = 2;            // voiced frames in a row needed to start (20 ms)
constexpr int kHangoverFrames = 15;        // keep "speaking" 150 ms through short pauses
constexpr float kThresholdStrictDb = 20.0f; // sensitivity 0
constexpr float kThresholdLooseDb = 6.0f;   // sensitivity 1
// Noise floor: follows quiet frames down quickly, creeps up slowly (seconds) while nobody speaks.
constexpr float kInitialFloorDb = -60.0f;
constexpr float kFloorDown = 0.2f;
constexpr float kFloorUpQuiet = 0.003f;
constexpr float kFloorUpSpeaking = 0.0005f;
constexpr float kMinFloorDb = -100.0f;
constexpr float kMaxFloorDb = -20.0f;

// Mouth opening: 0 at the speech threshold, 1 this many dB above it; opens fast, closes a bit slower.
constexpr float kLevelRangeDb = 24.0f;
constexpr float kLevelAttack = 0.6f;
constexpr float kLevelRelease = 0.25f;
constexpr float kVowelFollow = 0.3f;

// Envelope grid and the first-two-peak readout (peaks are only reported, not used to classify).
constexpr float kGridMinHz = 200.0f;
constexpr float kGridMaxHz = 3800.0f;
constexpr float kF1Min = 200.0f;
constexpr float kF1Max = 1100.0f;
constexpr float kF2Max = 3200.0f;
constexpr float kMinFormantGap = 150.0f;
constexpr float kPeakStepHz = 20.0f;

// Typical adult formants F1-F4 (Hz) of the five vowels VRM mouths use (Japanese-style a i u e o) and
// the bandwidths used to draw their envelopes. Each is tried at these vocal-tract sizes (formants scale
// up for shorter tracts: higher and children's voices).
struct VowelFormants { float f[4]; };
constexpr std::array<VowelFormants, VowelCount> kVowelFormants{{
    {{750.0f, 1250.0f, 2600.0f, 3500.0f}}, // a
    {{320.0f, 2300.0f, 3000.0f, 3700.0f}}, // i
    {{350.0f, 1400.0f, 2400.0f, 3400.0f}}, // u
    {{500.0f, 1900.0f, 2600.0f, 3500.0f}}, // e
    {{500.0f, 850.0f, 2500.0f, 3400.0f}},  // o
}};
constexpr float kBandwidths[4] = {80.0f, 100.0f, 150.0f, 200.0f};
constexpr std::array<float, VoiceAnalyzer::kSizes> kTractScales{0.85f, 0.92f, 1.0f, 1.08f, 1.16f, 1.25f};
constexpr std::array<float, VoiceAnalyzer::kPitches> kTemplatePitchesHz{115.0f, 210.0f};
// Voices below this pitch use the low-pitch templates with tract sizes 0.85-1.08; higher voices the
// high-pitch templates with sizes 1.0-1.25 (indices into kTractScales).
constexpr float kHighVoicePitchHz = 160.0f;
constexpr std::array<int, VoiceAnalyzer::kPitches> kFirstSize{0, 2};
constexpr std::array<int, VoiceAnalyzer::kPitches> kLastSize{3, 5};
constexpr int kTemplateSamples = 1600; // 100 ms: long enough for the resonators to settle
constexpr int kMinCaptureFrames = 20;   // a calibration vowel needs at least 200 ms of voiced speech
// How sharply the best-matching vowel wins (softmax over envelope correlations).
constexpr float kMatchSharpness = 15.0f;

float melOf(float hz) { return 2595.0f * std::log10(1.0f + hz / 700.0f); }
float hzOfMel(float mel) { return 700.0f * (std::pow(10.0f, mel / 2595.0f) - 1.0f); }

const std::array<float, VoiceAnalyzer::kGrid> &gridHz()
{
    static const std::array<float, VoiceAnalyzer::kGrid> grid = [] {
        std::array<float, VoiceAnalyzer::kGrid> g{};
        const float lo = melOf(kGridMinHz);
        const float hi = melOf(kGridMaxHz);
        for (int i = 0; i < VoiceAnalyzer::kGrid; ++i)
            g[static_cast<size_t>(i)] = hzOfMel(lo + (hi - lo) * static_cast<float>(i) / (VoiceAnalyzer::kGrid - 1));
        return g;
    }();
    return grid;
}

// Removes the straight-line trend (spectral tilt: voice source, microphone) and the mean, then scales
// to unit length, so two envelopes compare by shape alone (their dot product is a correlation).
bool normalizeShape(VoiceAnalyzer::Envelope &e)
{
    constexpr int n = VoiceAnalyzer::kGrid;
    float sx = 0.0f, sy = 0.0f, sxx = 0.0f, sxy = 0.0f;
    for (int i = 0; i < n; ++i) {
        const auto x = static_cast<float>(i);
        sx += x;
        sy += e[static_cast<size_t>(i)];
        sxx += x * x;
        sxy += x * e[static_cast<size_t>(i)];
    }
    const float slope = (n * sxy - sx * sy) / (n * sxx - sx * sx);
    const float offset = (sy - slope * sx) / n;
    float norm = 0.0f;
    for (int i = 0; i < n; ++i) {
        float &v = e[static_cast<size_t>(i)];
        v -= offset + slope * static_cast<float>(i);
        norm += v * v;
    }
    norm = std::sqrt(norm);
    if (norm < 1.0e-6f)
        return false;
    for (float &v : e)
        v /= norm;
    return true;
}

float toDb(float rms) { return 20.0f * std::log10(std::max(rms, 1.0e-6f)); }

} // namespace

VoiceAnalyzer::VoiceAnalyzer()
{
    // Template of each vowel at each vocal-tract size and pitch: synthesise the vowel (pulse train through
    // its formant resonances) and analyse it exactly like the live voice.
    for (int v = 0; v < VowelCount; ++v) {
        for (int k = 0; k < kSizes; ++k) {
            for (int p = 0; p < kPitches; ++p) {
                const float pitch = kTemplatePitchesHz[static_cast<size_t>(p)];
                std::vector<float> x(static_cast<size_t>(kTemplateSamples), 0.0f);
                const auto period = static_cast<size_t>(kRate / pitch);
                for (size_t i = 0; i < x.size(); i += period)
                    x[i] = 1.0f;
                for (int f = 0; f < 4; ++f) {
                    const float hz = kVowelFormants[static_cast<size_t>(v)].f[f] * kTractScales[static_cast<size_t>(k)];
                    const float r = std::exp(-std::numbers::pi_v<float> * kBandwidths[f] / kRate);
                    const float a1 = 2.0f * r * std::cos(2.0f * std::numbers::pi_v<float> * hz / kRate);
                    const float a2 = -r * r;
                    float y1 = 0.0f, y2 = 0.0f;
                    for (float &s : x) {
                        const float y = (1.0f - r) * s + a1 * y1 + a2 * y2;
                        y2 = y1;
                        y1 = y;
                        s = y;
                    }
                }
                const std::vector<float> frame(x.end() - kFrame, x.end());
                float f1 = 0.0f, f2 = 0.0f;
                envelope(frame, pitch, &m_templates[static_cast<size_t>(v)][static_cast<size_t>(k * kPitches + p)], &f1, &f2);
            }
        }
    }
    reset();
}

void VoiceAnalyzer::setSensitivity(float amount)
{
    amount = std::clamp(amount, 0.0f, 1.0f);
    m_thresholdDb = kThresholdStrictDb + (kThresholdLooseDb - kThresholdStrictDb) * amount;
}

void VoiceAnalyzer::reset()
{
    m_pending.clear();
    m_position = 0.0;
    m_inputRate = 0;
    m_samples.clear();
    m_sinceLastFrame = 0;
    m_voicedFrames = 0;
    m_hangover = 0;
    m_lastPitch = 0.0f;
    m_state = VoiceState{};
    m_state.noiseFloorDb = kInitialFloorDb;
    m_capturing = false;
    m_captureSum = {};
    m_captureFrames = 0;
    // m_personal (calibrated vowels) is deliberately kept: it belongs to the speaker, not the stream.
}

void VoiceAnalyzer::beginCapture()
{
    m_capturing = true;
    m_captureSum = {};
    m_captureFrames = 0;
}

std::optional<VoiceAnalyzer::Envelope> VoiceAnalyzer::endCapture()
{
    m_capturing = false;
    if (m_captureFrames < kMinCaptureFrames)
        return std::nullopt;
    Envelope average = m_captureSum;
    if (!normalizeShape(average))
        return std::nullopt;
    return average;
}

float VoiceAnalyzer::closestPair(const VowelSet &vowels, int *first, int *second)
{
    float best = -1.0f;
    for (int a = 0; a < VowelCount; ++a) {
        for (int b = a + 1; b < VowelCount; ++b) {
            const auto &x = vowels[static_cast<size_t>(a)];
            const auto &y = vowels[static_cast<size_t>(b)];
            const float c = std::inner_product(x.begin(), x.end(), y.begin(), 0.0f);
            if (c > best) {
                best = c;
                if (first)
                    *first = a;
                if (second)
                    *second = b;
            }
        }
    }
    return best;
}

void VoiceAnalyzer::push(std::span<const float> mono, int sampleRate)
{
    if (sampleRate <= 0)
        return;
    if (sampleRate != m_inputRate) {
        m_pending.clear();
        m_position = 0.0;
        m_inputRate = sampleRate;
    }
    m_pending.insert(m_pending.end(), mono.begin(), mono.end());

    // Resample to 16 kHz: box low-pass over one output period (enough below the 4 kHz we analyse),
    // or plain copy / linear interpolation when the input is already at or below 16 kHz.
    const double step = static_cast<double>(sampleRate) / kRate;
    const double half = std::max(step, 1.0) * 0.5;
    while (m_position + half + 1.0 < static_cast<double>(m_pending.size())) {
        float out = 0.0f;
        if (step > 1.0) {
            const auto first = static_cast<size_t>(std::ceil(m_position - half));
            const auto last = static_cast<size_t>(std::floor(m_position + half));
            float sum = 0.0f;
            for (size_t i = first; i <= last; ++i)
                sum += m_pending[i];
            out = sum / static_cast<float>(last - first + 1);
        } else {
            const auto i = static_cast<size_t>(m_position);
            const auto t = static_cast<float>(m_position - static_cast<double>(i));
            out = m_pending[i] + (m_pending[i + 1] - m_pending[i]) * t;
        }
        m_samples.push_back(out);
        if (++m_sinceLastFrame >= kHop && static_cast<int>(m_samples.size()) >= kFrame) {
            m_sinceLastFrame = 0;
            analyzeFrame();
        }
        if (m_samples.size() > static_cast<size_t>(4 * kFrame))
            m_samples.erase(m_samples.begin(), m_samples.end() - kFrame);
        m_position += step;
    }
    const auto consumed = static_cast<size_t>(std::max(0.0, std::floor(m_position - half) - 1.0));
    if (consumed > 0) {
        m_pending.erase(m_pending.begin(), m_pending.begin() + static_cast<std::ptrdiff_t>(consumed));
        m_position -= static_cast<double>(consumed);
    }
}

float VoiceAnalyzer::pitchClarity(const std::vector<float> &frame, float *pitchHz) const
{
    const float mean = std::accumulate(frame.begin(), frame.end(), 0.0f) / static_cast<float>(frame.size());
    const auto minLag = static_cast<int>(kRate / kMaxPitchHz);
    const auto maxLag = static_cast<int>(kRate / kMinPitchHz);
    const int n = static_cast<int>(frame.size());
    std::vector<float> corr;
    float best = 0.0f;
    for (int lag = minLag; lag <= maxLag && lag < n / 2; ++lag) {
        float xy = 0.0f, xx = 0.0f, yy = 0.0f;
        for (int i = 0; i + lag < n; ++i) {
            const float a = frame[static_cast<size_t>(i)] - mean;
            const float b = frame[static_cast<size_t>(i + lag)] - mean;
            xy += a * b;
            xx += a * a;
            yy += b * b;
        }
        corr.push_back(xy / std::sqrt(std::max(xx * yy, 1.0e-12f)));
        best = std::max(best, corr.back());
    }
    // A periodic voice also matches itself at 2x, 3x... its period, sometimes slightly better; take the
    // shortest period (highest pitch) that is a local peak nearly as strong as the best one.
    int bestLag = 0;
    for (size_t i = 1; i + 1 < corr.size(); ++i) {
        if (corr[i] >= kOctavePeakFraction * best && corr[i] >= corr[i - 1] && corr[i] >= corr[i + 1]) {
            bestLag = minLag + static_cast<int>(i);
            break;
        }
    }
    *pitchHz = bestLag > 0 ? static_cast<float>(kRate) / static_cast<float>(bestLag) : 0.0f;
    return best;
}

bool VoiceAnalyzer::envelope(const std::vector<float> &frame, float pitchHz, Envelope *shape, float *f1, float *f2) const
{
    // Pre-emphasis + Hamming window, then LPC (autocorrelation method, Levinson-Durbin).
    const int n = static_cast<int>(frame.size());
    std::vector<float> x(frame.size());
    for (int i = 0; i < n; ++i) {
        const float pre = frame[static_cast<size_t>(i)] - (i > 0 ? kPreEmphasis * frame[static_cast<size_t>(i - 1)] : 0.0f);
        const float w = 0.54f - 0.46f * std::cos(2.0f * std::numbers::pi_v<float> * static_cast<float>(i) / static_cast<float>(n - 1));
        x[static_cast<size_t>(i)] = pre * w;
    }
    std::array<double, kLpcOrder + 1> r{};
    for (int lag = 0; lag <= kLpcOrder; ++lag) {
        double s = 0.0;
        for (int i = 0; i + lag < n; ++i)
            s += static_cast<double>(x[static_cast<size_t>(i)]) * x[static_cast<size_t>(i + lag)];
        r[static_cast<size_t>(lag)] = s;
    }
    if (r[0] <= 1.0e-12)
        return false;
    r[0] *= 1.0 + 1.0e-4; // slight white-noise correction keeps the recursion stable
    // Gaussian lag window: smooths the envelope (more for higher voices, whose harmonics are further
    // apart) so the formants, not single harmonics, make the peaks.
    const double smoothHz = std::max(kMinLagWindowHz, kLagWindowPitchFraction * pitchHz);
    for (int lag = 1; lag <= kLpcOrder; ++lag) {
        const double t = 2.0 * std::numbers::pi * smoothHz * lag / kRate;
        r[static_cast<size_t>(lag)] *= std::exp(-0.5 * t * t);
    }
    std::array<double, kLpcOrder + 1> a{};
    a[0] = 1.0;
    double err = r[0];
    for (int i = 1; i <= kLpcOrder; ++i) {
        double acc = r[static_cast<size_t>(i)];
        for (int j = 1; j < i; ++j)
            acc += a[static_cast<size_t>(j)] * r[static_cast<size_t>(i - j)];
        const double k = -acc / err;
        std::array<double, kLpcOrder + 1> prev = a;
        for (int j = 1; j < i; ++j)
            a[static_cast<size_t>(j)] = prev[static_cast<size_t>(j)] + k * prev[static_cast<size_t>(i - j)];
        a[static_cast<size_t>(i)] = k;
        err *= 1.0 - k * k;
        if (err <= 0.0)
            return false;
    }

    auto powerAt = [&a](double hz) {
        const double w = 2.0 * std::numbers::pi * hz / kRate;
        std::complex<double> sum(1.0, 0.0);
        for (int k = 1; k <= kLpcOrder; ++k)
            sum += a[static_cast<size_t>(k)] * std::polar(1.0, -w * k);
        return 1.0 / std::max(std::norm(sum), 1.0e-12);
    };
    for (int i = 0; i < kGrid; ++i)
        (*shape)[static_cast<size_t>(i)] = static_cast<float>(10.0 * std::log10(powerAt(gridHz()[static_cast<size_t>(i)])));
    if (!normalizeShape(*shape))
        return false;

    // First two envelope peaks, reported for display and diagnostics.
    *f1 = 0.0f;
    *f2 = 0.0f;
    double prev1 = powerAt(kF1Min - kPeakStepHz);
    double cur = powerAt(kF1Min);
    for (float hz = kF1Min; hz <= kF2Max; hz += kPeakStepHz) {
        const double next = powerAt(hz + kPeakStepHz);
        if (cur > prev1 && cur >= next) {
            if (*f1 <= 0.0f && hz <= kF1Max)
                *f1 = hz;
            else if (*f1 > 0.0f && hz >= *f1 + kMinFormantGap) {
                *f2 = hz;
                break;
            }
        }
        prev1 = cur;
        cur = next;
    }
    return true;
}

void VoiceAnalyzer::analyzeFrame()
{
    const std::vector<float> frame(m_samples.end() - kFrame, m_samples.end());
    double energy = 0.0;
    for (float v : frame)
        energy += static_cast<double>(v) * v;
    const float db = toDb(static_cast<float>(std::sqrt(energy / kFrame)));
    m_state.loudnessDb = db;

    float pitch = 0.0f;
    const bool voiced = pitchClarity(frame, &pitch) > kVoicedClarity;
    if (voiced)
        m_lastPitch = pitch;

    // Speech gate with hysteresis, onset confirmation and hangover.
    float &floorDb = m_state.noiseFloorDb;
    const float snr = db - floorDb;
    const bool loudEnough = db > kMinSpeechDb && snr > m_thresholdDb;
    const bool stillLoud = db > kMinSpeechDb && snr > m_thresholdDb - kGateOffDb;
    m_voicedFrames = voiced && loudEnough ? m_voicedFrames + 1 : 0;
    if (!m_state.speaking && m_voicedFrames >= kOnsetFrames) {
        m_state.speaking = true;
        m_hangover = kHangoverFrames;
    } else if (m_state.speaking) {
        m_hangover = stillLoud ? kHangoverFrames : m_hangover - 1;
        if (m_hangover <= 0)
            m_state.speaking = false;
    }

    // Noise floor (after the gate, so speech itself barely moves it).
    if (db < floorDb)
        floorDb += (db - floorDb) * kFloorDown;
    else
        floorDb += (db - floorDb) * (m_state.speaking ? kFloorUpSpeaking : kFloorUpQuiet);
    floorDb = std::clamp(floorDb, kMinFloorDb, kMaxFloorDb);

    // Mouth opening.
    const float target = m_state.speaking && stillLoud
                             ? std::clamp((snr - (m_thresholdDb - kGateOffDb)) / kLevelRangeDb, 0.0f, 1.0f)
                             : 0.0f;
    m_state.level += (target - m_state.level) * (target > m_state.level ? kLevelAttack : kLevelRelease);

    // Vowel shape, only from voiced speech: correlate the envelope with every vowel template (best
    // vocal-tract size each), then a softmax turns the correlations into shares.
    Envelope shape = {};
    float f1 = 0.0f, f2 = 0.0f;
    if (m_state.speaking && voiced && stillLoud && envelope(frame, m_lastPitch, &shape, &f1, &f2)) {
        m_state.formant1Hz = f1;
        m_state.formant2Hz = f2;
        m_state.pitchHz = m_lastPitch;
        if (m_capturing) {
            for (int i = 0; i < kGrid; ++i)
                m_captureSum[static_cast<size_t>(i)] += shape[static_cast<size_t>(i)];
            ++m_captureFrames;
        }
        // Only vocal-tract sizes that go with the voice's pitch: a 'u' from a small tract looks like an 'e'
        // from a large one, and deep voices rarely come from small tracts (or high voices from large ones).
        const int p = m_lastPitch < kHighVoicePitchHz ? 0 : 1;
        std::array<float, VowelCount> score{};
        for (int v = 0; v < VowelCount; ++v) {
            float best = -1.0f;
            if (m_personal) {
                // Calibrated: the speaker's own vowels.
                const Envelope &t = (*m_personal)[static_cast<size_t>(v)];
                best = std::inner_product(shape.begin(), shape.end(), t.begin(), 0.0f);
            } else {
                for (int k = kFirstSize[static_cast<size_t>(p)]; k <= kLastSize[static_cast<size_t>(p)]; ++k) {
                    const Envelope &t = m_templates[static_cast<size_t>(v)][static_cast<size_t>(k * kPitches + p)];
                    best = std::max(best, std::inner_product(shape.begin(), shape.end(), t.begin(), 0.0f));
                }
            }
            score[static_cast<size_t>(v)] = best;
        }
        const float top = *std::max_element(score.begin(), score.end());
        std::array<float, VowelCount> w{};
        float total = 0.0f;
        for (int v = 0; v < VowelCount; ++v) {
            w[static_cast<size_t>(v)] = std::exp(kMatchSharpness * (score[static_cast<size_t>(v)] - top));
            total += w[static_cast<size_t>(v)];
        }
        const bool first = std::accumulate(m_state.vowels.begin(), m_state.vowels.end(), 0.0f) <= 0.0f;
        for (int v = 0; v < VowelCount; ++v) {
            const float share = w[static_cast<size_t>(v)] / total;
            float &cur = m_state.vowels[static_cast<size_t>(v)];
            cur = first ? share : cur + (share - cur) * kVowelFollow;
        }
    }
}
