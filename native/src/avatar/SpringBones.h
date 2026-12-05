#pragma once

#include "avatar/GltfModel.h"

#include <QJsonObject>
#include <QQuaternion>
#include <QVector3D>

#include <vector>

struct NodePose;

// Secondary motion for hair, skirts and accessories (VRM 0.x secondaryAnimation or VRMC_springBone),
// following the UniVRM Verlet formulation with sphere and capsule colliders.
class SpringBones
{
public:
    // `rest` must hold the rest pose with world matrices. `vrm0` selects the 0.x schema and its
    // Unity-space (z-flipped) offsets.
    void build(const gltf::Model &model, const QJsonObject &extension, bool vrm0, const NodePose &rest);
    // Simulates `dt` seconds. pose.world must be current for every node; spring joints' local
    // rotations and world matrices are updated in place.
    void update(NodePose &pose, float dt);
    void reset(const NodePose &pose);

private:
    struct Collider
    {
        int node = -1;
        QVector3D offset;
        float radius = 0.0f;
        bool capsule = false;
        QVector3D tail; // capsule end, node space
    };
    struct Joint
    {
        int node = -1;
        int parent = -1;
        QVector3D tailLocal; // tail position in the joint's local space (rest)
        QVector3D boneAxis;  // normalised tailLocal
        QQuaternion initialLocalRotation;
        float stiffness = 1.0f;
        float gravityPower = 0.0f;
        QVector3D gravityDir = {0.0f, -1.0f, 0.0f};
        float dragForce = 0.4f;
        float hitRadius = 0.0f;
        std::vector<int> colliders;
        QVector3D currentTail;
        QVector3D prevTail;
    };

    void step(NodePose &pose, float dt);

    std::vector<Joint> m_joints;
    std::vector<Collider> m_colliders;
};
