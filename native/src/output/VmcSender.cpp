#include "output/VmcSender.h"

#include <QtEndian>

#include <algorithm>
#include <array>
#include <cstring>

namespace {

// Keep each datagram below a typical Ethernet MTU so LAN receivers never see IP fragmentation.
constexpr qsizetype kMaxDatagram = 1400;
const QByteArray kBundleHeader("#bundle\0", 8); // OSC bundle tag including its NUL terminator

void appendPadded(QByteArray &out, const QByteArray &text)
{
    out.append(text);
    out.append('\0');
    while (out.size() % 4 != 0)
        out.append('\0');
}

void appendFloat(QByteArray &out, float value)
{
    quint32 bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    const quint32 be = qToBigEndian(bits);
    out.append(reinterpret_cast<const char *>(&be), sizeof(be));
}

void appendInt(QByteArray &out, qint32 value)
{
    const qint32 be = qToBigEndian(value);
    out.append(reinterpret_cast<const char *>(&be), sizeof(be));
}

class OscMessage
{
public:
    explicit OscMessage(const char *address) { appendPadded(m_head, address); m_tags = ","; }
    OscMessage &s(const QString &v) { m_tags += 's'; appendPadded(m_args, v.toUtf8()); return *this; }
    OscMessage &f(float v) { m_tags += 'f'; appendFloat(m_args, v); return *this; }
    OscMessage &i(qint32 v) { m_tags += 'i'; appendInt(m_args, v); return *this; }
    QByteArray bytes() const
    {
        QByteArray out = m_head;
        appendPadded(out, m_tags);
        out.append(m_args);
        return out;
    }

private:
    QByteArray m_head;
    QByteArray m_tags;
    QByteArray m_args;
};

// Canonical (right-handed, +X = avatar left, +Z forward) -> Unity (left-handed, +X = avatar right).
QVector3D toUnity(const QVector3D &v) { return {-v.x(), v.y(), v.z()}; }
QQuaternion toUnity(const QQuaternion &q) { return {q.scalar(), q.x(), -q.y(), -q.z()}; }

OscMessage bonePos(const QString &name, const QVector3D &p, const QQuaternion &q)
{
    OscMessage m("/VMC/Ext/Bone/Pos");
    m.s(name).f(p.x()).f(p.y()).f(p.z()).f(q.x()).f(q.y()).f(q.z()).f(q.scalar());
    return m;
}

} // namespace

VmcSender::VmcSender(QObject *parent)
    : QObject(parent)
{
}

bool VmcSender::setTarget(const QString &host, quint16 port, QString *error)
{
    QHostAddress address;
    const QString trimmed = host.trimmed();
    if (trimmed.compare(QStringLiteral("localhost"), Qt::CaseInsensitive) == 0)
        address = QHostAddress::LocalHost;
    else if (!address.setAddress(trimmed)) {
        if (error)
            *error = tr("\"%1\" is not an IP address").arg(trimmed);
        return false;
    }
    if (port == 0) {
        if (error)
            *error = tr("Port must be between 1 and 65535");
        return false;
    }
    m_host = address;
    m_port = port;
    return true;
}

void VmcSender::addMessage(const QByteArray &message)
{
    if (m_bundle.size() + 4 + message.size() > kMaxDatagram)
        flush();
    if (m_bundle.isEmpty()) {
        m_bundle = kBundleHeader;
        appendInt(m_bundle, 0); // OSC time tag 1 = "immediately"
        appendInt(m_bundle, 1);
    }
    appendInt(m_bundle, static_cast<qint32>(message.size()));
    m_bundle.append(message);
}

void VmcSender::flush()
{
    if (m_bundle.isEmpty())
        return;
    const qint64 written = m_socket.writeDatagram(m_bundle, m_host, m_port);
    m_bundle.clear();
    if (written < 0 && !m_failing) {
        m_failing = true;
        emit sendFailed(m_socket.errorString());
    } else if (written >= 0 && m_failing) {
        m_failing = false;
        emit sendRecovered();
    }
}

void VmcSender::send(const HumanoidRig &rig, const Expressions &e, float timeSeconds)
{
    addMessage(OscMessage("/VMC/Ext/OK").i(1).bytes());
    addMessage(OscMessage("/VMC/Ext/T").f(timeSeconds).bytes());
    addMessage(OscMessage("/VMC/Ext/Root/Pos").s(QStringLiteral("root")).f(0).f(0).f(0).f(0).f(0).f(0).f(1).bytes());

    for (int i = 0; i < kBoneCount; ++i) {
        const Bone b = static_cast<Bone>(i);
        const QVector3D local = b == Bone::Hips ? rig.hipsPosition() : rig.restOffset(b);
        addMessage(bonePos(HumanoidRig::unityName(b), toUnity(local), toUnity(rig.localRotation(b))).bytes());
    }

    // Eye bones from the gaze: receivers apply bone rotations as given, so scale the gaze down to a
    // natural eye-bone range (as a VRM look-at range map would) and limit it.
    constexpr float kVmcGazeToBone = 0.3f;
    constexpr float kVmcEyeYawLimit = 12.0f;
    constexpr float kVmcEyePitchLimit = 10.0f;
    const float eyeYaw = std::clamp(e.lookYaw * kVmcGazeToBone, -kVmcEyeYawLimit, kVmcEyeYawLimit);
    const float eyePitch = std::clamp(e.lookPitch * kVmcGazeToBone, -kVmcEyePitchLimit, kVmcEyePitchLimit);
    const QQuaternion eyes = QQuaternion::fromAxisAndAngle(0.0f, 1.0f, 0.0f, eyeYaw) * QQuaternion::fromAxisAndAngle(1.0f, 0.0f, 0.0f, -eyePitch);
    const QVector3D kLeftEyeOffset(0.03f, 0.07f, 0.04f); // approximate, relative to the head
    addMessage(bonePos(QStringLiteral("LeftEye"), toUnity(kLeftEyeOffset), toUnity(eyes)).bytes());
    addMessage(bonePos(QStringLiteral("RightEye"), toUnity(QVector3D(-kLeftEyeOffset.x(), kLeftEyeOffset.y(), kLeftEyeOffset.z())), toUnity(eyes)).bytes());

    // Eyebrows use the Perfect Sync (ARKit) names; receivers apply them when the model has those clips.
    const std::array<std::pair<const char *, float>, 14> blends{{
        {"Blink_L", e.blinkLeft}, {"Blink_R", e.blinkRight}, {"A", e.aa}, {"I", e.ih},
        {"U", e.ou}, {"E", e.ee}, {"O", e.oh}, {"Joy", e.happy}, {"Sorrow", e.sad},
        {"BrowInnerUp", 0.5f * (e.browUpLeft + e.browUpRight)}, {"BrowOuterUpLeft", e.browUpLeft},
        {"BrowOuterUpRight", e.browUpRight}, {"BrowDownLeft", e.browDownLeft}, {"BrowDownRight", e.browDownRight},
    }};
    for (const auto &[name, value] : blends)
        addMessage(OscMessage("/VMC/Ext/Blend/Val").s(QString::fromLatin1(name)).f(value).bytes());
    addMessage(OscMessage("/VMC/Ext/Blend/Apply").bytes());
    flush();
}
