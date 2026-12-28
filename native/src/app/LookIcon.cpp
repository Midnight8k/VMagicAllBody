#include "app/LookIcon.h"

#include "app/Theme.h"

#include <QAbstractButton>
#include <QFontDatabase>
#include <QIcon>
#include <QPainter>
#include <QPixmap>
#include <QVariant>

#include <cmath>

namespace {

constexpr int kSize = 16;
constexpr int kGap = 5; // to the text, more than Qt leaves
constexpr int kSharpness = 3; // drawn larger, for screens with a high resolution
constexpr char kIconProperty[] = "lookIcon";

QString iconFont()
{
    static const QString family = [] {
        for (const char *name : {"Segoe Fluent Icons", "Segoe MDL2 Assets"}) { // Windows 11, Windows 10
            if (QFontDatabase::hasFamily(QLatin1String(name)))
                return QString::fromLatin1(name);
        }
        return QString();
    }();
    return family;
}

QPixmap draw(char16_t icon, const QColor &colour, int size)
{
    QPixmap pixmap((size + kGap) * kSharpness, size * kSharpness);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::TextAntialiasing);
    QFont font(iconFont());
    font.setPixelSize(pixmap.height());
    painter.setFont(font);
    painter.setPen(colour);
    painter.drawText(pixmap.rect(), Qt::AlignLeft | Qt::AlignVCenter, QString(QChar(icon)));
    return pixmap;
}

void show(QAbstractButton *button)
{
    const Theme &theme = Theme::instance();
    const auto icon = static_cast<char16_t>(button->property(kIconProperty).toUInt());
    const bool shown = theme.look().style == LookStyle::Fluent || icon == static_cast<char16_t>(LookIcon::Language);
    if (!shown || iconFont().isEmpty()) {
        button->setIcon(QIcon());
        return;
    }
    const ThemeTokens &t = theme.tokens();
    const int size = static_cast<int>(std::lround(kSize * theme.textScale()));
    const bool accent = button->property("accent").toBool();
    QIcon icons;
    icons.addPixmap(draw(icon, accent ? t.textOnAccent : t.textPrimary, size), QIcon::Normal, QIcon::Off);
    icons.addPixmap(draw(icon, t.textOnAccent, size), QIcon::Normal, QIcon::On);
    icons.addPixmap(draw(icon, t.textDisabled, size), QIcon::Disabled, QIcon::Off);
    icons.addPixmap(draw(icon, t.textDisabled, size), QIcon::Disabled, QIcon::On);
    button->setIconSize({size + kGap, size});
    button->setIcon(icons);
}

} // namespace

void setLookIcon(QAbstractButton *button, LookIcon icon)
{
    const bool known = button->property(kIconProperty).isValid();
    button->setProperty(kIconProperty, static_cast<uint>(icon));
    if (!known)
        QObject::connect(&Theme::instance(), &Theme::changed, button, [button] { show(button); });
    show(button);
}
