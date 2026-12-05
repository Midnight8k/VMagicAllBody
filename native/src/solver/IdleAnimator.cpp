#include "solver/IdleAnimator.h"

#include <QVector3D>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace {

// VRMAutoBlink defaults.
constexpr float kBlinkClose = 0.05f;
constexpr float kBlinkHold = 0.04f;
constexpr float kBlinkOpen = 0.10f;
constexpr float kBlinkMinInterval = 3.0f;
constexpr float kBlinkMaxInterval = 12.0f;
constexpr float kDoubleBlinkChance = 0.2f;
// BehaviorBasedAutoBlinkAdjust defaults.
constexpr float kHeadTurnBlinkDegrees = 25.0f;
constexpr float kHeadReferenceFollowDegPerSec = 10.0f;
constexpr float kHeadTurnBlinkChance = 1.0f;
constexpr float kSpeechStartBlinkChance = 0.3f;
constexpr float kReactiveBlinkCooldown = 2.0f;
// EyeJitter defaults; EyeBoneAngleSetter turns a rate of 1 into 35 degrees of gaze, which the model's
// own VRM look-at range map then scales down to its eye-bone (or expression) range.
constexpr float kEyeChangeMin = 0.4f;
constexpr float kEyeChangeMax = 2.0f;
constexpr float kEyeRateX = 0.5f;
constexpr float kEyeRateY = 0.3f;
constexpr float kEyeSpeed = 11.0f;
constexpr float kRateToDegrees = 35.0f;
// Looking at the viewer (camera straight in front of the avatar, +Z): eyes counter the head turn,
// up to this angle.
constexpr float kLookAtLimitDegrees = 25.0f;
// NonImageBasedMotion / Jitter defaults.
constexpr float kHeadChangeMin = 1.5f;
constexpr float kHeadChangeMax = 6.0f;
constexpr float kHeadYawRange = 8.0f;
constexpr float kHeadPitchRange = 3.0f;
constexpr float kHeadGoalSpeed = 12.0f;
constexpr float kHeadDamping = 10.0f;
constexpr float kHeadStiffness = 50.0f;
constexpr float kTalkingChangeScale = 0.5f;    // new head targets twice as often while talking
constexpr float kEyesLeadChance = 0.9f;        // keepEyeCenterProbability 0.1
constexpr float kEyesLeadRate = 0.4f;
// Breathing (VMagicMirror's WaitingBodyMotion is a plain sine; this follows how people breathe at rest):
// - 13-18 breaths a minute, each a little different in length and depth;
// - a quicker, eased in-breath, a passive out-breath that slows as it ends, then a short pause;
// - a deep breath (sigh) every 30-75 s;
// - while talking, quick in-breaths and long out-breaths, and no sighs.
constexpr float kBreathMinSeconds = 3.4f;
constexpr float kBreathMaxSeconds = 4.6f;
constexpr float kBreathMinDepth = 0.85f;
constexpr float kBreathMaxDepth = 1.1f;
constexpr float kInhaleShare = 0.38f;
constexpr float kInhaleShareJitter = 0.03f;
constexpr float kExhaleShare = 0.47f; // the rest of the breath is the pause
constexpr float kExhaleSettle = 3.0f; // how much the out-breath slows toward its end (exponential)
constexpr float kDeepMinInterval = 30.0f;
constexpr float kDeepMaxInterval = 75.0f;
constexpr float kDeepMinSeconds = 6.0f;
constexpr float kDeepMaxSeconds = 7.0f;
constexpr float kDeepDepth = 1.8f;
constexpr float kDeepInhaleShare = 0.45f;
constexpr float kDeepExhaleShare = 0.5f;
constexpr float kSpeechBreathMinSeconds = 4.0f;
constexpr float kSpeechBreathMaxSeconds = 6.0f;
constexpr float kSpeechBreathDepth = 0.9f;
constexpr float kSpeechInhaleShare = 0.15f;
constexpr float kSpeechExhaleShare = 0.8f;
constexpr float kBreathFadePerSecond = 2.0f;
constexpr unsigned kBreathSeedSalt = 0x9e3779b9u;

constexpr float kRadToDeg = 180.0f / std::numbers::pi_v<float>;

} // namespace

IdleAnimator::IdleAnimator(unsigned seed)
    : m_rng(seed)
    , m_breathRng(seed ^ kBreathSeedSalt)
{
    m_blinkCountdown = uniform(kBlinkMinInterval, kBlinkMaxInterval);
    m_eyeCountdown = uniform(kEyeChangeMin, kEyeChangeMax);
    m_headCountdown = uniform(kHeadChangeMin, kHeadChangeMax);
    m_deepCountdown = std::uniform_real_distribution<float>(kDeepMinInterval, kDeepMaxInterval)(m_breathRng);
    startBreath(false);
    // Start somewhere in the first breath, so two avatars started together do not breathe in step.
    m_breathTime = std::uniform_real_distribution<float>(0.0f, m_inhaleTime + m_exhaleTime + m_pauseTime)(m_breathRng);
}

void IdleAnimator::startBreath(bool speaking)
{
    auto random = [this](float lo, float hi) { return std::uniform_real_distribution<float>(lo, hi)(m_breathRng); };
    float seconds = random(kBreathMinSeconds, kBreathMaxSeconds);
    float inhale = kInhaleShare + random(-kInhaleShareJitter, kInhaleShareJitter);
    float exhale = kExhaleShare;
    m_breathDepth = random(kBreathMinDepth, kBreathMaxDepth);
    if (speaking) {
        seconds = random(kSpeechBreathMinSeconds, kSpeechBreathMaxSeconds);
        inhale = kSpeechInhaleShare;
        exhale = kSpeechExhaleShare;
        m_breathDepth = kSpeechBreathDepth;
    } else if (m_deepCountdown <= 0.0f) {
        seconds = random(kDeepMinSeconds, kDeepMaxSeconds);
        inhale = kDeepInhaleShare;
        exhale = kDeepExhaleShare;
        m_breathDepth = kDeepDepth;
        m_deepCountdown = random(kDeepMinInterval, kDeepMaxInterval);
        ++m_deepBreaths;
    }
    m_inhaleTime = seconds * inhale;
    m_exhaleTime = seconds * exhale;
    m_pauseTime = seconds * std::max(0.0f, 1.0f - inhale - exhale);
    m_breathTime = 0.0f;
    ++m_breathsStarted;
}

void IdleAnimator::updateBreath(float dt, const IdleInputs &in, const IdleOptions &options)
{
    const float fade = kBreathFadePerSecond * dt;
    m_breathWeight = std::clamp(m_breathWeight + (options.breathing ? fade : -fade), 0.0f, 1.0f);
    m_deepCountdown -= dt;
    m_breathTime += dt;
    if (m_breathTime >= m_inhaleTime + m_exhaleTime + m_pauseTime)
        startBreath(in.speaking);
    float v = 0.0f;
    if (m_breathTime < m_inhaleTime) {
        v = 0.5f * (1.0f - std::cos(std::numbers::pi_v<float> * m_breathTime / m_inhaleTime)); // eased in-breath
    } else if (m_breathTime < m_inhaleTime + m_exhaleTime) {
        const float u = (m_breathTime - m_inhaleTime) / m_exhaleTime;
        v = 1.0f - (1.0f - std::exp(-kExhaleSettle * u)) / (1.0f - std::exp(-kExhaleSettle)); // passive recoil
    }
    m_out.breath = v * m_breathDepth * m_breathWeight;
}

float IdleAnimator::uniform(float lo, float hi)
{
    return std::uniform_real_distribution<float>(lo, hi)(m_rng);
}

void IdleAnimator::startBlink(int count)
{
    if (m_blinkTime >= 0.0f)
        return; // already blinking
    m_blinkTime = 0.0f;
    m_blinksLeft = count;
    ++m_blinksStarted;
    m_blinkCountdown = uniform(kBlinkMinInterval, kBlinkMaxInterval);
}

void IdleAnimator::updateBlink(float dt, const IdleInputs &in, const IdleOptions &options)
{
    // Regular automatic blinks.
    m_blinkCountdown -= dt;
    if (m_blinkCountdown <= 0.0f)
        startBlink(uniform(0.0f, 1.0f) < kDoubleBlinkChance ? 2 : 1);

    // Reactive blinks: people blink when they turn their head or start to speak.
    m_reactiveCooldown = std::max(0.0f, m_reactiveCooldown - dt);
    if (!m_hasHeadReference) {
        m_headReference = in.headWorld;
        m_hasHeadReference = true;
    }
    const float turned = 2.0f * std::acos(std::min(1.0f, std::abs(QQuaternion::dotProduct(m_headReference, in.headWorld)))) * kRadToDeg;
    bool trigger = false;
    if (turned > kHeadTurnBlinkDegrees) {
        trigger = uniform(0.0f, 1.0f) < kHeadTurnBlinkChance;
        m_headReference = in.headWorld;
    } else if (turned > 0.0f) {
        m_headReference = QQuaternion::slerp(m_headReference, in.headWorld, std::min(1.0f, kHeadReferenceFollowDegPerSec * dt / turned));
    }
    if (in.speaking && !m_wasSpeaking)
        trigger = trigger || uniform(0.0f, 1.0f) < kSpeechStartBlinkChance;
    m_wasSpeaking = in.speaking;
    if (options.reactiveBlinks && trigger && m_reactiveCooldown <= 0.0f && m_blinkTime < 0.0f) {
        startBlink(1);
        m_reactiveCooldown = kReactiveBlinkCooldown;
    }

    // Blink shape: close, hold, open (VRMAutoBlink's linear curves).
    float value = 0.0f;
    if (m_blinkTime >= 0.0f) {
        m_blinkTime += dt;
        const float t = m_blinkTime;
        if (t < kBlinkClose)
            value = t / kBlinkClose;
        else if (t < kBlinkClose + kBlinkHold)
            value = 1.0f;
        else if (t < kBlinkClose + kBlinkHold + kBlinkOpen)
            value = 1.0f - (t - kBlinkClose - kBlinkHold) / kBlinkOpen;
        else if (--m_blinksLeft > 0)
            m_blinkTime = 0.0f; // second blink of a double blink
        else
            m_blinkTime = -1.0f;
    }
    // Only where no camera blink is available, unless the user asked for both.
    const float weight = options.autoBlink ? (options.autoBlinkWhileTracked ? 1.0f : 1.0f - in.faceWeight) : 0.0f;
    m_out.blink = std::clamp(value, 0.0f, 1.0f) * std::clamp(weight, 0.0f, 1.0f);
}

void IdleAnimator::updateEyes(float dt, const IdleInputs &in, const IdleOptions &options)
{
    m_eyeCountdown -= dt;
    if (m_eyeCountdown <= 0.0f) {
        m_eyeCountdown = uniform(kEyeChangeMin, kEyeChangeMax);
        m_eyeTarget = QVector2D(uniform(-kEyeRateX, kEyeRateX), uniform(-kEyeRateY, kEyeRateY));
    }
    m_eyeRate += (m_eyeTarget - m_eyeRate) * std::min(1.0f, kEyeSpeed * dt);
    float yaw = 0.0f;
    float pitch = 0.0f;
    if (options.eyeMotion) {
        yaw += m_eyeRate.x() * kRateToDegrees;
        pitch += m_eyeRate.y() * kRateToDegrees;
    }
    if (options.lookAtViewer) {
        // The viewer is straight ahead of the avatar (+Z); find that direction in the head's frame,
        // including last frame's idle head motion.
        const QVector3D d = (in.headWorld * m_out.head).inverted().rotatedVector(QVector3D(0.0f, 0.0f, 1.0f));
        yaw += std::clamp(std::atan2(d.x(), d.z()) * kRadToDeg, -kLookAtLimitDegrees, kLookAtLimitDegrees);
        pitch += std::clamp(std::asin(std::clamp(d.y(), -1.0f, 1.0f)) * kRadToDeg, -kLookAtLimitDegrees, kLookAtLimitDegrees);
    }
    m_out.eyeYaw = yaw;
    m_out.eyePitch = pitch;
}

void IdleAnimator::updateHead(float dt, const IdleInputs &in, const IdleOptions &options)
{
    const float weight = options.idleHead ? std::clamp(1.0f - in.faceWeight, 0.0f, 1.0f) : 0.0f;
    m_headCountdown -= dt;
    if (m_headCountdown <= 0.0f) {
        const float scale = in.speaking ? kTalkingChangeScale : 1.0f;
        m_headCountdown = uniform(kHeadChangeMin, kHeadChangeMax) * scale;
        m_headGoal = QVector2D(uniform(-kHeadYawRange, kHeadYawRange), uniform(-kHeadPitchRange, kHeadPitchRange));
        // The eyes lead: they glance toward where the head is about to turn.
        if (weight > 0.5f && m_headGoal.lengthSquared() > 0.0f && uniform(0.0f, 1.0f) < kEyesLeadChance) {
            const QVector2D dir = m_headGoal.normalized();
            m_eyeTarget = QVector2D(dir.x() * kEyesLeadRate, dir.y() * kEyesLeadRate * (kEyeRateY / kEyeRateX));
            m_eyeCountdown = uniform(kEyeChangeMin, kEyeChangeMax);
        }
    }
    // With tracking back the goal returns to centre, so the head eases back instead of snapping.
    const QVector2D goal = weight > 0.0f ? m_headGoal : QVector2D();
    m_headTarget += (goal - m_headTarget) * std::min(1.0f, kHeadGoalSpeed * dt);
    const QVector2D accel = (m_headTarget - m_headAngle) * kHeadStiffness - m_headSpeed * kHeadDamping;
    m_headSpeed += accel * dt;
    m_headAngle += m_headSpeed * dt;
    const QVector2D a = m_headAngle * weight;
    m_out.head = QQuaternion::fromAxisAndAngle(0.0f, 1.0f, 0.0f, a.x()) * QQuaternion::fromAxisAndAngle(1.0f, 0.0f, 0.0f, -a.y());
}

void IdleAnimator::update(float dt, const IdleInputs &in, const IdleOptions &options)
{
    dt = std::clamp(dt, 0.0f, 0.25f);
    updateBlink(dt, in, options);
    updateEyes(dt, in, options);
    updateHead(dt, in, options);
    updateBreath(dt, in, options);
}
