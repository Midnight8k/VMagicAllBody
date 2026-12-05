#include "avatar/SpringBones.h"

#include "avatar/VrmAvatar.h"

#include <QJsonArray>
#include <QMatrix3x3>

#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace {

constexpr float kVrm0LeafTailLength = 0.07f; // UniVRM: leaf bones get a virtual 7 cm tail
constexpr float kMaxStep = 1.0f / 60.0f;
constexpr int kMaxSubSteps = 4;
constexpr float kMinTailLength = 1.0e-5f;

QVector3D position(const QMatrix4x4 &m) { return m.column(3).toVector3D(); }

QQuaternion rotationOf(const QMatrix4x4 &m)
{
    QMatrix3x3 r;
    for (int c = 0; c < 3; ++c) {
        const QVector3D axis = m.column(c).toVector3D().normalized();
        r(0, c) = axis.x();
        r(1, c) = axis.y();
        r(2, c) = axis.z();
    }
    return QQuaternion::fromRotationMatrix(r).normalized();
}

QVector3D vec3(const QJsonValue &v, const QVector3D &fallback = {})
{
    if (v.isArray()) {
        const QJsonArray a = v.toArray();
        if (a.size() == 3)
            return {static_cast<float>(a[0].toDouble()), static_cast<float>(a[1].toDouble()), static_cast<float>(a[2].toDouble())};
    } else if (v.isObject()) { // VRM 0.x {x, y, z}
        const QJsonObject o = v.toObject();
        return {static_cast<float>(o[QStringLiteral("x")].toDouble()), static_cast<float>(o[QStringLiteral("y")].toDouble()),
                static_cast<float>(o[QStringLiteral("z")].toDouble())};
    }
    return fallback;
}

// VRM 0.x stores offsets and directions in Unity space; glTF space has z flipped.
QVector3D fromUnity(const QVector3D &v) { return {v.x(), v.y(), -v.z()}; }

QVector3D closestOnSegment(const QVector3D &p, const QVector3D &a, const QVector3D &b)
{
    const QVector3D ab = b - a;
    const float len2 = ab.lengthSquared();
    if (len2 < 1.0e-12f)
        return a;
    const float t = std::clamp(QVector3D::dotProduct(p - a, ab) / len2, 0.0f, 1.0f);
    return a + ab * t;
}

} // namespace

void SpringBones::build(const gltf::Model &model, const QJsonObject &ext, bool vrm0, const NodePose &rest)
{
    m_joints.clear();
    m_colliders.clear();
    const int nodeCount = static_cast<int>(model.nodes.size());
    auto validNode = [nodeCount](int n) { return n >= 0 && n < nodeCount; };
    std::vector<std::vector<int>> groups; // collider group -> collider indices

    auto addJoint = [&](int node, const QVector3D &tailLocal, Joint params, const std::vector<int> &groupIds) {
        if (!validNode(node) || tailLocal.length() < kMinTailLength)
            return;
        params.node = node;
        params.parent = model.nodes[static_cast<size_t>(node)].parent;
        params.tailLocal = tailLocal;
        params.boneAxis = tailLocal.normalized();
        params.initialLocalRotation = rest.rotation[static_cast<size_t>(node)];
        for (int g : groupIds) {
            if (g >= 0 && g < static_cast<int>(groups.size()))
                params.colliders.insert(params.colliders.end(), groups[static_cast<size_t>(g)].begin(), groups[static_cast<size_t>(g)].end());
        }
        m_joints.push_back(std::move(params));
    };
    auto groupList = [](const QJsonArray &a) {
        std::vector<int> ids;
        for (const QJsonValue &v : a)
            ids.push_back(v.toInt(-1));
        return ids;
    };

    if (vrm0) {
        const QJsonObject sa = ext[QStringLiteral("secondaryAnimation")].toObject();
        for (const QJsonValue &gv : sa[QStringLiteral("colliderGroups")].toArray()) {
            const QJsonObject g = gv.toObject();
            const int node = g[QStringLiteral("node")].toInt(-1);
            std::vector<int> ids;
            for (const QJsonValue &cv : g[QStringLiteral("colliders")].toArray()) {
                if (!validNode(node))
                    break;
                const QJsonObject c = cv.toObject();
                Collider col;
                col.node = node;
                col.offset = fromUnity(vec3(c[QStringLiteral("offset")]));
                col.radius = static_cast<float>(c[QStringLiteral("radius")].toDouble());
                ids.push_back(static_cast<int>(m_colliders.size()));
                m_colliders.push_back(col);
            }
            groups.push_back(std::move(ids));
        }
        std::unordered_set<int> seen;
        for (const QJsonValue &bv : sa[QStringLiteral("boneGroups")].toArray()) {
            const QJsonObject b = bv.toObject();
            Joint params;
            params.stiffness = static_cast<float>(b[QStringLiteral("stiffiness")].toDouble(1.0)); // sic: VRM 0.x spelling
            params.gravityPower = static_cast<float>(b[QStringLiteral("gravityPower")].toDouble(0.0));
            params.gravityDir = fromUnity(vec3(b[QStringLiteral("gravityDir")], {0.0f, -1.0f, 0.0f})).normalized();
            params.dragForce = static_cast<float>(b[QStringLiteral("dragForce")].toDouble(0.4));
            params.hitRadius = static_cast<float>(b[QStringLiteral("hitRadius")].toDouble(0.02));
            const std::vector<int> ids = groupList(b[QStringLiteral("colliderGroups")].toArray());
            // Every root and all of its descendants are springs.
            std::vector<int> stack;
            for (const QJsonValue &r : b[QStringLiteral("bones")].toArray())
                stack.push_back(r.toInt(-1));
            std::reverse(stack.begin(), stack.end());
            while (!stack.empty()) {
                const int node = stack.back();
                stack.pop_back();
                if (!validNode(node) || !seen.insert(node).second)
                    continue;
                const auto &n = model.nodes[static_cast<size_t>(node)];
                QVector3D tail;
                if (!n.children.empty()) {
                    tail = rest.translation[static_cast<size_t>(n.children.front())];
                } else if (n.parent >= 0) {
                    const QVector3D head = position(rest.world[static_cast<size_t>(node)]);
                    const QVector3D dir = (head - position(rest.world[static_cast<size_t>(n.parent)])).normalized();
                    tail = rest.world[static_cast<size_t>(node)].inverted().map(head + dir * kVrm0LeafTailLength);
                }
                addJoint(node, tail, params, ids);
                for (auto it = n.children.rbegin(); it != n.children.rend(); ++it)
                    stack.push_back(*it);
            }
        }
    } else {
        for (const QJsonValue &cv : ext[QStringLiteral("colliders")].toArray()) {
            const QJsonObject c = cv.toObject();
            Collider col;
            col.node = c[QStringLiteral("node")].toInt(-1);
            const QJsonObject shape = c[QStringLiteral("shape")].toObject();
            const QJsonObject sphere = shape[QStringLiteral("sphere")].toObject();
            const QJsonObject capsule = shape[QStringLiteral("capsule")].toObject();
            const QJsonObject &s = capsule.isEmpty() ? sphere : capsule;
            col.offset = vec3(s[QStringLiteral("offset")]);
            col.radius = static_cast<float>(s[QStringLiteral("radius")].toDouble());
            col.capsule = !capsule.isEmpty();
            col.tail = vec3(s[QStringLiteral("tail")]);
            m_colliders.push_back(validNode(col.node) ? col : Collider{});
        }
        for (const QJsonValue &gv : ext[QStringLiteral("colliderGroups")].toArray()) {
            std::vector<int> ids;
            for (const QJsonValue &c : gv.toObject()[QStringLiteral("colliders")].toArray()) {
                const int idx = c.toInt(-1);
                if (idx >= 0 && idx < static_cast<int>(m_colliders.size()) && m_colliders[static_cast<size_t>(idx)].node >= 0)
                    ids.push_back(idx);
            }
            groups.push_back(std::move(ids));
        }
        for (const QJsonValue &sv : ext[QStringLiteral("springs")].toArray()) {
            const QJsonObject spring = sv.toObject();
            const QJsonArray joints = spring[QStringLiteral("joints")].toArray();
            const std::vector<int> ids = groupList(spring[QStringLiteral("colliderGroups")].toArray());
            for (int i = 0; i + 1 < joints.size(); ++i) {
                const QJsonObject j = joints[i].toObject();
                const int head = j[QStringLiteral("node")].toInt(-1);
                const int tailNode = joints[i + 1].toObject()[QStringLiteral("node")].toInt(-1);
                if (!validNode(head) || !validNode(tailNode))
                    continue;
                Joint params;
                params.stiffness = static_cast<float>(j[QStringLiteral("stiffness")].toDouble(1.0));
                params.gravityPower = static_cast<float>(j[QStringLiteral("gravityPower")].toDouble(0.0));
                params.gravityDir = vec3(j[QStringLiteral("gravityDir")], {0.0f, -1.0f, 0.0f}).normalized();
                params.dragForce = static_cast<float>(j[QStringLiteral("dragForce")].toDouble(0.5));
                params.hitRadius = static_cast<float>(j[QStringLiteral("hitRadius")].toDouble(0.0));
                const QVector3D tail = model.nodes[static_cast<size_t>(tailNode)].parent == head
                                           ? rest.translation[static_cast<size_t>(tailNode)]
                                           : rest.world[static_cast<size_t>(head)].inverted().map(position(rest.world[static_cast<size_t>(tailNode)]));
                addJoint(head, tail, params, ids);
            }
        }
    }
    reset(rest);
}

void SpringBones::reset(const NodePose &pose)
{
    for (Joint &j : m_joints) {
        j.currentTail = j.prevTail = pose.world[static_cast<size_t>(j.node)].map(j.tailLocal);
    }
}

void SpringBones::update(NodePose &pose, float dt)
{
    if (m_joints.empty() || dt <= 0.0f)
        return;
    const int steps = std::clamp(static_cast<int>(std::ceil(dt / kMaxStep)), 1, kMaxSubSteps);
    const float sub = std::min(dt, kMaxStep * kMaxSubSteps) / static_cast<float>(steps);
    for (int i = 0; i < steps; ++i)
        step(pose, sub);
}

void SpringBones::step(NodePose &pose, float dt)
{
    for (Joint &j : m_joints) {
        const auto node = static_cast<size_t>(j.node);
        const QMatrix4x4 parentWorld = j.parent >= 0 ? pose.world[static_cast<size_t>(j.parent)] : QMatrix4x4();
        QMatrix4x4 restLocal;
        restLocal.translate(pose.translation[node]);
        restLocal.rotate(j.initialLocalRotation);
        restLocal.scale(pose.scale[node]);
        const QMatrix4x4 headRest = parentWorld * restLocal;
        const QVector3D head = position(headRest);
        const float length = headRest.mapVector(j.tailLocal).length();
        const QQuaternion parentRot = rotationOf(parentWorld);

        // Verlet: inertia + stiffness (pull toward rest direction) + gravity.
        const QVector3D inertia = (j.currentTail - j.prevTail) * (1.0f - j.dragForce);
        const QVector3D stiffness = (parentRot * j.initialLocalRotation).rotatedVector(j.boneAxis) * (j.stiffness * dt);
        const QVector3D external = j.gravityDir * (j.gravityPower * dt);
        QVector3D next = j.currentTail + inertia + stiffness + external;
        next = head + (next - head).normalized() * length;

        for (int ci : j.colliders) {
            const Collider &c = m_colliders[static_cast<size_t>(ci)];
            const QMatrix4x4 &cw = pose.world[static_cast<size_t>(c.node)];
            const float scale = cw.mapVector({1.0f, 0.0f, 0.0f}).length();
            QVector3D centre = cw.map(c.offset);
            if (c.capsule)
                centre = closestOnSegment(next, centre, cw.map(c.tail));
            const float r = j.hitRadius + c.radius * scale;
            const QVector3D d = next - centre;
            if (d.lengthSquared() < r * r && d.lengthSquared() > 1.0e-12f) {
                next = centre + d.normalized() * r;
                next = head + (next - head).normalized() * length;
            }
        }
        j.prevTail = j.currentTail;
        j.currentTail = next;

        // Rotate the joint so its rest axis points at the simulated tail.
        const QQuaternion restWorldRot = parentRot * j.initialLocalRotation;
        const QVector3D toLocal = restWorldRot.inverted().rotatedVector(next - head).normalized();
        pose.rotation[node] = j.initialLocalRotation * QQuaternion::rotationTo(j.boneAxis, toLocal);
        pose.world[node] = parentWorld * pose.local(j.node);
    }
}
