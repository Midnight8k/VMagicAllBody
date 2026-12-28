#pragma once

#include "app/ThemeLook.h"

#include <QRectF>
#include <Qt>

class QPainter;
class QPainterPath;
struct ThemeTokens;

// Draws controls and cards in the style of a look, for ModernStyle, ToggleSwitch and the previews in the
// store. Colours come from the tokens; where a style shades them, text on them stays at 4.5:1 or more.
class LookPainter
{
public:
    struct State
    {
        bool enabled = true;
        bool hovered = false;
        bool pressed = false;
        bool on = false; // the accent colour: primary, checked
        bool focused = false; // by keyboard
    };

    static constexpr double kGlass = 0.78; // how solid cards are in the glossy style

    // `seed` chooses the wobble of a sketched line, which must not change
    // from one repaint to the next.
    LookPainter(QPainter &painter, const ThemeTokens &tokens, const ThemeLook &look, quint32 seed = 1);

    void button(const QRectF &rect, State state, Qt::Edges joined = {}); // joined to its neighbour at these edges
    void card(const QRectF &rect);
    void viewport(const QRectF &rect, bool focused);
    void check(const QRectF &box, State state, bool partly); // the mark itself is drawn by the caller
    void radio(const QRectF &box, State state);
    void toggle(const QRectF &track, double position, State state); // 0 = off, 1 = on
    void slider(const QRectF &groove, const QRectF &handle, State state, bool rightToLeft);
    void focusRing(const QRectF &rect, double radius);

private:
    QPainterPath shape(const QRectF &rect, double radius, Qt::Edges joined = {}) const;
    void ink(const QPainterPath &path, const QColor &colour, double width);
    void glass(const QPainterPath &path, const QRectF &rect, const QColor &fill, const QColor &text, State state);
    void round(const QRectF &rect, State state);
    QColor fillOf(State state) const;
    QColor strokeOf(State state) const;

    QPainter &m_painter;
    const ThemeTokens &m_tokens;
    const ThemeLook &m_look;
    quint32 m_seed;
};
