// 形を .glb に書く (GlbWrite.h)。

#include "rm_engine/mesh_edit/runtime/GlbWrite.h"

#include "base/Json.h"

#include <algorithm>
#include <cstring>

namespace rm::mesh_edit {

namespace {

using space3d::MeshData;

void Align4(std::string& s, char pad) {
    while (s.size() % 4 != 0) s.push_back(pad);
}
void PutU32(std::string& s, uint32_t v) {
    char b[4];
    std::memcpy(b, &v, 4);  // (Windows: リトルエンディアン)
    s.append(b, 4);
}
template <class T>
void PutRaw(std::string& s, const T& v) {
    char b[sizeof(T)];
    std::memcpy(b, &v, sizeof(T));
    s.append(b, sizeof(T));
}

const char* MimeOf(const std::vector<uint8_t>& b) {
    if (b.size() >= 8 && b[0] == 0x89 && b[1] == 'P' && b[2] == 'N' && b[3] == 'G') return "image/png";
    if (b.size() >= 3 && b[0] == 0xFF && b[1] == 0xD8 && b[2] == 0xFF) return "image/jpeg";
    return nullptr;
}

json::Value Floats(std::initializer_list<float> v) {
    json::Value a = json::Value::MakeArray();
    for (const float f : v) a.Push(static_cast<double>(f));
    return a;
}

// glTF の書き手: バイナリのバッファーと、そこを指すバッファービュー・アクセサー。
struct Writer {
    std::string bin;
    json::Value views = json::Value::MakeArray();
    json::Value accessors = json::Value::MakeArray();

    int View(const std::string& bytes, int target) {
        Align4(bin, '\0');
        json::Value v = json::Value::MakeObject();
        v.Set("buffer", 0);
        v.Set("byteOffset", static_cast<int64_t>(bin.size()));
        v.Set("byteLength", static_cast<int64_t>(bytes.size()));
        if (target != 0) v.Set("target", target);
        bin += bytes;
        views.Push(std::move(v));
        return static_cast<int>(views.Size()) - 1;
    }
    int Accessor(int view, int componentType, size_t count, const char* type, json::Value min = {}, json::Value max = {}) {
        json::Value a = json::Value::MakeObject();
        a.Set("bufferView", view);
        a.Set("componentType", componentType);
        a.Set("count", static_cast<int64_t>(count));
        a.Set("type", type);
        if (!min.IsNull()) a.Set("min", std::move(min));
        if (!max.IsNull()) a.Set("max", std::move(max));
        accessors.Push(std::move(a));
        return static_cast<int>(accessors.Size()) - 1;
    }
};

constexpr int kFloat = 5126, kUInt = 5125;
constexpr int kArrayBuffer = 34962, kElementArrayBuffer = 34963;

}  // namespace

std::string WriteGlb(const MeshData& mesh, const ImageBytes& images) {
    Writer w;
    // 頂点 (左右を反転: 既定の読み方が戻す)。
    std::string positions, normals, uvs;
    Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    for (const space3d::MeshVertex& v : mesh.vertices) {
        const Vec3 p{-v.position.x, v.position.y, v.position.z};
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
        PutRaw(positions, p.x), PutRaw(positions, p.y), PutRaw(positions, p.z);
        PutRaw(normals, -v.normal.x), PutRaw(normals, v.normal.y), PutRaw(normals, v.normal.z);
        PutRaw(uvs, v.uv.x), PutRaw(uvs, v.uv.y);
    }
    if (mesh.vertices.empty()) lo = hi = {0, 0, 0};
    const size_t n = mesh.vertices.size();
    const int posAcc = w.Accessor(w.View(positions, kArrayBuffer), kFloat, n, "VEC3", Floats({lo.x, lo.y, lo.z}), Floats({hi.x, hi.y, hi.z}));
    const int normAcc = w.Accessor(w.View(normals, kArrayBuffer), kFloat, n, "VEC3");
    const int uvAcc = w.Accessor(w.View(uvs, kArrayBuffer), kFloat, n, "VEC2");

    // 絵: PNG と JPEG だけを中に入れる。
    json::Value imageList = json::Value::MakeArray(), textures = json::Value::MakeArray();
    std::vector<int> textureOf(mesh.images.size(), -1);
    for (size_t i = 0; i < mesh.images.size(); ++i) {
        std::optional<std::vector<uint8_t>> bytes;
        if (!mesh.images[i].bytes.empty()) bytes = mesh.images[i].bytes;
        else if (images) bytes = images(mesh.images[i]);
        const char* mime = bytes ? MimeOf(*bytes) : nullptr;
        if (!mime) continue;
        json::Value img = json::Value::MakeObject();
        img.Set("bufferView", w.View(std::string(bytes->begin(), bytes->end()), 0));
        img.Set("mimeType", mime);
        if (!mesh.images[i].name.empty()) img.Set("name", mesh.images[i].name);
        imageList.Push(std::move(img));
        json::Value tex = json::Value::MakeObject();
        tex.Set("source", static_cast<int64_t>(imageList.Size() - 1));
        textures.Push(std::move(tex));
        textureOf[i] = static_cast<int>(textures.Size()) - 1;
    }
    auto texRef = [&](int image) -> json::Value {
        if (image < 0 || static_cast<size_t>(image) >= textureOf.size() || textureOf[static_cast<size_t>(image)] < 0) return {};
        json::Value t = json::Value::MakeObject();
        t.Set("index", textureOf[static_cast<size_t>(image)]);
        return t;
    };

    json::Value materials = json::Value::MakeArray();
    for (const space3d::MeshMaterial& m : mesh.materials) {
        json::Value mat = json::Value::MakeObject();
        if (!m.name.empty()) mat.Set("name", m.name);
        json::Value pbr = json::Value::MakeObject();
        pbr.Set("baseColorFactor", Floats({m.baseColor.r, m.baseColor.g, m.baseColor.b, m.baseColor.a}));
        pbr.Set("metallicFactor", static_cast<double>(m.metallic));
        pbr.Set("roughnessFactor", static_cast<double>(m.roughness));
        if (json::Value t = texRef(m.image); !t.IsNull()) pbr.Set("baseColorTexture", std::move(t));
        if (json::Value t = texRef(m.metallicRoughnessImage); !t.IsNull()) pbr.Set("metallicRoughnessTexture", std::move(t));
        mat.Set("pbrMetallicRoughness", std::move(pbr));
        if (json::Value t = texRef(m.normalImage); !t.IsNull()) {
            t.Set("scale", static_cast<double>(m.normalScale));
            mat.Set("normalTexture", std::move(t));
        }
        if (m.emissive.r != 0 || m.emissive.g != 0 || m.emissive.b != 0) mat.Set("emissiveFactor", Floats({m.emissive.r, m.emissive.g, m.emissive.b}));
        if (json::Value t = texRef(m.emissiveImage); !t.IsNull()) mat.Set("emissiveTexture", std::move(t));
        if (m.alpha == space3d::AlphaMode::Mask) {
            mat.Set("alphaMode", "MASK");
            mat.Set("alphaCutoff", static_cast<double>(m.alphaCutoff));
        } else if (m.alpha == space3d::AlphaMode::Blend) {
            mat.Set("alphaMode", "BLEND");
        }
        materials.Push(std::move(mat));
    }

    // パーツごとのプリミティブ (三角形の向きを戻す: 左右を反転したので)。
    json::Value primitives = json::Value::MakeArray();
    for (const space3d::MeshPart& part : mesh.parts) {
        std::string idx;
        const uint32_t end = std::min<uint32_t>(part.firstIndex + part.indexCount, static_cast<uint32_t>(mesh.indices.size()));
        for (uint32_t i = part.firstIndex; i + 2 < end; i += 3) {
            PutRaw(idx, mesh.indices[i]), PutRaw(idx, mesh.indices[i + 2]), PutRaw(idx, mesh.indices[i + 1]);
        }
        if (idx.empty()) continue;
        json::Value prim = json::Value::MakeObject();
        json::Value attrs = json::Value::MakeObject();
        attrs.Set("POSITION", posAcc);
        attrs.Set("NORMAL", normAcc);
        attrs.Set("TEXCOORD_0", uvAcc);
        prim.Set("attributes", std::move(attrs));
        prim.Set("indices", w.Accessor(w.View(idx, kElementArrayBuffer), kUInt, idx.size() / 4, "SCALAR"));
        if (part.material >= 0 && static_cast<size_t>(part.material) < mesh.materials.size()) prim.Set("material", part.material);
        primitives.Push(std::move(prim));
    }

    json::Value doc = json::Value::MakeObject();
    json::Value asset = json::Value::MakeObject();
    asset.Set("version", "2.0");
    asset.Set("generator", "RM Engine");
    doc.Set("asset", std::move(asset));
    doc.Set("scene", 0);
    json::Value scene = json::Value::MakeObject();
    json::Value sceneNodes = json::Value::MakeArray();
    sceneNodes.Push(0);
    scene.Set("nodes", std::move(sceneNodes));
    json::Value scenes = json::Value::MakeArray();
    scenes.Push(std::move(scene));
    doc.Set("scenes", std::move(scenes));
    json::Value node = json::Value::MakeObject();
    node.Set("mesh", 0);
    json::Value nodes = json::Value::MakeArray();
    nodes.Push(std::move(node));
    doc.Set("nodes", std::move(nodes));
    json::Value m = json::Value::MakeObject();
    m.Set("primitives", std::move(primitives));
    json::Value meshes = json::Value::MakeArray();
    meshes.Push(std::move(m));
    doc.Set("meshes", std::move(meshes));
    if (materials.Size() > 0) doc.Set("materials", std::move(materials));
    if (textures.Size() > 0) {
        doc.Set("textures", std::move(textures));
        doc.Set("images", std::move(imageList));
    }
    doc.Set("accessors", std::move(w.accessors));
    doc.Set("bufferViews", std::move(w.views));
    Align4(w.bin, '\0');
    json::Value buffer = json::Value::MakeObject();
    buffer.Set("byteLength", static_cast<int64_t>(w.bin.size()));
    json::Value buffers = json::Value::MakeArray();
    buffers.Push(std::move(buffer));
    doc.Set("buffers", std::move(buffers));

    std::string text = json::Write(doc, false);
    Align4(text, ' ');
    std::string out;
    PutU32(out, 0x46546C67);  // "glTF"
    PutU32(out, 2);
    PutU32(out, static_cast<uint32_t>(12 + 8 + text.size() + 8 + w.bin.size()));
    PutU32(out, static_cast<uint32_t>(text.size()));
    PutU32(out, 0x4E4F534A);  // "JSON"
    out += text;
    PutU32(out, static_cast<uint32_t>(w.bin.size()));
    PutU32(out, 0x004E4942);  // "BIN\0"
    out += w.bin;
    return out;
}

}  // namespace rm::mesh_edit
