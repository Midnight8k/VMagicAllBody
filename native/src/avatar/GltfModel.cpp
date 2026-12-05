#include "avatar/GltfModel.h"

#include <QCoreApplication>
#include <QDebug>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QtEndian>

#include <cstring>
#include <stdexcept>

namespace gltf {

namespace {

constexpr quint32 kGlbMagic = 0x46546C67;  // "glTF"
constexpr quint32 kChunkJson = 0x4E4F534A; // "JSON"
constexpr quint32 kChunkBin = 0x004E4942;  // "BIN\0"
constexpr qint64 kMaxFileBytes = 1024LL * 1024 * 1024;

enum ComponentType : int {
    Byte = 5120,
    UnsignedByte = 5121,
    Short = 5122,
    UnsignedShort = 5123,
    UnsignedInt = 5125,
    Float = 5126,
};

constexpr int kWrapClampToEdge = 33071;

[[noreturn]] void fail(const QString &message)
{
    throw std::runtime_error(message.toStdString());
}

int componentSize(int type)
{
    switch (type) {
    case Byte:
    case UnsignedByte:
        return 1;
    case Short:
    case UnsignedShort:
        return 2;
    case UnsignedInt:
    case Float:
        return 4;
    default:
        fail(QStringLiteral("unsupported accessor component type %1").arg(type));
    }
}

int componentCount(const QString &type)
{
    if (type == QLatin1String("SCALAR"))
        return 1;
    if (type == QLatin1String("VEC2"))
        return 2;
    if (type == QLatin1String("VEC3"))
        return 3;
    if (type == QLatin1String("VEC4"))
        return 4;
    if (type == QLatin1String("MAT4"))
        return 16;
    fail(QStringLiteral("unsupported accessor type %1").arg(type));
}

// Reads one component as float, applying glTF normalization rules when `normalized` is set.
float readComponent(const char *p, int type, bool normalized)
{
    switch (type) {
    case Float: {
        float v;
        std::memcpy(&v, p, 4);
        return qFromLittleEndian(v);
    }
    case UnsignedByte: {
        const auto v = static_cast<quint8>(*p);
        return normalized ? v / 255.0f : v;
    }
    case Byte: {
        const auto v = static_cast<qint8>(*p);
        return normalized ? std::max(v / 127.0f, -1.0f) : v;
    }
    case UnsignedShort: {
        const auto v = qFromLittleEndian<quint16>(p);
        return normalized ? v / 65535.0f : v;
    }
    case Short: {
        const auto v = qFromLittleEndian<qint16>(p);
        return normalized ? std::max(v / 32767.0f, -1.0f) : v;
    }
    case UnsignedInt:
        return static_cast<float>(qFromLittleEndian<quint32>(p));
    default:
        fail(QStringLiteral("unsupported component type %1").arg(type));
    }
}

quint32 readIndex(const char *p, int type)
{
    switch (type) {
    case UnsignedByte:
        return static_cast<quint8>(*p);
    case UnsignedShort:
        return qFromLittleEndian<quint16>(p);
    case UnsignedInt:
        return qFromLittleEndian<quint32>(p);
    default:
        fail(QStringLiteral("unsupported index type %1").arg(type));
    }
}

class Reader
{
public:
    Reader(const QJsonObject &json, const QByteArray &bin)
        : m_accessors(json[QStringLiteral("accessors")].toArray())
        , m_views(json[QStringLiteral("bufferViews")].toArray())
        , m_bin(bin)
    {
    }

    // Returns the byte span [offset, offset + length) of a buffer view, bounds-checked.
    QByteArrayView view(int index, qint64 extraOffset = 0) const
    {
        if (index < 0 || index >= m_views.size())
            fail(QStringLiteral("bufferView %1 out of range").arg(index));
        const QJsonObject v = m_views[index].toObject();
        if (v[QStringLiteral("buffer")].toInt(0) != 0)
            fail(QStringLiteral("only the GLB binary buffer is supported"));
        const qint64 offset = v[QStringLiteral("byteOffset")].toInteger(0) + extraOffset;
        const qint64 length = v[QStringLiteral("byteLength")].toInteger(0) - extraOffset;
        if (offset < 0 || length < 0 || offset + length > m_bin.size())
            fail(QStringLiteral("bufferView %1 exceeds the binary chunk").arg(index));
        return QByteArrayView(m_bin.constData() + offset, length);
    }

    int stride(int viewIndex) const { return m_views[viewIndex].toObject()[QStringLiteral("byteStride")].toInt(0); }

    // Reads an accessor as floats (count * components), including sparse substitution.
    std::vector<float> floats(int index, int *components = nullptr) const
    {
        const QJsonObject a = accessor(index);
        const int type = a[QStringLiteral("componentType")].toInt();
        const int comps = componentCount(a[QStringLiteral("type")].toString());
        const qint64 count = a[QStringLiteral("count")].toInteger();
        const bool normalized = a[QStringLiteral("normalized")].toBool(false);
        if (count < 0 || count > (1LL << 26))
            fail(QStringLiteral("accessor %1 has an invalid count").arg(index));
        std::vector<float> out(static_cast<size_t>(count * comps), 0.0f);
        const int csize = componentSize(type);
        if (a.contains(QStringLiteral("bufferView"))) {
            const int viewIndex = a[QStringLiteral("bufferView")].toInt();
            const QByteArrayView data = view(viewIndex, a[QStringLiteral("byteOffset")].toInteger(0));
            const int elementSize = csize * comps;
            const int s = stride(viewIndex) > 0 ? stride(viewIndex) : elementSize;
            if (count > 0 && (count - 1) * s + elementSize > data.size())
                fail(QStringLiteral("accessor %1 reads past its bufferView").arg(index));
            for (qint64 i = 0; i < count; ++i) {
                const char *base = data.data() + i * s;
                for (int c = 0; c < comps; ++c)
                    out[static_cast<size_t>(i * comps + c)] = readComponent(base + c * csize, type, normalized);
            }
        }
        if (a.contains(QStringLiteral("sparse")))
            applySparse(a[QStringLiteral("sparse")].toObject(), type, comps, normalized, count, out);
        if (components)
            *components = comps;
        return out;
    }

    std::vector<quint32> indices(int index) const
    {
        const QJsonObject a = accessor(index);
        const int type = a[QStringLiteral("componentType")].toInt();
        const qint64 count = a[QStringLiteral("count")].toInteger();
        const QByteArrayView data = view(a[QStringLiteral("bufferView")].toInt(-1), a[QStringLiteral("byteOffset")].toInteger(0));
        const int csize = componentSize(type);
        if (count < 0 || count * csize > data.size())
            fail(QStringLiteral("index accessor %1 is out of bounds").arg(index));
        std::vector<quint32> out(static_cast<size_t>(count));
        for (qint64 i = 0; i < count; ++i)
            out[static_cast<size_t>(i)] = readIndex(data.data() + i * csize, type);
        return out;
    }

private:
    QJsonObject accessor(int index) const
    {
        if (index < 0 || index >= m_accessors.size())
            fail(QStringLiteral("accessor %1 out of range").arg(index));
        return m_accessors[index].toObject();
    }

    void applySparse(const QJsonObject &sparse, int type, int comps, bool normalized, qint64 count,
                     std::vector<float> &out) const
    {
        const qint64 n = sparse[QStringLiteral("count")].toInteger();
        const QJsonObject idx = sparse[QStringLiteral("indices")].toObject();
        const QJsonObject val = sparse[QStringLiteral("values")].toObject();
        const int idxType = idx[QStringLiteral("componentType")].toInt();
        const QByteArrayView idxData = view(idx[QStringLiteral("bufferView")].toInt(-1), idx[QStringLiteral("byteOffset")].toInteger(0));
        const QByteArrayView valData = view(val[QStringLiteral("bufferView")].toInt(-1), val[QStringLiteral("byteOffset")].toInteger(0));
        const int idxSize = componentSize(idxType);
        const int csize = componentSize(type);
        if (n < 0 || n * idxSize > idxData.size() || n * csize * comps > valData.size())
            fail(QStringLiteral("sparse accessor out of bounds"));
        for (qint64 i = 0; i < n; ++i) {
            const quint32 target = readIndex(idxData.data() + i * idxSize, idxType);
            if (target >= count)
                fail(QStringLiteral("sparse index out of range"));
            for (int c = 0; c < comps; ++c)
                out[static_cast<size_t>(target) * comps + c] =
                    readComponent(valData.data() + (i * comps + c) * csize, type, normalized);
        }
    }

    QJsonArray m_accessors;
    QJsonArray m_views;
    const QByteArray &m_bin;
};

std::vector<QVector3D> toVec3(const std::vector<float> &f)
{
    std::vector<QVector3D> v(f.size() / 3);
    for (size_t i = 0; i < v.size(); ++i)
        v[i] = QVector3D(f[i * 3], f[i * 3 + 1], f[i * 3 + 2]);
    return v;
}

QVector3D vec3(const QJsonArray &a, const QVector3D &fallback)
{
    return a.size() == 3 ? QVector3D(static_cast<float>(a[0].toDouble()), static_cast<float>(a[1].toDouble()),
                                     static_cast<float>(a[2].toDouble()))
                         : fallback;
}

} // namespace

TextureRef parseTextureRef(const QJsonObject &o)
{
    TextureRef ref;
    if (o.isEmpty())
        return ref;
    ref.texture = o[QStringLiteral("index")].toInt(-1);
    ref.texCoord = o[QStringLiteral("texCoord")].toInt(0);
    const QJsonObject tt = o[QStringLiteral("extensions")].toObject()[QStringLiteral("KHR_texture_transform")].toObject();
    if (!tt.isEmpty()) {
        const QJsonArray off = tt[QStringLiteral("offset")].toArray();
        const QJsonArray sc = tt[QStringLiteral("scale")].toArray();
        if (off.size() == 2)
            ref.offset = QVector2D(static_cast<float>(off[0].toDouble()), static_cast<float>(off[1].toDouble()));
        if (sc.size() == 2)
            ref.scale = QVector2D(static_cast<float>(sc[0].toDouble()), static_cast<float>(sc[1].toDouble()));
    }
    return ref;
}

QMatrix4x4 Node::localMatrix() const
{
    QMatrix4x4 m;
    m.translate(translation);
    m.rotate(rotation);
    m.scale(scale);
    return m;
}

bool Model::load(const QString &path, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QCoreApplication::translate("VrmAvatar", "cannot open %1: %2").arg(path, file.errorString());
        return false;
    }
    if (file.size() > kMaxFileBytes) {
        if (error)
            *error = QCoreApplication::translate("VrmAvatar", "file is larger than 1 GB");
        return false;
    }
    const QByteArray data = file.readAll();
    try {
        if (data.size() < 20)
            fail(QStringLiteral("file too small to be a GLB"));
        if (qFromLittleEndian<quint32>(data.constData()) != kGlbMagic)
            fail(QStringLiteral("not a binary glTF (.glb/.vrm) file"));
        if (qFromLittleEndian<quint32>(data.constData() + 4) != 2)
            fail(QStringLiteral("only glTF 2.0 is supported"));
        qint64 pos = 12;
        QByteArray jsonChunk;
        while (pos + 8 <= data.size()) {
            const quint32 length = qFromLittleEndian<quint32>(data.constData() + pos);
            const quint32 type = qFromLittleEndian<quint32>(data.constData() + pos + 4);
            pos += 8;
            if (pos + length > data.size())
                fail(QStringLiteral("truncated GLB chunk"));
            if (type == kChunkJson)
                jsonChunk = data.mid(pos, length);
            else if (type == kChunkBin && m_bin.isEmpty())
                m_bin = data.mid(pos, length);
            pos += length;
        }
        QJsonParseError parseError;
        const QJsonDocument doc = QJsonDocument::fromJson(jsonChunk, &parseError);
        if (parseError.error != QJsonParseError::NoError || !doc.isObject())
            fail(QStringLiteral("invalid glTF JSON: %1").arg(parseError.errorString()));
        json = doc.object();
        return parse(error);
    } catch (const std::exception &e) {
        if (error)
            *error = QString::fromUtf8(e.what());
        return false;
    }
}

bool Model::parse(QString *)
{
    const Reader reader(json, m_bin);

    // Images and textures. An undecodable image is not fatal (the surface renders untextured), but say so.
    int undecodable = 0;
    for (const QJsonValue &v : json[QStringLiteral("images")].toArray()) {
        const QJsonObject img = v.toObject();
        QImage image;
        if (img.contains(QStringLiteral("bufferView"))) {
            const QByteArrayView bytes = reader.view(img[QStringLiteral("bufferView")].toInt());
            image.loadFromData(bytes);
        }
        if (image.isNull())
            ++undecodable;
        images.push_back(image.isNull() ? QImage() : image.convertToFormat(QImage::Format_RGBA8888));
    }
    if (undecodable > 0)
        qWarning("glTF: %d embedded image(s) could not be decoded and will render untextured", undecodable);
    const QJsonArray samplers = json[QStringLiteral("samplers")].toArray();
    for (const QJsonValue &v : json[QStringLiteral("textures")].toArray()) {
        const QJsonObject t = v.toObject();
        Texture tex;
        tex.image = t[QStringLiteral("source")].toInt(-1);
        const int s = t[QStringLiteral("sampler")].toInt(-1);
        if (s >= 0 && s < samplers.size()) {
            const QJsonObject sampler = samplers[s].toObject();
            tex.repeatS = sampler[QStringLiteral("wrapS")].toInt(10497) != kWrapClampToEdge;
            tex.repeatT = sampler[QStringLiteral("wrapT")].toInt(10497) != kWrapClampToEdge;
        }
        textures.push_back(tex);
    }

    // Materials
    for (const QJsonValue &v : json[QStringLiteral("materials")].toArray()) {
        const QJsonObject m = v.toObject();
        Material mat;
        mat.name = m[QStringLiteral("name")].toString();
        const QJsonObject pbr = m[QStringLiteral("pbrMetallicRoughness")].toObject();
        const QJsonArray bc = pbr[QStringLiteral("baseColorFactor")].toArray();
        if (bc.size() == 4)
            mat.baseColor = QVector4D(static_cast<float>(bc[0].toDouble()), static_cast<float>(bc[1].toDouble()),
                                      static_cast<float>(bc[2].toDouble()), static_cast<float>(bc[3].toDouble()));
        mat.baseColorTexture = parseTextureRef(pbr[QStringLiteral("baseColorTexture")].toObject());
        mat.emissive = vec3(m[QStringLiteral("emissiveFactor")].toArray(), QVector3D());
        mat.emissiveTexture = parseTextureRef(m[QStringLiteral("emissiveTexture")].toObject());
        mat.normalTexture = parseTextureRef(m[QStringLiteral("normalTexture")].toObject());
        const QString alpha = m[QStringLiteral("alphaMode")].toString(QStringLiteral("OPAQUE"));
        mat.alphaMode = alpha == QLatin1String("MASK")    ? AlphaMode::Mask
                        : alpha == QLatin1String("BLEND") ? AlphaMode::Blend
                                                          : AlphaMode::Opaque;
        mat.alphaCutoff = static_cast<float>(m[QStringLiteral("alphaCutoff")].toDouble(0.5));
        mat.doubleSided = m[QStringLiteral("doubleSided")].toBool(false);
        mat.extensions = m[QStringLiteral("extensions")].toObject();
        materials.push_back(mat);
    }

    // Meshes
    for (const QJsonValue &v : json[QStringLiteral("meshes")].toArray()) {
        const QJsonObject m = v.toObject();
        Mesh mesh;
        mesh.name = m[QStringLiteral("name")].toString();
        for (const QJsonValue &w : m[QStringLiteral("weights")].toArray())
            mesh.defaultWeights.push_back(static_cast<float>(w.toDouble()));
        for (const QJsonValue &pv : m[QStringLiteral("primitives")].toArray()) {
            const QJsonObject p = pv.toObject();
            const int mode = p[QStringLiteral("mode")].toInt(4);
            if (mode != 4)
                continue; // only triangle lists
            const QJsonObject attr = p[QStringLiteral("attributes")].toObject();
            if (!attr.contains(QStringLiteral("POSITION")))
                continue;
            Primitive prim;
            prim.material = p[QStringLiteral("material")].toInt(-1);
            prim.position = toVec3(reader.floats(attr[QStringLiteral("POSITION")].toInt()));
            const size_t n = prim.position.size();
            if (attr.contains(QStringLiteral("NORMAL")))
                prim.normal = toVec3(reader.floats(attr[QStringLiteral("NORMAL")].toInt()));
            if (attr.contains(QStringLiteral("TEXCOORD_0"))) {
                const auto uv = reader.floats(attr[QStringLiteral("TEXCOORD_0")].toInt());
                prim.uv0.resize(uv.size() / 2);
                for (size_t i = 0; i < prim.uv0.size(); ++i)
                    prim.uv0[i] = QVector2D(uv[i * 2], uv[i * 2 + 1]);
            }
            if (attr.contains(QStringLiteral("JOINTS_0")) && attr.contains(QStringLiteral("WEIGHTS_0"))) {
                const auto j = reader.floats(attr[QStringLiteral("JOINTS_0")].toInt());
                const auto w = reader.floats(attr[QStringLiteral("WEIGHTS_0")].toInt());
                prim.joints.resize(j.size() / 4);
                prim.weights.resize(w.size() / 4);
                for (size_t i = 0; i < prim.joints.size(); ++i)
                    prim.joints[i] = {static_cast<quint16>(j[i * 4]), static_cast<quint16>(j[i * 4 + 1]),
                                      static_cast<quint16>(j[i * 4 + 2]), static_cast<quint16>(j[i * 4 + 3])};
                for (size_t i = 0; i < prim.weights.size(); ++i)
                    prim.weights[i] = QVector4D(w[i * 4], w[i * 4 + 1], w[i * 4 + 2], w[i * 4 + 3]);
            }
            if (p.contains(QStringLiteral("indices"))) {
                prim.indices = reader.indices(p[QStringLiteral("indices")].toInt());
            } else {
                prim.indices.resize(n);
                for (size_t i = 0; i < n; ++i)
                    prim.indices[i] = static_cast<quint32>(i);
            }
            for (quint32 index : prim.indices) {
                if (index >= n)
                    fail(QStringLiteral("mesh \"%1\" has an index past its vertex count").arg(mesh.name));
            }
            for (const QJsonValue &tv : p[QStringLiteral("targets")].toArray()) {
                const QJsonObject t = tv.toObject();
                MorphTarget target;
                if (t.contains(QStringLiteral("POSITION")))
                    target.position = toVec3(reader.floats(t[QStringLiteral("POSITION")].toInt()));
                if (t.contains(QStringLiteral("NORMAL")))
                    target.normal = toVec3(reader.floats(t[QStringLiteral("NORMAL")].toInt()));
                if ((!target.position.empty() && target.position.size() != n) || (!target.normal.empty() && target.normal.size() != n))
                    fail(QStringLiteral("morph target size mismatch in mesh \"%1\"").arg(mesh.name));
                prim.targets.push_back(std::move(target));
            }
            if ((!prim.normal.empty() && prim.normal.size() != n) || (!prim.uv0.empty() && prim.uv0.size() != n)
                || (!prim.joints.empty() && (prim.joints.size() != n || prim.weights.size() != n)))
                fail(QStringLiteral("attribute size mismatch in mesh \"%1\"").arg(mesh.name));
            mesh.primitives.push_back(std::move(prim));
        }
        meshes.push_back(std::move(mesh));
    }

    // Skins
    for (const QJsonValue &v : json[QStringLiteral("skins")].toArray()) {
        const QJsonObject s = v.toObject();
        Skin skin;
        for (const QJsonValue &j : s[QStringLiteral("joints")].toArray())
            skin.joints.push_back(j.toInt());
        if (s.contains(QStringLiteral("inverseBindMatrices"))) {
            const auto f = reader.floats(s[QStringLiteral("inverseBindMatrices")].toInt());
            for (size_t i = 0; i + 16 <= f.size(); i += 16) {
                // glTF matrices are column-major; QMatrix4x4(const float*) expects row-major.
                skin.inverseBind.push_back(QMatrix4x4(f.data() + i).transposed());
            }
        }
        skin.inverseBind.resize(skin.joints.size());
        skins.push_back(std::move(skin));
    }

    // Nodes
    const QJsonArray nodeArray = json[QStringLiteral("nodes")].toArray();
    nodes.resize(static_cast<size_t>(nodeArray.size()));
    for (int i = 0; i < nodeArray.size(); ++i) {
        const QJsonObject n = nodeArray[i].toObject();
        Node &node = nodes[static_cast<size_t>(i)];
        node.name = n[QStringLiteral("name")].toString();
        node.mesh = n[QStringLiteral("mesh")].toInt(-1);
        node.skin = n[QStringLiteral("skin")].toInt(-1);
        if (n.contains(QStringLiteral("matrix"))) {
            const QJsonArray ma = n[QStringLiteral("matrix")].toArray();
            float f[16];
            for (int k = 0; k < 16; ++k)
                f[k] = static_cast<float>(ma[k].toDouble());
            const QMatrix4x4 m = QMatrix4x4(f).transposed();
            node.translation = m.column(3).toVector3D();
            const QVector3D sx = m.column(0).toVector3D(), sy = m.column(1).toVector3D(), sz = m.column(2).toVector3D();
            node.scale = QVector3D(sx.length(), sy.length(), sz.length());
            QMatrix3x3 r;
            for (int row = 0; row < 3; ++row) {
                r(row, 0) = m(row, 0) / node.scale.x();
                r(row, 1) = m(row, 1) / node.scale.y();
                r(row, 2) = m(row, 2) / node.scale.z();
            }
            node.rotation = QQuaternion::fromRotationMatrix(r);
        } else {
            node.translation = vec3(n[QStringLiteral("translation")].toArray(), QVector3D());
            node.scale = vec3(n[QStringLiteral("scale")].toArray(), QVector3D(1, 1, 1));
            const QJsonArray r = n[QStringLiteral("rotation")].toArray();
            if (r.size() == 4) // glTF stores (x, y, z, w)
                node.rotation = QQuaternion(static_cast<float>(r[3].toDouble()), static_cast<float>(r[0].toDouble()),
                                            static_cast<float>(r[1].toDouble()), static_cast<float>(r[2].toDouble()));
        }
        for (const QJsonValue &c : n[QStringLiteral("children")].toArray())
            node.children.push_back(c.toInt());
    }
    for (size_t i = 0; i < nodes.size(); ++i) {
        for (int c : nodes[i].children) {
            if (c < 0 || c >= static_cast<int>(nodes.size()) || nodes[static_cast<size_t>(c)].parent >= 0)
                fail(QStringLiteral("invalid node hierarchy"));
            nodes[static_cast<size_t>(c)].parent = static_cast<int>(i);
        }
    }
    const int scene = json[QStringLiteral("scene")].toInt(0);
    const QJsonArray scenes = json[QStringLiteral("scenes")].toArray();
    if (scene < scenes.size()) {
        for (const QJsonValue &r : scenes[scene].toObject()[QStringLiteral("nodes")].toArray())
            roots.push_back(r.toInt());
    } else {
        for (size_t i = 0; i < nodes.size(); ++i)
            if (nodes[i].parent < 0)
                roots.push_back(static_cast<int>(i));
    }

    // Reference validation for indices used later without checks.
    auto checkIndex = [](int value, size_t size, const char *what) {
        if (value >= static_cast<int>(size))
            fail(QStringLiteral("%1 index %2 out of range").arg(QLatin1String(what)).arg(value));
    };
    for (const Node &n : nodes) {
        checkIndex(n.mesh, meshes.size(), "mesh");
        checkIndex(n.skin, skins.size(), "skin");
    }
    for (const Skin &s : skins)
        for (int j : s.joints)
            checkIndex(j < 0 ? static_cast<int>(nodes.size()) : j, nodes.size(), "joint");
    for (const Mesh &m : meshes)
        for (const Primitive &p : m.primitives)
            checkIndex(p.material, materials.size(), "material");
    for (const Texture &t : textures)
        checkIndex(t.image, images.size(), "image");
    for (Material &m : materials)
        for (TextureRef *r : {&m.baseColorTexture, &m.emissiveTexture, &m.normalTexture})
            if (r->texture >= static_cast<int>(textures.size()))
                r->texture = -1;
    m_bin.clear(); // everything is decoded; free the raw buffer
    return true;
}

} // namespace gltf
