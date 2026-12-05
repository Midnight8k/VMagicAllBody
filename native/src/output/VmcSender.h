#pragma once

#include "solver/AvatarSolver.h"
#include "solver/HumanoidRig.h"

#include <QByteArray>
#include <QHostAddress>
#include <QObject>
#include <QUdpSocket>

// Streams the rig to VMC Protocol receivers (VSeeFace, Warudo, VNyan, VMagicMirror, ...) over OSC/UDP.
// Bones are sent as Unity-space local transforms of a normalized humanoid; expressions as VRM 0.x
// BlendShapeClip names, eyebrows as Perfect Sync (ARKit) names.
class VmcSender : public QObject
{
    Q_OBJECT

public:
    explicit VmcSender(QObject *parent = nullptr);

    static constexpr quint16 kDefaultPort = 39539;

    // Returns false (and a message) if the host cannot be parsed or the port is 0.
    bool setTarget(const QString &host, quint16 port, QString *error);
    void send(const HumanoidRig &rig, const Expressions &expressions, float timeSeconds);

signals:
    // Emitted once when sending starts failing (not on every frame), and once when it recovers.
    void sendFailed(const QString &message);
    void sendRecovered();

private:
    void addMessage(const QByteArray &message);
    void flush();

    QUdpSocket m_socket;
    bool m_failing = false;
    QHostAddress m_host = QHostAddress(QHostAddress::LocalHost);
    quint16 m_port = kDefaultPort;
    QByteArray m_bundle;
};
