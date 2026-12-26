#include "app/CameraPreview.h"

#include "app/Accessibility.h"

#include <QPainter>

#include <array>
#include <utility>

namespace {

constexpr std::array<std::pair<int, int>, 24> kPoseEdges{{
    {11, 12}, {11, 13}, {13, 15}, {12, 14}, {14, 16}, {11, 23}, {12, 24}, {23, 24},
    {23, 25}, {25, 27}, {27, 29}, {29, 31}, {27, 31}, {24, 26}, {26, 28}, {28, 30},
    {30, 32}, {28, 32}, {15, 17}, {15, 19}, {17, 19}, {16, 18}, {16, 20}, {18, 20},
}};
constexpr std::array<std::pair<int, int>, 21> kHandEdges{{
    {0, 1}, {1, 2}, {2, 3}, {3, 4}, {0, 5}, {5, 6}, {6, 7}, {7, 8}, {5, 9}, {9, 10}, {10, 11},
    {11, 12}, {9, 13}, {13, 14}, {14, 15}, {15, 16}, {13, 17}, {0, 17}, {17, 18}, {18, 19}, {19, 20},
}};
// Elbows, wrists and the pose model's hand points.
constexpr int kFirstArmPoint = 13;
constexpr int kLastArmPoint = 22;
constexpr float kMinVisibility = 0.5f;
constexpr int kFaceDotStep = 6;

} // namespace

CameraPreview::CameraPreview(QWidget *parent)
    : QWidget(parent)
{
    QSizePolicy policy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    policy.setHeightForWidth(true);
    setSizePolicy(policy);
    Accessibility::setPicture(this, tr("Camera preview"));
}

void CameraPreview::setFrame(const QImage &image, const TrackingFrame &frame)
{
    m_image = image;
    m_frame = frame;
    update();
}

void CameraPreview::setMirrored(bool mirrored)
{
    m_mirrored = mirrored;
    update();
}

void CameraPreview::setArmsShown(bool shown)
{
    m_armsShown = shown;
    update();
}

void CameraPreview::clear()
{
    m_image = QImage();
    m_frame = TrackingFrame();
    update();
}

void CameraPreview::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.fillRect(rect(), Qt::black);
    if (m_image.isNull()) {
        painter.setPen(QColor(169, 175, 186));
        painter.drawText(rect(), Qt::AlignCenter, tr("No camera"));
        return;
    }
    painter.setRenderHint(QPainter::Antialiasing);

    const QSizeF scaled = QSizeF(m_image.size()).scaled(size(), Qt::KeepAspectRatio);
    const QRectF target(QPointF((width() - scaled.width()) / 2.0, (height() - scaled.height()) / 2.0), scaled);
    if (m_mirrored) {
        painter.translate(target.center().x() * 2.0, 0.0);
        painter.scale(-1.0, 1.0);
    }
    painter.drawImage(target, m_image);

    auto map = [&](float x, float y) { return QPointF(target.left() + x * target.width(), target.top() + y * target.height()); };

    if (m_frame.pose) {
        painter.setPen(QPen(QColor(106, 168, 255, 230), 2.0));
        const auto &lm = m_frame.pose->image;
        auto isArm = [](int i) { return i >= kFirstArmPoint && i <= kLastArmPoint; };
        for (const auto &[a, b] : kPoseEdges) {
            if (!m_armsShown && (isArm(a) || isArm(b)))
                continue;
            const auto &p = lm[static_cast<size_t>(a)];
            const auto &q = lm[static_cast<size_t>(b)];
            if (p.visibility > kMinVisibility && q.visibility > kMinVisibility)
                painter.drawLine(map(p.x, p.y), map(q.x, q.y));
        }
    }
    for (const auto *hand : {&m_frame.leftHand, &m_frame.rightHand}) {
        if (!hand->has_value())
            continue;
        const auto &lm = (*hand)->image;
        painter.setPen(QPen(QColor(79, 209, 139), 2.0));
        for (const auto &[a, b] : kHandEdges)
            painter.drawLine(map(lm[static_cast<size_t>(a)].x, lm[static_cast<size_t>(a)].y),
                             map(lm[static_cast<size_t>(b)].x, lm[static_cast<size_t>(b)].y));
    }
    if (m_frame.face && m_frame.width > 0 && m_frame.height > 0) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(240, 181, 74, 200));
        const auto &pts = m_frame.face->points;
        for (size_t i = 0; i < pts.size(); i += kFaceDotStep)
            painter.drawEllipse(map(pts[i].x() / m_frame.width, pts[i].y() / m_frame.height), 1.5, 1.5);
    }
}
