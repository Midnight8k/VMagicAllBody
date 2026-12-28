#include "app/LookPainter.h"

#include "app/Theme.h"

#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>
#include <QRandomGenerator>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace {

constexpr double kTextContrast = 4.5;
constexpr double kInkStep = 11.0;  // pixels between the points where a drawn line changes direction
constexpr double kInkWobble = 0.75;
constexpr double kInkOvershoot = 0.02; // a hand does not end a shape exactly where it began
constexpr double kAboveText = 0.12; // this much of a button at the top and at the bottom has no text on it
constexpr double kEdge = 3.0; // height of the shaded edge of a Windows 11 button

QColor mix(const QColor &a, const QColor &b, double t)
{
    const auto part = [t](float x, float y) { return static_cast<float>(x + (y - x) * t); };
    return QColor::fromRgbF(part(a.redF(), b.redF()), part(a.greenF(), b.greenF()), part(a.blueF(), b.blueF()));
}

// `fill` moved toward `target` by `amount`, or by as much as leaves `text` readable on it.
QColor shade(const QColor &fill, const QColor &target, double amount, const QColor &text)
{
    for (; amount > 0.01; amount -= 0.05) {
        const QColor shaded = mix(fill, target, amount);
        if (Theme::contrast(text, shaded) >= kTextContrast)
            return shaded;
    }
    return fill;
}

QColor alpha(QColor colour, double opacity)
{
    colour.setAlphaF(static_cast<float>(colour.alphaF() * opacity));
    return colour;
}

QRectF inset(const QRectF &rect, double by)
{
    return rect.adjusted(by, by, -by, -by);
}

} // namespace

LookPainter::LookPainter(QPainter &painter, const ThemeTokens &tokens, const ThemeLook &look, quint32 seed)
    : m_painter(painter)
    , m_tokens(tokens)
    , m_look(look)
    , m_seed(seed)
{
    m_painter.setRenderHint(QPainter::Antialiasing);
}

QColor LookPainter::fillOf(State state) const
{
    if (!state.enabled)
        return m_tokens.controlFill;
    if (state.on)
        return state.pressed ? m_tokens.accentFillPressed : state.hovered ? m_tokens.accentFillHover : m_tokens.accentFill;
    return state.pressed ? m_tokens.controlFillPressed : state.hovered ? m_tokens.controlFillHover : m_tokens.controlFill;
}

QColor LookPainter::strokeOf(State state) const
{
    if (!state.enabled)
        return m_tokens.textDisabled;
    return state.on ? m_tokens.accentFill : m_tokens.controlStroke;
}

QPainterPath LookPainter::shape(const QRectF &rect, double radius, Qt::Edges joined) const
{
    const double r = std::min({radius, rect.width() / 2.0, rect.height() / 2.0});
    const double left = joined.testFlag(Qt::LeftEdge) ? 0.0 : 2.0 * r;
    const double right = joined.testFlag(Qt::RightEdge) ? 0.0 : 2.0 * r;
    QPainterPath path;
    path.moveTo(rect.left() + left / 2.0, rect.top());
    path.lineTo(rect.right() - right / 2.0, rect.top());
    if (right > 0.0)
        path.arcTo(QRectF(rect.right() - right, rect.top(), right, right), 90, -90);
    path.lineTo(rect.right(), rect.bottom() - right / 2.0);
    if (right > 0.0)
        path.arcTo(QRectF(rect.right() - right, rect.bottom() - right, right, right), 0, -90);
    path.lineTo(rect.left() + left / 2.0, rect.bottom());
    if (left > 0.0)
        path.arcTo(QRectF(rect.left(), rect.bottom() - left, left, left), 270, -90);
    path.lineTo(rect.left(), rect.top() + left / 2.0);
    if (left > 0.0)
        path.arcTo(QRectF(rect.left(), rect.top(), left, left), 180, -90);
    path.closeSubpath();
    return path;
}

// The outline as a pen would leave it: twice around, never quite straight and never quite the same.
void LookPainter::ink(const QPainterPath &path, const QColor &colour, double width)
{
    QRandomGenerator random(m_seed++);
    const auto stray = [&random](double by) { return (random.generateDouble() * 2.0 - 1.0) * by; };
    const double length = path.length();
    const int points = std::max(8, static_cast<int>(length / kInkStep));
    const double wobble = std::min(kInkWobble, length / 90.0);
    for (int pass = 0; pass < 2; ++pass) {
        const double start = random.generateDouble() * 0.2;
        const auto point = [&](int i) {
            const QPointF p = path.pointAtPercent(std::fmod(start + (1.0 + kInkOvershoot) * i / points, 1.0));
            return p + QPointF(stray(wobble), stray(wobble));
        };
        QPainterPath line;
        QPointF last = point(0);
        line.moveTo(last);
        for (int i = 1; i <= points; ++i) {
            const QPointF next = point(i);
            line.quadTo(last, (last + next) / 2.0);
            last = next;
        }
        line.lineTo(last);
        m_painter.setBrush(Qt::NoBrush);
        m_painter.setPen(QPen(pass == 0 ? colour : alpha(colour, 0.55), pass == 0 ? width : width * 0.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        m_painter.drawPath(line);
    }
}

// Lit from above: a bright upper half with a sharp lower end, and light gathering at the bottom.
void LookPainter::glass(const QPainterPath &path, const QRectF &rect, const QColor &fill, const QColor &text, State state)
{
    QLinearGradient body(rect.topLeft(), rect.bottomLeft());
    if (state.pressed) {
        body.setColorAt(0.0, shade(fill, Qt::black, 0.18, text));
        body.setColorAt(1.0, fill);
    } else {
        const double light = state.hovered ? 0.75 : 0.6;
        body.setColorAt(0.0, mix(fill, Qt::white, m_tokens.dark && !state.on ? 0.3 : light)); // above the text
        body.setColorAt(kAboveText, shade(fill, Qt::white, light, text));
        body.setColorAt(0.48, shade(fill, Qt::white, light * 0.35, text));
        body.setColorAt(0.5, shade(fill, m_tokens.accentFill, state.on ? 0.0 : 0.1, text));
        const QColor glow = m_tokens.dark ? m_tokens.accentFill : QColor(Qt::white);
        body.setColorAt(1.0 - kAboveText, shade(fill, glow, state.on || m_tokens.dark ? 0.2 : 0.6, text));
        body.setColorAt(1.0, mix(fill, state.on ? QColor(0x8F, 0xE8, 0xFF) : glow, m_tokens.dark && !state.on ? 0.35 : 0.5));
    }
    m_painter.setPen(Qt::NoPen);
    m_painter.setBrush(body);
    m_painter.drawPath(path);
}

void LookPainter::button(const QRectF &rect, State state, Qt::Edges joined)
{
    m_painter.save();
    const QRectF box = inset(rect, 0.5);
    const QPainterPath outline = shape(box, m_look.controlRadius, joined);
    const QColor fill = fillOf(state);
    const QColor text = state.on && state.enabled ? m_tokens.textOnAccent : m_tokens.textPrimary;
    switch (m_look.style) {
    case LookStyle::Gloss: {
        glass(outline, box, fill, text, state.enabled ? state : State{});
        const QColor edge = state.on && state.enabled ? mix(m_tokens.accentFill, Qt::black, 0.35) : m_tokens.controlEdge;
        m_painter.setBrush(Qt::NoBrush);
        m_painter.setPen(QPen(alpha(edge, state.enabled ? 1.0 : 0.5), 1.0));
        m_painter.drawPath(outline);
        m_painter.setPen(QPen(alpha(Qt::white, m_tokens.dark ? 0.25 : state.on ? 0.45 : 0.9), 1.0));
        m_painter.drawPath(shape(inset(box, 1.0), m_look.controlRadius - 1.0, joined));
        break;
    }
    case LookStyle::Sketch: {
        const QPainterPath line = shape(inset(rect, 1.8), m_look.controlRadius, joined);
        m_painter.setPen(Qt::NoPen);
        m_painter.setBrush(fill);
        // Coloured in a little beside the line, as with a marker.
        m_painter.drawPath(state.on && state.enabled ? line.translated(state.pressed ? 0.0 : 1.2, state.pressed ? 0.0 : 1.2) : line);
        const QColor pen = !state.enabled ? m_tokens.textDisabled : state.on ? m_tokens.textPrimary : m_tokens.controlEdge;
        ink(line, pen, state.hovered && state.enabled ? 1.9 : 1.4);
        break;
    }
    case LookStyle::Fluent:
    case LookStyle::Flat: {
        m_painter.setPen(Qt::NoPen);
        m_painter.setBrush(fill);
        m_painter.drawPath(shape(rect, m_look.controlRadius, joined));
        // Lit from above: the dark mode has a bright upper edge, the light mode a shadow along the lower one.
        QColor rest = m_tokens.controlEdge;
        QColor strong = m_tokens.controlEdgeStrong;
        const bool accent = state.on && state.enabled;
        if (accent) {
            rest = alpha(Qt::white, 0.08);
            strong = alpha(Qt::black, m_tokens.dark ? 0.14 : 0.4);
        }
        if (state.pressed || !state.enabled)
            strong = rest;
        const bool atTop = m_tokens.dark && !accent;
        QLinearGradient edge(0.0, atTop ? rect.top() : rect.bottom(), 0.0, atTop ? rect.top() + kEdge : rect.bottom() - kEdge);
        edge.setColorAt(0.33, strong);
        edge.setColorAt(1.0, rest);
        m_painter.setBrush(Qt::NoBrush);
        m_painter.setPen(QPen(QBrush(edge), 1.0));
        m_painter.drawPath(outline);
        break;
    }
    }
    m_painter.restore();
    if (state.focused)
        focusRing(rect, m_look.controlRadius);
}

void LookPainter::card(const QRectF &rect)
{
    m_painter.save();
    const QRectF box = inset(rect, 0.5);
    const QPainterPath outline = shape(box, m_look.cardRadius);
    m_painter.setPen(Qt::NoPen);
    if (m_look.style == LookStyle::Gloss) {
        m_painter.setBrush(alpha(m_tokens.cardBackground, kGlass)); // see Theme::readingProblem()
        m_painter.drawPath(outline);
        const QRectF top(box.left(), box.top(), box.width(), std::min(box.height(), 48.0));
        QLinearGradient light(top.topLeft(), top.bottomLeft());
        light.setColorAt(0.0, alpha(Qt::white, m_tokens.dark ? 0.10 : 0.8));
        light.setColorAt(1.0, alpha(Qt::white, 0.0));
        m_painter.setBrush(light);
        m_painter.drawPath(outline);
        m_painter.setBrush(Qt::NoBrush);
        m_painter.setPen(QPen(m_tokens.cardStroke, 1.0));
        m_painter.drawPath(outline);
        m_painter.setPen(QPen(alpha(Qt::white, m_tokens.dark ? 0.15 : 0.9), 1.0));
        m_painter.drawPath(shape(inset(box, 1.0), m_look.cardRadius - 1.0));
    } else if (m_look.style == LookStyle::Sketch) {
        const QPainterPath line = shape(inset(rect, 2.0), m_look.cardRadius);
        m_painter.setBrush(m_tokens.cardBackground);
        m_painter.drawPath(line);
        ink(line, m_tokens.cardStroke, 1.3);
    } else {
        m_painter.setBrush(m_tokens.cardBackground);
        m_painter.drawPath(outline);
        m_painter.setBrush(Qt::NoBrush);
        m_painter.setPen(QPen(m_tokens.cardStroke, 1.0));
        m_painter.drawPath(outline);
    }
    m_painter.restore();
}

void LookPainter::viewport(const QRectF &rect, bool focused)
{
    card(rect);
    if (focused)
        focusRing(rect, m_look.cardRadius);
}

void LookPainter::focusRing(const QRectF &rect, double radius)
{
    m_painter.save();
    const double width = m_tokens.focusWidth;
    const QPainterPath ring = shape(inset(rect, width / 2.0), std::max(0.0, radius - width / 2.0));
    if (m_look.style == LookStyle::Sketch) {
        ink(ring, m_tokens.focusStroke, width);
    } else {
        m_painter.setPen(QPen(m_tokens.focusStroke, width));
        m_painter.setBrush(Qt::NoBrush);
        m_painter.drawPath(ring);
    }
    m_painter.restore();
}

// Fill and outline of small marks: check boxes, radio buttons, the switch.
void LookPainter::round(const QRectF &rect, State state)
{
    const bool accent = state.on && state.enabled;
    const QColor fill = accent ? fillOf(state) : state.on ? m_tokens.textDisabled : fillOf(state);
    const QPainterPath outline = shape(rect, rect.height()); // as round as it can be
    if (m_look.style == LookStyle::Gloss) {
        glass(outline, rect, fill, accent ? m_tokens.textOnAccent : m_tokens.textPrimary, state.enabled ? state : State{});
        m_painter.setPen(QPen(strokeOf(state), 1.0));
        m_painter.setBrush(Qt::NoBrush);
        m_painter.drawPath(outline);
    } else {
        const bool sketch = m_look.style == LookStyle::Sketch;
        m_painter.setPen(sketch ? QPen(Qt::NoPen) : QPen(strokeOf(state), 1.0));
        m_painter.setBrush(fill);
        m_painter.drawPath(outline);
        if (sketch)
            ink(outline, state.on && state.enabled ? m_tokens.textPrimary : strokeOf(state), 1.4);
    }
}

void LookPainter::check(const QRectF &box, State state, bool partly)
{
    m_painter.save();
    const State drawn{state.enabled, state.hovered, state.pressed, state.on || partly, false};
    const bool accent = drawn.on && drawn.enabled;
    const QColor fill = drawn.on && !drawn.enabled ? m_tokens.textDisabled : fillOf(drawn);
    const QPainterPath outline = shape(box, std::min(m_look.controlRadius, 4));
    if (m_look.style == LookStyle::Gloss)
        glass(outline, box, fill, accent ? m_tokens.textOnAccent : m_tokens.textPrimary, drawn.enabled ? drawn : State{});
    m_painter.setPen(m_look.style == LookStyle::Sketch ? QPen(Qt::NoPen) : QPen(strokeOf(drawn), 1.0));
    m_painter.setBrush(m_look.style == LookStyle::Gloss ? QBrush(Qt::NoBrush) : QBrush(fill));
    m_painter.drawPath(outline);
    if (m_look.style == LookStyle::Sketch)
        ink(outline, accent ? m_tokens.textPrimary : strokeOf(drawn), 1.4);
    m_painter.restore();
}

void LookPainter::radio(const QRectF &box, State state)
{
    m_painter.save();
    round(box, state);
    m_painter.restore();
}

void LookPainter::toggle(const QRectF &track, double position, State state)
{
    m_painter.save();
    round(track, state);
    const double size = (track.height() - 4.0) * (m_look.style == LookStyle::Fluent ? (state.hovered ? 0.88 : 0.75) : 0.88);
    const QPointF centre(track.left() + track.height() / 2.0 + (track.width() - track.height()) * position, track.center().y());
    const QRectF knob(centre.x() - size / 2.0, centre.y() - size / 2.0, size, size);
    const QColor colour = state.on ? (state.enabled ? m_tokens.textOnAccent : m_tokens.controlFill)
                                   : (state.enabled ? m_tokens.textSecondary : m_tokens.textDisabled);
    if (m_look.style == LookStyle::Gloss) {
        QRadialGradient ball(knob.center() - QPointF(0.0, size * 0.25), size * 0.75);
        ball.setColorAt(0.0, mix(colour, Qt::white, 0.6));
        ball.setColorAt(1.0, mix(colour, m_tokens.accentFill, state.on ? 0.2 : 0.0));
        m_painter.setBrush(ball);
    } else {
        m_painter.setBrush(colour);
    }
    m_painter.setPen(Qt::NoPen);
    m_painter.drawEllipse(knob);
    m_painter.restore();
}

void LookPainter::slider(const QRectF &groove, const QRectF &handle, State state, bool rightToLeft)
{
    m_painter.save();
    const QColor done = state.enabled ? m_tokens.accentFill : m_tokens.textDisabled;
    QRectF filled = groove;
    if (rightToLeft)
        filled.setLeft(handle.center().x());
    else
        filled.setRight(handle.center().x());
    const double radius = groove.height() / 2.0;
    if (m_look.style == LookStyle::Sketch) {
        const auto stroke = [this](const QRectF &r, const QColor &colour, double width) {
            QPainterPath line(r.center());
            line.moveTo(r.left(), r.center().y());
            line.lineTo(r.right(), r.center().y());
            line.lineTo(r.left(), r.center().y() + 0.5);
            ink(line, colour, width);
        };
        stroke(groove, m_tokens.controlStroke, 1.3);
        if (filled.width() > 2.0)
            stroke(filled, done, 2.6);
    } else {
        m_painter.setPen(Qt::NoPen);
        m_painter.setBrush(m_tokens.controlStroke);
        m_painter.drawRoundedRect(groove, radius, radius);
        m_painter.setBrush(done);
        m_painter.drawRoundedRect(filled, radius, radius);
    }
    const QRectF knob = inset(handle, 1.0);
    if (m_look.style == LookStyle::Fluent) { // a dot in a ring; the dot grows under the pointer
        m_painter.setPen(QPen(m_tokens.controlEdgeStrong, 1.0));
        m_painter.setBrush(m_tokens.dark ? QColor(0x45, 0x45, 0x45) : QColor(Qt::white));
        m_painter.drawEllipse(knob);
        const double dot = knob.width() * (state.pressed ? 0.42 : state.hovered ? 0.7 : 0.58);
        m_painter.setPen(Qt::NoPen);
        m_painter.setBrush(done);
        m_painter.drawEllipse(knob.center(), dot / 2.0, dot / 2.0);
    } else {
        round(knob, {state.enabled, state.hovered, state.pressed, true, false});
    }
    if (state.focused)
        focusRing(handle, handle.height());
    m_painter.restore();
}
