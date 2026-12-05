#pragma once

#include <array>
#include <optional>
#include <span>
#include <vector>

// Vowels in the order of the VRM mouth presets: aa, ih, ou, ee, oh.
enum Vowel : int { VowelA, VowelI, VowelU, VowelE, VowelO, VowelCount, };

// What the microphone says about the mouth right now.
struct VoiceState
{
    bool speaking = false;
    float level = 0.0f;                     // 0..1: how far the voice opens the mouth
    std::array<float, VowelCount> vowels{}; // share of each vowel, sums to 1 (all 0 before any speech)
    float loudnessDb = -120.0f;             // raw input level (dBFS) for the meter
    float noiseFloorDb = -120.0f;           // adaptive room noise level (dBFS)
    float formant1Hz = 0.0f;                // last measured formants (0 = none yet), for display and tests
    float formant2Hz = 0.0f;
    float pitchHz = 0.0f;
};

// Turns microphone samples into mouth movement (lip sync), with no third-party code:
// - Speech detection: loudness above an adaptive noise floor, and the sound must be voiced (a clear
//   pitch between 70 and 400 Hz), so typing, clicks and fan noise do not open the mouth.
// - Mouth opening: how far the voice is above the speech threshold.
// - Vowel shape: the LPC spectral envelope (the resonances of the mouth) is compared with the envelope
//   of each vowel a/i/u/e/o. The templates are made by synthesising each vowel from typical formants
//   (at several vocal-tract sizes and two pitches, so low and high voices fit) and running it through
//   this same analysis, so templates and live voice share every processing step. Comparing whole envelopes (tilt removed) stays reliable when two
//   formants merge into one peak, which defeats simple peak picking on real voices.
// Works at any input sample rate (resampled to 16 kHz). Not thread-safe; feed it from one thread.
class VoiceAnalyzer
{
public:
    VoiceAnalyzer();

    // 0 = only loud, clear speech counts; 1 = quiet speech counts too.
    void setSensitivity(float amount);
    void push(std::span<const float> mono, int sampleRate);
    const VoiceState &state() const { return m_state; }
    void reset();

    static constexpr int kRate = 16000;

    // Envelope sampled on a mel-spaced grid between 200 and 3800 Hz.
    static constexpr int kGrid = 28;
    static constexpr int kSizes = 6;   // vocal-tract sizes tried per vowel
    static constexpr int kPitches = 2; // voice pitches the templates are made at (low, high)
    using Envelope = std::array<float, kGrid>;
    using VowelSet = std::array<Envelope, VowelCount>;

    // Personal vowels (calibration): while capturing, the envelope of every voiced speech frame is
    // averaged; endCapture() returns that average (normalized), or nothing if too little was heard.
    void beginCapture();
    int capturedFrames() const { return m_captureFrames; }
    std::optional<Envelope> endCapture();
    // With personal vowels set, the live voice is compared with them instead of the built-in templates.
    // They survive reset() (the microphone restarting); pass std::nullopt to go back to the built-in ones.
    void setPersonalVowels(const std::optional<VowelSet> &vowels) { m_personal = vowels; }
    bool hasPersonalVowels() const { return m_personal.has_value(); }
    // Correlation (-1..1) of the two most alike vowels in a set: near 1 means two vowels were said alike.
    static float closestPair(const VowelSet &vowels, int *first, int *second);

private:
    void analyzeFrame();
    float pitchClarity(const std::vector<float> &frame, float *pitchHz) const;
    // LPC envelope (normalized: tilt and mean removed, unit length) plus the first two peaks.
    bool envelope(const std::vector<float> &frame, float pitchHz, Envelope *shape, float *f1, float *f2) const;

    std::array<std::array<Envelope, kSizes * kPitches>, VowelCount> m_templates{};

    float m_thresholdDb = 12.0f;
    // Resampler state.
    std::vector<float> m_pending; // input samples not yet consumed by the resampler
    double m_position = 0.0;      // next output sample position, in input samples
    int m_inputRate = 0;
    // 16 kHz analysis ring.
    std::vector<float> m_samples;
    int m_sinceLastFrame = 0;
    // Speech gate.
    int m_voicedFrames = 0;
    int m_hangover = 0;
    float m_lastPitch = 0.0f;
    VoiceState m_state;
    // Calibration.
    bool m_capturing = false;
    Envelope m_captureSum = {};
    int m_captureFrames = 0;
    std::optional<VowelSet> m_personal = std::nullopt;
};
