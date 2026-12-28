#include "app/Backdrop.h"

#include "app/Theme.h"

#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QImageReader>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>
#include <QRandomGenerator>

#include <algorithm>
#include <array>
#include <iterator>

#ifdef Q_OS_WIN
#include <windows.h>
#include <dwmapi.h>
#endif

namespace {

constexpr int kResizePause = 150; // milliseconds
constexpr quint32 kSeed = 2007; // the same bubbles every time
constexpr double kEnoughContrast = 4.6; // a little above 4.5:1, for the rounding of colours
constexpr QSize kBlurred(24, 16); // enlarging so small a picture smoothly blurs it as much as Mica does
constexpr QSize kSample(320, 200);
constexpr double kLineDistance = 30.0; // of the ruled paper
constexpr double kMargin = 9.0;

QColor withAlpha(QColor colour, double opacity)
{
    colour.setAlphaF(static_cast<float>(opacity));
    return colour;
}

// ------------------------------------------------------------------ sky

void paintRibbon(QPainter &p, const QSizeF &size, double height, double bend, double thickness, const QColor &colour)
{
    const double w = size.width();
    const double h = size.height();
    QPainterPath ribbon(QPointF(0.0, h * height));
    ribbon.cubicTo(w * 0.3, h * (height - bend), w * 0.6, h * (height + bend), w, h * (height - bend * 0.6));
    ribbon.lineTo(w, h * (height - bend * 0.6 + thickness * 0.35));
    ribbon.cubicTo(w * 0.6, h * (height + bend + thickness), w * 0.3, h * (height - bend + thickness), 0.0, h * (height + thickness * 0.6));
    ribbon.closeSubpath();
    QLinearGradient light(0.0, 0.0, w, 0.0);
    light.setColorAt(0.0, withAlpha(colour, 0.0));
    light.setColorAt(0.45, colour);
    light.setColorAt(1.0, withAlpha(colour, colour.alphaF() * 0.2));
    p.fillPath(ribbon, light);
}

void paintBubble(QPainter &p, const QPointF &centre, double radius, bool dark)
{
    const double strength = dark ? 0.16 : 0.85;
    QRadialGradient skin(centre, radius);
    skin.setColorAt(0.0, withAlpha(Qt::white, 0.02));
    skin.setColorAt(0.75, withAlpha(Qt::white, 0.10 * strength));
    skin.setColorAt(0.93, withAlpha(QColor(0xC8, 0xF4, 0xFF), 0.45 * strength));
    skin.setColorAt(1.0, withAlpha(Qt::white, 0.75 * strength));
    p.setPen(Qt::NoPen);
    p.setBrush(skin);
    p.drawEllipse(centre, radius, radius);
    // The window that is reflected at the upper left, and the light that falls through to the lower right.
    p.setBrush(withAlpha(Qt::white, 0.75 * strength));
    p.save();
    p.translate(centre + QPointF(-radius * 0.42, -radius * 0.48));
    p.rotate(-38.0);
    p.drawEllipse(QPointF(), radius * 0.26, radius * 0.13);
    p.restore();
    p.setBrush(withAlpha(Qt::white, 0.35 * strength));
    p.drawEllipse(centre + QPointF(radius * 0.45, radius * 0.5), radius * 0.1, radius * 0.07);
}

void paintHill(QPainter &p, const QSizeF &size, double left, double top, double right, const QColor &light, const QColor &shade, double shine)
{
    const double w = size.width();
    const double h = size.height();
    QPainterPath hill(QPointF(0.0, h * left));
    hill.cubicTo(w * 0.3, h * top, w * 0.65, h * (top + 0.05), w, h * right);
    hill.lineTo(w, h);
    hill.lineTo(0.0, h);
    hill.closeSubpath();
    QLinearGradient grass(0.0, h * top, 0.0, h);
    grass.setColorAt(0.0, light);
    grass.setColorAt(1.0, shade);
    p.fillPath(hill, grass);
    p.setPen(QPen(withAlpha(Qt::white, shine), 1.5));
    p.setBrush(Qt::NoBrush);
    QPainterPath edge(QPointF(0.0, h * left));
    edge.cubicTo(w * 0.3, h * top, w * 0.65, h * (top + 0.05), w, h * right);
    p.drawPath(edge);
}

void paintSky(QPainter &p, const QSizeF &size, bool dark)
{
    const double w = size.width();
    const double h = size.height();
    const QRectF all(QPointF(), size);
    QLinearGradient sky(0.0, 0.0, 0.0, h);
    if (dark) {
        sky.setColorAt(0.0, QColor(0x04, 0x16, 0x2C));
        sky.setColorAt(0.6, QColor(0x08, 0x2E, 0x4C));
        sky.setColorAt(1.0, QColor(0x0B, 0x40, 0x55));
    } else {
        sky.setColorAt(0.0, QColor(0x8C, 0xD2, 0xF7));
        sky.setColorAt(0.5, QColor(0xC4, 0xEB, 0xFD));
        sky.setColorAt(0.85, QColor(0xF0, 0xFB, 0xFF));
    }
    p.fillRect(all, sky);

    QRadialGradient sun(QPointF(w * 0.8, 0.0), std::max(w, h) * 0.5);
    sun.setColorAt(0.0, withAlpha(dark ? QColor(0x2B, 0x9F, 0xC4) : QColor(Qt::white), dark ? 0.28 : 0.9));
    sun.setColorAt(1.0, withAlpha(dark ? QColor(0x2B, 0x9F, 0xC4) : QColor(Qt::white), 0.0));
    p.fillRect(all, sun);

    const double glow = dark ? 0.18 : 0.55;
    paintRibbon(p, size, 0.42, 0.22, 0.10, withAlpha(dark ? QColor(0x1F, 0xB8, 0x8F) : QColor(Qt::white), glow));
    paintRibbon(p, size, 0.52, 0.16, 0.07, withAlpha(dark ? QColor(0x2C, 0x8F, 0xD6) : QColor(0xD6, 0xF7, 0xB8), glow));
    paintRibbon(p, size, 0.34, 0.26, 0.04, withAlpha(dark ? QColor(0x52, 0xC9, 0xB0) : QColor(Qt::white), glow));

    if (dark) {
        paintHill(p, size, 0.90, 0.78, 0.93, QColor(0x0C, 0x4A, 0x3C), QColor(0x06, 0x2B, 0x26), 0.08);
        paintHill(p, size, 0.97, 0.92, 0.86, QColor(0x10, 0x55, 0x3A), QColor(0x06, 0x30, 0x22), 0.08);
    } else {
        paintHill(p, size, 0.90, 0.78, 0.93, QColor(0xC4, 0xEE, 0x8E), QColor(0x9C, 0xDC, 0x66), 0.35);
        paintHill(p, size, 0.97, 0.92, 0.86, QColor(0xB2, 0xE8, 0x74), QColor(0x8F, 0xD6, 0x58), 0.35);
    }

    QRandomGenerator random(kSeed);
    const auto anywhere = [&random](double from, double to) { return from + random.generateDouble() * (to - from); };
    p.setPen(Qt::NoPen);
    for (int i = 0; i < 14; ++i) { // spots of light out of focus
        p.setBrush(withAlpha(dark ? QColor(0x7F, 0xE0, 0xD0) : QColor(Qt::white), anywhere(0.03, dark ? 0.07 : 0.28)));
        const double radius = h * anywhere(0.01, 0.05);
        p.drawEllipse(QPointF(w * anywhere(0.0, 1.0), h * anywhere(0.1, 1.0)), radius, radius);
    }
    for (int i = 0; i < 22; ++i)
        paintBubble(p, {w * anywhere(0.0, 1.0), h * anywhere(0.02, 0.98)}, h * anywhere(0.008, 0.055), dark);
}

// ------------------------------------------------------------------ paper

void paintPaper(QPainter &p, const QSizeF &size, const ThemeTokens &t)
{
    const QRectF all(QPointF(), size);
    p.fillRect(all, t.solidBackgroundBase);
    QRandomGenerator random(kSeed);
    if (t.dark) { // a blackboard that has been wiped
        p.setPen(Qt::NoPen);
        for (int i = 0; i < 26; ++i) {
            const QPointF centre(size.width() * random.generateDouble(), size.height() * random.generateDouble());
            QRadialGradient dust(centre, size.height() * 0.4);
            dust.setColorAt(0.0, withAlpha(Qt::white, 0.025));
            dust.setColorAt(1.0, withAlpha(Qt::white, 0.0));
            p.setBrush(dust);
            p.drawEllipse(centre, size.height() * 0.8, size.height() * 0.25);
        }
        return;
    }
    p.setPen(QPen(t.dividerStroke, 1.0));
    for (double y = kLineDistance * 1.5; y < size.height(); y += kLineDistance)
        p.drawLine(QPointF(0.0, y), QPointF(size.width(), y));
    p.setPen(QPen(withAlpha(t.criticalForeground, 0.35), 1.2));
    p.drawLine(QPointF(kMargin, 0.0), QPointF(kMargin, size.height()));
}

// ------------------------------------------------------------------ Mica

QString wallpaperFile()
{
#ifdef Q_OS_WIN
    std::array<wchar_t, 1024> path{};
    if (SystemParametersInfoW(SPI_GETDESKWALLPAPER, static_cast<UINT>(path.size()), path.data(), 0))
        return QDir::fromNativeSeparators(QString::fromWCharArray(path.data()));
#endif
    return {};
}

void paintMica(QPainter &p, const QSizeF &size, const ThemeTokens &t)
{
    p.fillRect(QRectF(QPointF(), size), t.solidBackgroundBase);
    QImageReader reader(wallpaperFile());
    reader.setAutoTransform(true);
    reader.setScaledSize(kBlurred * 8); // JPEG files are read much faster at a smaller size
    QImage picture = reader.read().convertToFormat(QImage::Format_RGB32);
    if (picture.isNull())
        return; // no wallpaper, only a colour
    picture = picture.scaled(kBlurred, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    // As much of the wallpaper as leaves the text readable everywhere.
    const auto readable = [&t](const QImage &image) {
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                const QColor colour = image.pixelColor(x, y);
                if (Theme::contrast(t.textPrimary, colour) < kEnoughContrast || Theme::contrast(t.textSecondary, colour) < kEnoughContrast)
                    return false;
            }
        }
        return true;
    };
    for (double tint = t.dark ? 0.72 : 0.62; tint < 1.0; tint += 0.04) {
        QImage tinted = picture;
        QPainter layer(&tinted);
        layer.fillRect(tinted.rect(), withAlpha(t.solidBackgroundBase, tint));
        layer.end();
        if (!readable(tinted))
            continue;
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        // In two steps, which leaves no visible squares.
        const QImage larger = tinted.scaled(kBlurred * 8, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        p.drawImage(QRectF(QPointF(), size), larger);
        return;
    }
}

} // namespace

Backdrop::Backdrop(QWidget *parent)
    : QWidget(parent)
{
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_OpaquePaintEvent);
    lower();
    resize(parent->size());
    parent->installEventFilter(this);
    connect(&Theme::instance(), &Theme::changed, this, [this] {
        m_picture = QPixmap();
        const Theme &theme = Theme::instance();
        if (theme.look().backdrop == LookBackdrop::Plain && window()->testAttribute(Qt::WA_WState_Created))
            colourTitleBar(window(), theme.look().key.isEmpty() ? QColor() : theme.tokens().solidBackgroundBase);
        update();
    });
    connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, &Backdrop::refresh);
    m_resized.setSingleShot(true);
    m_resized.setInterval(kResizePause);
    connect(&m_resized, &QTimer::timeout, this, [this] {
        m_picture = QPixmap();
        update();
    });
}

bool Backdrop::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::Resize && watched == parent())
        resize(parentWidget()->size());
    return QWidget::eventFilter(watched, event);
}

void Backdrop::refresh()
{
    if (Theme::instance().look().backdrop != LookBackdrop::Mica)
        return;
    const QString file = wallpaperFile();
    const QDateTime changed = QFileInfo(file).lastModified();
    if (file == m_wallpaper && changed == m_wallpaperChanged)
        return;
    m_wallpaper = file;
    m_wallpaperChanged = changed;
    m_picture = QPixmap();
    update();
}

void Backdrop::paint(QPainter &painter, const QSize &size, const ThemeLook &look, const ThemeTokens &tokens)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    switch (look.backdrop) {
    case LookBackdrop::Plain:
        painter.fillRect(QRect(QPoint(), size), tokens.solidBackgroundBase);
        break;
    case LookBackdrop::Sky:
        paintSky(painter, size, tokens.dark);
        break;
    case LookBackdrop::Paper:
        paintPaper(painter, size, tokens);
        break;
    case LookBackdrop::Mica:
        paintMica(painter, size, tokens);
        break;
    }
    painter.restore();
}

double Backdrop::lowestContrast(const ThemeLook &look, const ThemeTokens &tokens, const QColor &text, const QColor &glass)
{
    double lowest = 21.0;
    if (look.backdrop == LookBackdrop::Plain || look.backdrop == LookBackdrop::Mica)
        return lowest;
    QImage image(kSample, QImage::Format_RGB32);
    QPainter painter(&image);
    paint(painter, kSample, look, tokens);
    if (glass.isValid())
        painter.fillRect(image.rect(), glass);
    painter.end();
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x)
            lowest = std::min(lowest, Theme::contrast(text, image.pixelColor(x, y)));
    }
    return lowest;
}

void Backdrop::colourTitleBar(QWidget *window, const QColor &top)
{
#ifdef Q_OS_WIN
    // Older versions of Windows do not know these and leave the title bar as it is.
    constexpr DWORD kCaptionColour = 35; // DWMWA_CAPTION_COLOR
    constexpr DWORD kTextColour = 36;    // DWMWA_TEXT_COLOR
    constexpr COLORREF kUsual = 0xFFFFFFFF; // DWMWA_COLOR_DEFAULT
    const auto native = [](const QColor &c) { return RGB(c.red(), c.green(), c.blue()); };
    const COLORREF caption = top.isValid() ? native(top) : kUsual;
    const COLORREF text = top.isValid() ? native(Theme::instance().tokens().textPrimary) : kUsual;
    const HWND handle = reinterpret_cast<HWND>(window->winId());
    DwmSetWindowAttribute(handle, kCaptionColour, &caption, sizeof(caption));
    DwmSetWindowAttribute(handle, kTextColour, &text, sizeof(text));
#else
    Q_UNUSED(window)
    Q_UNUSED(top)
#endif
}

void Backdrop::paintEvent(QPaintEvent *)
{
    const Theme &theme = Theme::instance();
    QPainter painter(this);
    if (theme.look().backdrop == LookBackdrop::Plain) {
        painter.fillRect(rect(), theme.tokens().solidBackgroundBase);
        return;
    }
    const QSize pixels = size() * devicePixelRatio();
    if (m_picture.isNull())
        drawPicture();
    else if (m_picture.size() != pixels)
        m_resized.start();
    painter.drawPixmap(rect(), m_picture);
}

void Backdrop::drawPicture()
{
    const Theme &theme = Theme::instance();
    const QSize pixels = size() * devicePixelRatio();
    QImage image(pixels, QImage::Format_RGB32);
    image.setDevicePixelRatio(devicePixelRatio());
    QPainter picture(&image);
    paint(picture, size(), theme.look(), theme.tokens());
    picture.end();
    m_picture = QPixmap::fromImage(std::move(image));
    if (theme.look().backdrop == LookBackdrop::Mica && m_wallpaper.isEmpty()) {
        m_wallpaper = wallpaperFile();
        m_wallpaperChanged = QFileInfo(m_wallpaper).lastModified();
    }
    colourTitleBar(window(), m_picture.toImage().pixelColor(pixels.width() / 2, 0));
}
