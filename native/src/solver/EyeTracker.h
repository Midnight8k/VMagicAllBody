#pragma once

#include "solver/OneEuro.h"
#include "tracking/TrackingTypes.h"

#include <QVector2D>
#include <QVector3D>

#include <array>
#include <optional>
#include <vector>

// Eyelid closure and gaze from the face mesh, measured against the user's own eyes: how far they open,
// how far they get when they blink, how big the iris is and where it rests. Fixed limits would read
// small eyes as half shut, and eyes behind glasses as never quite closing.
// Eyes are indexed by the subject's side: 0 = right, 1 = left.
class EyeTracker
{
public:
    using FacePoints = std::array<QVector3D, kFaceLandmarkCount>; // image pixels: x right, y down, z away

    // minCutoff: the smoothing slider's One Euro cutoff (Hz).
    void setSmoothing(float minCutoff);
    // Glasses: lens reflections and frames disturb the eyelid and iris points, so closing needs less lid
    // movement, single-frame glitches are dropped and the gaze is steadier. A change measures the eyes again.
    void setGlasses(bool on);
    // Measures the user's eyes again, over the next second of tracking.
    void recalibrate();
    // The face was lost: forgets the current movement, keeps what was learned about the eyes.
    void faceLost();
    // Forgets the shown gaze (gaze tracking switched off).
    void resetGaze();

    // Closure per eye, 0 = open .. 1 = shut. Call once per frame, before gaze().
    std::array<float, 2> closure(const FacePoints &pts, float dt);
    // Shown gaze in degrees relative to the head: x > 0 toward the subject's left, y > 0 up. Held while the
    // irises are hidden (blinks); nullopt until the resting gaze is learned.
    std::optional<QVector2D> gaze(const FacePoints &pts, float dt, double time);

private:
    static constexpr size_t kRefFrames = 30;

    // Middle of the last three values: drops single-frame glitches at the cost of one frame of delay.
    class Median3
    {
    public:
        float filter(float x);
        void reset() { m_count = 0; }

    private:
        std::array<float, 3> m_last{};
        int m_count = 0;
    };

    // Opening of each eye (lid distance / eye width) with the part the cheek takes from it given back: talking
    // and smiling push the lower lid up, while a blink is the upper lid coming down.
    std::array<float, 2> measureOpening(const FacePoints &pts, float dt);
    void learnOpening(const std::array<float, 2> &ratio, float dt);
    void learnBlinkDepth(float openness, float dt);
    bool learnRestingGaze(const std::array<QVector2D, 2> &iris, float irisSize);
    std::optional<QVector2D> fuseEyes(const std::array<QVector2D, 2> &degrees) const;
    // Smooths small changes, jumps on real eye movements. nullopt: a possible movement, not confirmed yet.
    std::optional<QVector2D> filterGaze(const QVector2D &measured, double time);

    bool m_glasses = false;
    float m_minCutoff = 1.7f;

    // Eyelids: opening ratio of each open eye (learned over the first second, then followed slowly), and
    // the fraction of it left when the user blinks (learned from the blinks themselves).
    std::array<std::vector<float>, 2> m_openSamples;
    std::array<float, 2> m_open = {0.0f, 0.0f};
    float m_closedFraction = 0.0f; // 0: the starting value
    bool m_dipping = false;
    float m_dipMin = 1.0f;
    float m_dipSeconds = 0.0f;
    // Resting height of the upper and lower lid above the line through the eye corners, in eye widths.
    struct LidHeights { float upper = 0.0f, lower = 0.0f; };
    std::array<std::vector<LidHeights>, 2> m_lidSamples;
    std::array<std::optional<LidHeights>, 2> m_lidRest = {std::nullopt, std::nullopt};
    std::array<Median3, 2> m_ratioMedian;
    std::array<float, 2> m_closure = {0.0f, 0.0f};

    // Gaze: resting iris position per eye (from the middle of the eye corners, along the eye line and up,
    // in eye widths), and degrees-per-offset scale from the iris size.
    std::array<std::vector<QVector2D>, 2> m_restSamples;
    std::vector<float> m_irisSizeSamples;
    std::optional<std::array<QVector2D, 2>> m_rest = std::nullopt;
    float m_offsetToSine = 0.0f;
    float m_noise = 0.0f; // frame-to-frame noise of the measured gaze (degrees)
    std::optional<QVector2D> m_previous = std::nullopt; // last measured
    std::optional<QVector2D> m_filtered = std::nullopt;
    std::optional<QVector2D> m_pending = std::nullopt; // possible eye movement waiting for confirmation
    int m_pendingFrames = 0;
    std::optional<QVector2D> m_shown = std::nullopt;
    float m_moveTime = 0.0f; // > 0 while an eye movement is under way (the shown gaze follows closely)
    std::array<OneEuro, 2> m_filter{};
    std::array<Median3, 2> m_gazeMedian;
};
