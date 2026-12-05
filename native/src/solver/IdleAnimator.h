#pragma once

#include <QQuaternion>
#include <QVector2D>

#include <random>

// Which idle behaviours run. All off by default; the app turns them on from its settings.
struct IdleOptions
{
    bool autoBlink = false;             // blink by itself while the face is not tracked
    bool autoBlinkWhileTracked = false; // ...and also while it is (camera blinks still win)
    bool reactiveBlinks = false;        // extra blinks on head turns and when you start talking
    bool eyeMotion = false;             // small random eye movements (micro-saccades)
    bool lookAtViewer = false;          // eyes counter head turns to keep eye contact with the camera
    bool idleHead = false;              // gentle head motion while the face is not tracked
    bool breathing = false;             // breathing motion of chest and shoulders
};

struct IdleInputs
{
    float faceWeight = 0.0f;    // head tracking weight: 1 = face fully tracked, 0 = not tracked
    QQuaternion headWorld;      // the head's current (tracked or rest) world rotation
    bool speaking = false;      // the microphone hears speech
};

struct IdleOutput
{
    float blink = 0.0f;         // automatic blink, 0 open .. 1 closed, both eyes
    float eyeYaw = 0.0f;        // degrees, + = toward the avatar's left
    float eyePitch = 0.0f;      // degrees, + = up
    QQuaternion head;           // extra head rotation (the caller splits it over neck and head)
    float breath = 0.0f;        // 0 = breathed out (rest) .. 1 = a normal breath in; deep breaths reach about 1.8
};

// Keeps the avatar alive when tracking is quiet, modelled on VMagicMirror (docs/VMagicMirror-idle-animation-RE.md):
// VRMAutoBlink, BehaviorBasedAutoBlinkAdjust, EyeJitter, EyeLookAt (main camera), NonImageBasedMotion
// (Jitter) and WaitingBodyMotion. Every output is a fallback or a small additive offset; the caller
// combines it so that tracked values always win. Not thread-safe; deterministic for a given seed.
class IdleAnimator
{
public:
    explicit IdleAnimator(unsigned seed);

    void update(float dt, const IdleInputs &in, const IdleOptions &options);
    const IdleOutput &output() const { return m_out; }
    int blinksStarted() const { return m_blinksStarted; } // for tests
    int breathsStarted() const { return m_breathsStarted; }
    int deepBreaths() const { return m_deepBreaths; }

private:
    float uniform(float lo, float hi);
    void startBlink(int count);
    void updateBlink(float dt, const IdleInputs &in, const IdleOptions &options);
    void updateEyes(float dt, const IdleInputs &in, const IdleOptions &options);
    void updateHead(float dt, const IdleInputs &in, const IdleOptions &options);
    void startBreath(bool speaking);
    void updateBreath(float dt, const IdleInputs &in, const IdleOptions &options);

    std::mt19937 m_rng;
    IdleOutput m_out;
    int m_blinksStarted = 0;

    // Blink
    float m_blinkCountdown = 0.0f;
    float m_blinkTime = -1.0f; // seconds into the current blink, < 0 when not blinking
    int m_blinksLeft = 0;
    float m_reactiveCooldown = 0.0f;
    QQuaternion m_headReference;
    bool m_hasHeadReference = false;
    bool m_wasSpeaking = false;

    // Eyes
    float m_eyeCountdown = 0.0f;
    QVector2D m_eyeTarget;
    QVector2D m_eyeRate;

    // Head (damped spring toward a slowly changing random goal)
    float m_headCountdown = 0.0f;
    QVector2D m_headGoal;   // yaw, pitch (degrees)
    QVector2D m_headTarget;
    QVector2D m_headAngle;
    QVector2D m_headSpeed;

    // Breath: one breath at a time, each with its own length and depth (own random stream, so the
    // other behaviours stay the same for a given seed).
    std::mt19937 m_breathRng;
    float m_breathTime = 0.0f;   // seconds into the current breath
    float m_inhaleTime = 0.0f;   // in-breath, out-breath and pause lengths of the current breath
    float m_exhaleTime = 0.0f;
    float m_pauseTime = 0.0f;
    float m_breathDepth = 0.0f;
    float m_deepCountdown = 0.0f; // seconds to the next deep breath (sigh)
    float m_breathWeight = 0.0f;  // eases the motion in and out when the switch changes
    int m_breathsStarted = 0;
    int m_deepBreaths = 0;
};
