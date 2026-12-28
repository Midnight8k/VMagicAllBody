#pragma once

#include <QQuaternion>
#include <QString>
#include <QVector3D>

#include <array>
#include <optional>

// Humanoid bones in Unity HumanBodyBones naming (the names VMC Protocol uses).
// Thumb segments follow Unity: ThumbProximal = VRM1 thumbMetacarpal, etc.
enum class Bone : int {
    Hips, Spine, Chest, UpperChest, Neck, Head,
    LeftShoulder, LeftUpperArm, LeftLowerArm, LeftHand,
    RightShoulder, RightUpperArm, RightLowerArm, RightHand,
    LeftUpperLeg, LeftLowerLeg, LeftFoot, LeftToes,
    RightUpperLeg, RightLowerLeg, RightFoot, RightToes,
    LeftThumbProximal, LeftThumbIntermediate, LeftThumbDistal,
    LeftIndexProximal, LeftIndexIntermediate, LeftIndexDistal,
    LeftMiddleProximal, LeftMiddleIntermediate, LeftMiddleDistal,
    LeftRingProximal, LeftRingIntermediate, LeftRingDistal,
    LeftLittleProximal, LeftLittleIntermediate, LeftLittleDistal,
    RightThumbProximal, RightThumbIntermediate, RightThumbDistal,
    RightIndexProximal, RightIndexIntermediate, RightIndexDistal,
    RightMiddleProximal, RightMiddleIntermediate, RightMiddleDistal,
    RightRingProximal, RightRingIntermediate, RightRingDistal,
    RightLittleProximal, RightLittleIntermediate, RightLittleDistal,
    Count,
};

constexpr int kBoneCount = static_cast<int>(Bone::Count);
constexpr int boneIndex(Bone b) { return static_cast<int>(b); }

enum class RigSide { Centre, Left, Right, };

// Which side of the body a bone belongs to, from the enum layout above.
constexpr RigSide rigSide(Bone b)
{
    if ((b >= Bone::LeftShoulder && b <= Bone::LeftHand) || (b >= Bone::LeftUpperLeg && b <= Bone::LeftToes)
        || (b >= Bone::LeftThumbProximal && b <= Bone::LeftLittleDistal))
        return RigSide::Left;
    if ((b >= Bone::RightShoulder && b <= Bone::RightHand) || (b >= Bone::RightUpperLeg && b <= Bone::RightToes)
        || (b >= Bone::RightThumbProximal && b <= Bone::RightLittleDistal))
        return RigSide::Right;
    return RigSide::Centre;
}

// A built-in, normalized humanoid (T-pose, metres, facing +Z, avatar's left = +X, identity rest
// rotations - the same convention as a normalized VRM). Phase 1 drives this rig and streams its
// local rotations over VMC; receivers apply them to the user's own VRM.
class HumanoidRig
{
public:
    HumanoidRig();

    static QString unityName(Bone bone);

    std::optional<Bone> parent(Bone bone) const;
    QVector3D restOffset(Bone bone) const { return m_restOffset[static_cast<size_t>(bone)]; }

    QQuaternion localRotation(Bone bone) const { return m_local[static_cast<size_t>(bone)]; }
    void setLocalRotation(Bone bone, const QQuaternion &q) { m_local[static_cast<size_t>(bone)] = q; }
    void resetPose();

    QVector3D hipsPosition() const { return m_hipsPosition; }
    void setHipsPosition(const QVector3D &p)
    {
        m_hipsPosition = p;
        m_hipsShift = {};
    }
    // Moves the whole body away from where setHipsPosition() put it. The avatar camera does not follow this.
    void shiftHips(const QVector3D &by)
    {
        m_hipsPosition += by;
        m_hipsShift += by;
    }
    QVector3D hipsShift() const { return m_hipsShift; }

    QQuaternion worldRotation(Bone bone) const;
    QVector3D worldPosition(Bone bone) const;

private:
    std::array<int, kBoneCount> m_parent{};
    std::array<QVector3D, kBoneCount> m_restOffset{}; // offset from parent in the parent's rest frame
    std::array<QQuaternion, kBoneCount> m_local{};
    QVector3D m_hipsPosition;
    QVector3D m_hipsShift;
};
