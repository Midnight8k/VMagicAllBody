#pragma once

#include <QImage>
#include <QJsonObject>
#include <QMatrix4x4>
#include <QQuaternion>
#include <QString>
#include <QVector2D>
#include <QVector3D>
#include <QVector4D>

#include <array>
#include <vector>

// Minimal glTF 2.0 (.glb / .vrm) reader: nodes, skinned meshes with morph targets, materials and
// embedded images. Everything is decoded to CPU arrays; nothing here touches OpenGL.
namespace gltf {

struct TextureRef
{
    int texture = -1; // index into Model::textures
    int texCoord = 0;
    QVector2D offset = {0.0f, 0.0f}; // KHR_texture_transform
    QVector2D scale = {1.0f, 1.0f};
    bool valid() const { return texture >= 0; }
};

// Parses a glTF textureInfo object ({index, texCoord, extensions.KHR_texture_transform}).
TextureRef parseTextureRef(const QJsonObject &textureInfo);

enum class AlphaMode { Opaque, Mask, Blend, };

struct Material
{
    QString name;
    QVector4D baseColor = {1.0f, 1.0f, 1.0f, 1.0f}; // linear
    TextureRef baseColorTexture;
    QVector3D emissive = {0.0f, 0.0f, 0.0f};
    TextureRef emissiveTexture;
    TextureRef normalTexture;
    AlphaMode alphaMode = AlphaMode::Opaque;
    float alphaCutoff = 0.5f;
    bool doubleSided = false;
    QJsonObject extensions;
};

struct Texture
{
    int image = -1;
    bool repeatS = true;
    bool repeatT = true;
};

struct MorphTarget
{
    std::vector<QVector3D> position; // deltas, may be empty
    std::vector<QVector3D> normal;
};

struct Primitive
{
    std::vector<QVector3D> position;
    std::vector<QVector3D> normal;
    std::vector<QVector2D> uv0;
    std::vector<std::array<quint16, 4>> joints;
    std::vector<QVector4D> weights;
    std::vector<quint32> indices;
    int material = -1;
    std::vector<MorphTarget> targets;
};

struct Mesh
{
    QString name;
    std::vector<Primitive> primitives;
    std::vector<float> defaultWeights;
};

struct Skin
{
    std::vector<int> joints;
    std::vector<QMatrix4x4> inverseBind;
};

struct Node
{
    QString name;
    int parent = -1;
    std::vector<int> children;
    QVector3D translation;
    QQuaternion rotation;
    QVector3D scale = {1.0f, 1.0f, 1.0f};
    int mesh = -1;
    int skin = -1;

    QMatrix4x4 localMatrix() const;
};

class Model
{
public:
    // Parses a binary glTF file. Returns false and sets `error` for malformed or unsupported files.
    bool load(const QString &path, QString *error);

    QJsonObject json; // the whole glTF JSON (for extensions such as VRM)
    std::vector<Node> nodes;
    std::vector<Mesh> meshes;
    std::vector<Skin> skins;
    std::vector<Material> materials;
    std::vector<Texture> textures;
    std::vector<QImage> images;
    std::vector<int> roots; // scene root nodes

private:
    bool parse(QString *error);
    QByteArray m_bin;
};

} // namespace gltf
