#pragma once

#include <QVector3D>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

// One Euro filter (Casiez et al. 2012): little lag on fast motion, strong smoothing when still.
class OneEuro
{
public:
    void setParams(float minCutoff, float beta)
    {
        m_minCutoff = minCutoff;
        m_beta = beta;
    }
    void reset() { m_initialized = false; }

    // t in seconds (double so long-running sessions keep millisecond resolution).
    float filter(float x, double t)
    {
        if (!m_initialized) {
            m_initialized = true;
            m_t = t;
            m_x = x;
            m_dx = 0.0f;
            return x;
        }
        const float dt = std::max(1.0e-3f, static_cast<float>(t - m_t));
        m_t = t;
        const float dx = (x - m_x) / dt;
        m_dx += alpha(kDerivativeCutoff, dt) * (dx - m_dx);
        const float cutoff = m_minCutoff + m_beta * std::abs(m_dx);
        m_x += alpha(cutoff, dt) * (x - m_x);
        return m_x;
    }

private:
    static constexpr float kDerivativeCutoff = 1.0f;
    static float alpha(float cutoff, float dt)
    {
        const float tau = 1.0f / (2.0f * std::numbers::pi_v<float> * cutoff);
        return 1.0f / (1.0f + tau / dt);
    }

    float m_minCutoff = 1.5f;
    float m_beta = 6.0f;
    bool m_initialized = false;
    double m_t = 0.0;
    float m_x = 0.0f;
    float m_dx = 0.0f;
};

// A shown value that rests until the measured one has clearly moved away from it, then follows until it has
// caught up, and rests again: small wandering of the measurement never shows, real changes do.
class SettledValue
{
public:
    // Same units as the value: how far the measurement must move before it is followed, and how close
    // counts as caught up. perSecond: how quickly it follows.
    constexpr SettledValue(float hold, float settled, float perSecond)
        : m_hold(hold)
        , m_settled(settled)
        , m_perSecond(perSecond)
    {
    }
    float value() const { return m_value; }
    void reset(float value = 0.0f)
    {
        m_value = value;
        m_moving = false;
    }
    float follow(float measured, float dt)
    {
        m_moving = m_moving || std::abs(measured - m_value) > m_hold;
        if (m_moving) {
            m_value += (measured - m_value) * std::min(1.0f, dt * m_perSecond);
            m_moving = std::abs(measured - m_value) > m_settled;
        }
        return m_value;
    }

private:
    float m_hold;
    float m_settled;
    float m_perSecond;
    float m_value = 0.0f;
    bool m_moving = false;
};

// Filters N 3D points component-wise, after rejecting one-frame glitches.
//
// Glitch rejection: a sample that jumps more than the spike threshold away from both the previous
// sample and the last output is held back for one frame (the last output is returned instead). If the
// next sample confirms it, it was real (fast) motion and filtering continues from there; if the next
// sample is back near the old position, the glitch never reaches the output. A point is never held two
// frames in a row, so fast motion costs at most one frame of delay. A jump that carries on in the direction
// the point was already moving is fast motion, not a glitch, and is never held (holding every other frame
// of a quick arm movement would make it stutter).
class PointFilter
{
public:
    explicit PointFilter(int count = 0)
        : m_filters(static_cast<size_t>(count) * 3)
        , m_points(static_cast<size_t>(count))
    {
    }

    void setParams(float minCutoff, float beta)
    {
        for (auto &f : m_filters)
            f.setParams(minCutoff, beta);
    }
    // Jumps larger than this (same units as the points) count as possible glitches; 0 disables it.
    void setSpikeThreshold(float threshold) { m_spike = threshold; }
    void reset()
    {
        for (auto &f : m_filters)
            f.reset();
        for (auto &p : m_points)
            p = PointState{};
    }
    QVector3D filter(int index, const QVector3D &p, double t)
    {
        PointState &st = m_points[static_cast<size_t>(index)];
        const QVector3D step = st.initialized ? p - st.previousRaw : QVector3D();
        const bool carriesOn = st.lastStep.length() > m_spike && QVector3D::dotProduct(step, st.lastStep) > 0.0f;
        st.lastStep = step;
        if (m_spike > 0.0f && st.initialized && !st.held && !carriesOn && step.length() > m_spike
            && (p - st.lastOut).length() > m_spike) {
            st.held = true;
            st.previousRaw = p;
            return st.lastOut;
        }
        st.held = false;
        st.previousRaw = p;
        const size_t k = static_cast<size_t>(index) * 3;
        st.lastOut = {m_filters[k].filter(p.x(), t), m_filters[k + 1].filter(p.y(), t), m_filters[k + 2].filter(p.z(), t)};
        st.initialized = true;
        return st.lastOut;
    }

private:
    struct PointState
    {
        QVector3D lastStep;
        QVector3D previousRaw;
        QVector3D lastOut;
        bool initialized = false;
        bool held = false;
    };
    std::vector<OneEuro> m_filters;
    std::vector<PointState> m_points;
    float m_spike = 0.0f;
};
