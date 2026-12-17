#include "rm_engine/space3d/runtime/Mesh.h"

#include "base/Base64.h"
#include "base/Json.h"
#include "rm_engine/space3d/runtime/Fbx.h"
#include "rm_engine/space3d/runtime/MeshLod.h"
#include "rm_engine/space3d/runtime/View.h"
#include "rm_engine/space3d/runtime/Vrm.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstring>
#include <format>
#include <unordered_map>

namespace rm::space3d {

namespace {

// 1 つのアクセサー / ファイルの頂点やインデックスがこれより多いと、壊れたファイルとみなす
// (データの無いアクセサーは好きな個数を要求できてしまい、止めないとメモリを埋めてしまう)。
constexpr size_t kMaxCount = 50'000'000;
constexpr int kMaxNodeDepth = 256;

bool Fail(std::string* error, std::string message) {
    if (error) *error = std::move(message);
    return false;
}

char Lower(char ch) { return ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch - 'A' + 'a') : ch; }

bool SameIgnoringCase(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (Lower(a[i]) != Lower(b[i])) return false;
    }
    return true;
}

// --- glTF -------------------------------------------------------------------------------------

constexpr uint32_t kGlbMagic = 0x46546C67;  // "glTF"
constexpr uint32_t kChunkJson = 0x4E4F534A;  // "JSON"
constexpr uint32_t kChunkBin = 0x004E4942;   // "BIN\0"

uint32_t ReadU32(const uint8_t* p) {
    uint32_t v;
    std::memcpy(&v, p, 4);
    return v;  // リトルエンディアン。x64 / ARM64 の Windows と同じ
}

int ComponentSize(int64_t componentType) {
    switch (componentType) {
        case 5120: case 5121: return 1;  // byte、unsigned byte
        case 5122: case 5123: return 2;  // short、unsigned short
        case 5125: case 5126: return 4;  // unsigned int、float
        default: return 0;
    }
}

int ComponentCount(std::string_view type) {
    if (type == "SCALAR") return 1;
    if (type == "VEC2") return 2;
    if (type == "VEC3") return 3;
    if (type == "VEC4") return 4;
    if (type == "MAT4") return 16;  // スキンの逆バインド行列 (列の順)
    return 0;  // ほかの行列: ここで読むものには使わない
}

// 1 つのアクセサーの数がある場所 (base が null: すべて 0。バッファービューの無いアクセサー)。
struct Accessor {
    const uint8_t* base = nullptr;
    size_t stride = 0;
    size_t count = 0;
    int components = 0;
    int64_t componentType = 5126;
    bool normalized = false;

    float Float(size_t i, int c) const {
        if (!base) return 0.f;
        const uint8_t* p = base + i * stride + static_cast<size_t>(c) * ComponentSize(componentType);
        switch (componentType) {
            case 5126: { float v; std::memcpy(&v, p, 4); return v; }
            case 5120: { int8_t v; std::memcpy(&v, p, 1); return normalized ? std::max(v / 127.f, -1.f) : v; }
            case 5121: { uint8_t v = *p; return normalized ? v / 255.f : v; }
            case 5122: { int16_t v; std::memcpy(&v, p, 2); return normalized ? std::max(v / 32767.f, -1.f) : v; }
            case 5123: { uint16_t v; std::memcpy(&v, p, 2); return normalized ? v / 65535.f : v; }
            case 5125: { uint32_t v; std::memcpy(&v, p, 4); return static_cast<float>(v); }
            default: return 0.f;
        }
    }
    uint32_t Index(size_t i) const {
        if (!base) return 0;
        const uint8_t* p = base + i * stride;
        switch (componentType) {
            case 5121: return *p;
            case 5123: { uint16_t v; std::memcpy(&v, p, 2); return v; }
            case 5125: { uint32_t v; std::memcpy(&v, p, 4); return v; }
            default: return 0;
        }
    }
};

Mat4 FromQuaternion(float x, float y, float z, float w) {
    const float len = std::sqrt(x * x + y * y + z * z + w * w);
    if (len > 0) x /= len, y /= len, z /= len, w /= len;
    Mat4 r;
    r.m[0][0] = 1 - 2 * (y * y + z * z), r.m[0][1] = 2 * (x * y + z * w), r.m[0][2] = 2 * (x * z - y * w);
    r.m[1][0] = 2 * (x * y - z * w), r.m[1][1] = 1 - 2 * (x * x + z * z), r.m[1][2] = 2 * (y * z + x * w);
    r.m[2][0] = 2 * (x * z + y * w), r.m[2][1] = 2 * (y * z - x * w), r.m[2][2] = 1 - 2 * (x * x + y * y);
    return r;
}

// arr[i] を数として (スカラー: その値そのもの)。無ければ def。
float Number(const json::Value& arr, size_t i, float def, bool scalar = false) {
    if (scalar) return arr.IsNumber() ? static_cast<float>(arr.AsDouble()) : def;
    return arr.IsArray() && i < arr.Size() && arr.At(i).IsNumber() ? static_cast<float>(arr.At(i).AsDouble()) : def;
}

float Unit(float v) { return std::clamp(v, 0.f, 1.f); }

// ノードの親の空間での行列 (matrix、または T * R * S)。
Mat4 NodeLocal(const json::Value& n) {
    Mat4 local;
    if (const json::Value* m = n.Find("matrix"); m && m->Size() == 16) {
        for (int c = 0; c < 4; ++c) {
            for (int r = 0; r < 4; ++r) local.m[c][r] = Number(*m, static_cast<size_t>(c * 4 + r), c == r ? 1.f : 0.f);
        }
    } else {
        const json::Value& t = n.Get("translation");
        const json::Value& q = n.Get("rotation");
        const json::Value& s = n.Get("scale");
        Mat4 tm, sm;
        tm.m[3][0] = Number(t, 0, 0), tm.m[3][1] = Number(t, 1, 0), tm.m[3][2] = Number(t, 2, 0);
        sm.m[0][0] = Number(s, 0, 1), sm.m[1][1] = Number(s, 1, 1), sm.m[2][2] = Number(s, 2, 1);
        local = tm * FromQuaternion(Number(q, 0, 0), Number(q, 1, 0), Number(q, 2, 0), Number(q, 3, 1)) * sm;
    }
    return local;
}

// ノードの位置・回転・大きさ (matrix で書いてあれば、それを分ける)。
BoneTRS NodeTRS(const json::Value& n) {
    if (const json::Value* m = n.Find("matrix"); m && m->Size() == 16) return DecomposeTRS(NodeLocal(n));
    const json::Value& t = n.Get("translation");
    const json::Value& q = n.Get("rotation");
    const json::Value& s = n.Get("scale");
    BoneTRS p;
    p.t = {Number(t, 0, 0), Number(t, 1, 0), Number(t, 2, 0)};
    p.r = QuatNormalize({Number(q, 0, 0), Number(q, 1, 0), Number(q, 2, 0), Number(q, 3, 1)});
    p.s = {Number(s, 0, 1), Number(s, 1, 1), Number(s, 2, 1)};
    return p;
}

bool IsIdentity(const Mat4& m) {
    const Mat4 one;
    for (int c = 0; c < 4; ++c) {
        for (int r = 0; r < 4; ++r) {
            if (m.m[c][r] != one.m[c][r]) return false;
        }
    }
    return true;
}

// 球面線形補間 (近い方の回り方: q と -q は同じ回転なので、内積が負なら片方を裏返す)。
Quat Slerp(Quat a, Quat b, float s) {
    float d = QuatDot(a, b);
    if (d < 0) b = {-b.x, -b.y, -b.z, -b.w}, d = -d;
    float wa = 1 - s, wb = s;
    if (d < 0.9995f) {  // ほとんど同じ向きなら線形 (sin がほぼ 0 で割れない)
        const float theta = std::acos(std::min(d, 1.f));
        const float sn = std::sin(theta);
        wa = std::sin((1 - s) * theta) / sn;
        wb = std::sin(s * theta) / sn;
    }
    return QuatNormalize({a.x * wa + b.x * wb, a.y * wa + b.y * wb, a.z * wa + b.z * wb, a.w * wa + b.w * wb});
}

// glTF のアニメーションのサンプラー 1 つ: キーの時刻と値。
enum class Interp : uint8_t { Linear, Step, Cubic };
struct Curve {
    std::vector<float> times;
    std::vector<float> values;  // キーごとに comps 個 (CUBICSPLINE: 入りの接線・値・出の接線 の 3 組ずつ)
    int comps = 0;              // 0: まだ読んでいない
    Interp interp = Interp::Linear;
    bool quat = false;          // 回転 (球面線形補間・長さを 1 に)。ブレンドシェイプの重みが 4 つでも回転ではない

    const float* Key(size_t k, int which) const {  // which: 0 入りの接線、1 値、2 出の接線
        return interp == Interp::Cubic ? &values[(k * 3 + static_cast<size_t>(which)) * static_cast<size_t>(comps)]
                                       : &values[k * static_cast<size_t>(comps)];
    }
    // 時刻 `t` の値を out (comps 個) に。最初のキーより前は最初の値、最後より後は最後の値。
    void Sample(float t, float* out) const {
        const size_t n = times.size();
        const size_t c = static_cast<size_t>(comps);
        auto copy = [&](const float* v) { std::copy(v, v + c, out); };
        if (n == 1 || t <= times[0]) {
            copy(Key(0, 1));
        } else if (t >= times[n - 1]) {
            copy(Key(n - 1, 1));
        } else {
            const size_t k = static_cast<size_t>(std::upper_bound(times.begin(), times.end(), t) - times.begin()) - 1;
            const float td = times[k + 1] - times[k];
            const float s = td > 0 ? (t - times[k]) / td : 0.f;
            const float* a = Key(k, 1);
            const float* b = Key(k + 1, 1);
            if (interp == Interp::Step) {
                copy(a);
            } else if (interp == Interp::Linear) {
                if (quat) {  // 回転
                    const Quat q = Slerp({a[0], a[1], a[2], a[3]}, {b[0], b[1], b[2], b[3]}, s);
                    out[0] = q.x, out[1] = q.y, out[2] = q.z, out[3] = q.w;
                } else {
                    for (size_t i = 0; i < c; ++i) out[i] = a[i] + (b[i] - a[i]) * s;
                }
            } else {
                // エルミート曲線 (glTF の付録 C): 接線は 1 秒あたりなので、キーの間の長さを掛ける。
                const float s2 = s * s, s3 = s2 * s;
                const float h00 = 2 * s3 - 3 * s2 + 1, h10 = s3 - 2 * s2 + s, h01 = -2 * s3 + 3 * s2, h11 = s3 - s2;
                const float* outTangent = Key(k, 2);
                const float* inTangent = Key(k + 1, 0);
                for (size_t i = 0; i < c; ++i) out[i] = h00 * a[i] + h10 * td * outTangent[i] + h01 * b[i] + h11 * td * inTangent[i];
            }
        }
        if (quat) {
            const Quat q = QuatNormalize({out[0], out[1], out[2], out[3]});
            out[0] = q.x, out[1] = q.y, out[2] = q.z, out[3] = q.w;
        }
    }
};

// 列の値が全部同じなら 1 つにする (ずっと同じ値: BoneTrack の決まり)。
template <class T, class Same>
void Squash(std::vector<T>& v, Same same) {
    for (size_t i = 1; i < v.size(); ++i) {
        if (!same(v[0], v[i])) return;
    }
    if (v.size() > 1) v.resize(1);
}
bool Close(float a, float b) { return std::fabs(a - b) <= 1e-6f; }
bool CloseV(Vec3 a, Vec3 b) { return Close(a.x, b.x) && Close(a.y, b.y) && Close(a.z, b.z); }
bool CloseQ(Quat a, Quat b) { return Close(a.x, b.x) && Close(a.y, b.y) && Close(a.z, b.z) && Close(a.w, b.w); }

class GltfReader {
public:
    GltfReader(const json::Value& doc, std::span<const uint8_t> glbBin, const ReadRelated& read, std::string* error, ReadBudget& budget)
        : doc_(doc), glbBin_(glbBin), read_(read), error_(error), budget_(budget) {}

    std::optional<MeshData> Read() {
        const json::Value& asset = doc_.Get("asset");
        const std::string& version = asset.Get("version").AsString();
        if (!version.empty() && version[0] != '2') {
            Fail(error_, std::format("glTF {} には対応していません (2.0 だけ読めます)", version));
            return std::nullopt;
        }
        if (!LoadBuffers() || !LoadMaterials() || !LoadSkeleton()) return std::nullopt;

        const json::Value& scenes = doc_.Get("scenes");
        const json::Value& nodes = doc_.Get("nodes");
        if (scenes.IsArray() && scenes.Size() > 0) {
            const int64_t which = doc_.Get("scene").AsInt(0);
            if (which < 0 || static_cast<size_t>(which) >= scenes.Size()) {
                Fail(error_, std::format("シーン {} がありません", which));
                return std::nullopt;
            }
            for (const json::Value& n : scenes.At(static_cast<size_t>(which)).Get("nodes").Items()) {
                if (!Node(n.AsInt(-1), Mat4{}, 0, -1)) return std::nullopt;
            }
        } else if (nodes.IsArray() && nodes.Size() > 0) {
            // シーンが無い: 誰の子でもないノードすべて。
            std::vector<bool> child(nodes.Size(), false);
            for (const json::Value& n : nodes.Items()) {
                for (const json::Value& c : n.Get("children").Items()) {
                    const int64_t k = c.AsInt(-1);
                    if (k >= 0 && static_cast<size_t>(k) < child.size()) child[static_cast<size_t>(k)] = true;
                }
            }
            for (size_t i = 0; i < nodes.Size(); ++i) {
                if (!child[i] && !Node(static_cast<int64_t>(i), Mat4{}, 0, -1)) return std::nullopt;
            }
        } else {
            // ノードすらない: メッシュをそのまま。
            for (size_t i = 0; i < doc_.Get("meshes").Size(); ++i) {
                if (!Mesh(static_cast<int64_t>(i), Mat4{}, -1, -1)) return std::nullopt;
            }
        }
        if (out_.indices.empty()) {
            Fail(error_, skipped_ > 0 ? "三角形の面がありません (点や線だけのモデルは描けません)" : "メッシュがありません");
            return std::nullopt;
        }
        ComputeBounds(out_);
        SortByMaterial(out_, triangleMaterial_, triangleLod_);
        ReadExpressions();  // (VRM の表情: 形を足した形。並べる前に)
        for (MorphTarget& m : out_.morphs) SortMorph(m, out_.vertices.size());  // (同名の形をまとめた形)
        if (skinned_) {
            if (!LoadClips()) return std::nullopt;
            ReadSprings();
            if (dropped_ > 0) out_.warnings.push_back(std::format("頂点 {} 個に 5 本以上の骨が付いています (重い 4 本だけで動かします)", dropped_));
            std::vector<Vec3> positions(out_.vertices.size());
            for (size_t i = 0; i < positions.size(); ++i) positions[i] = out_.vertices[i].position;
            ComputeBoneBounds(skin_, positions);
            out_.skin = std::move(skin_);
        }
        return std::move(out_);
    }

private:
    // --- 骨 (skins) ---------------------------------------------------------------------------
    // 骨の木はモデルに 1 つ: すべてのスキンの joints を合わせたもの。骨の親は、骨でもある一番近い祖先の
    // ノード。骨と骨 (や根) の間に骨でないノード (Blender の「アーマチュア」など) があれば、その行列を
    // 子の骨の休みの姿勢とクリップに掛けておく (骨の行列 = glTF のノードのワールド行列になる)。
    bool LoadSkeleton() {
        const json::Value& skins = doc_.Get("skins");
        if (!skins.IsArray() || skins.Size() == 0) return true;
        const json::Value& nodes = doc_.Get("nodes");
        const size_t count = nodes.Size();
        if (!budget_.Take(0, uint64_t{count} * sizeof(int) * 2, error_)) return false;
        // ノードの親 (glTF のノードは親を 1 つだけ持つ。2 つ目は無視する)。
        parentOfNode_.assign(count, -1);
        for (size_t i = 0; i < count; ++i) {
            for (const json::Value& c : nodes.At(i).Get("children").Items()) {
                if (!budget_.Step(error_)) return false;
                const int64_t k = c.AsInt(-1);
                if (k >= 0 && static_cast<size_t>(k) < count && static_cast<size_t>(k) != i && parentOfNode_[static_cast<size_t>(k)] < 0) {
                    parentOfNode_[static_cast<size_t>(k)] = static_cast<int>(i);
                }
            }
        }
        // 骨になるノード (すべてのスキンの joints を、最初に出た順に)。
        std::vector<bool> joint(count, false);
        std::vector<int> jointNodes;
        for (size_t s = 0; s < skins.Size(); ++s) {
            const json::Value& joints = skins.At(s).Get("joints");
            if (!joints.IsArray() || joints.Size() == 0) return Fail(error_, std::format("スキン {} に骨 (joints) がありません", s));
            for (const json::Value& j : joints.Items()) {
                const int64_t k = j.AsInt(-1);
                if (k < 0 || static_cast<size_t>(k) >= count) return Fail(error_, std::format("スキン {} の骨のノード {} がありません", s, k));
                if (!joint[static_cast<size_t>(k)]) {
                    joint[static_cast<size_t>(k)] = true;
                    jointNodes.push_back(static_cast<int>(k));
                }
            }
        }
        if (jointNodes.size() > kMaxBones) {
            return Fail(error_, std::format("骨が {} 本あるので読めません (1 つのモデルで {} 本まで)", jointNodes.size(), kMaxBones));
        }
        if (!budget_.Take(0, uint64_t{jointNodes.size()} * (sizeof(Bone) + 64 + sizeof(Mat4) * 3 + sizeof(BoneTRS)), error_)) return false;
        // 骨ごとに、骨でもある一番近い祖先 (-1: 根)。親が輪になっていれば止める。
        std::vector<int> jointParent(count, -1);
        for (const int n : jointNodes) {
            int p = parentOfNode_[static_cast<size_t>(n)];
            for (int depth = 0; p >= 0 && !joint[static_cast<size_t>(p)]; ++depth) {
                if (depth > kMaxNodeDepth) return Fail(error_, "ノードの親子が深すぎるか、輪になっています");
                p = parentOfNode_[static_cast<size_t>(p)];
            }
            jointParent[static_cast<size_t>(n)] = p;
        }
        // 親が先に並ぶように (ファイルの順を保ち、まだ無い親をその前に入れる)。
        boneOfNode_.assign(count, -1);
        Skeleton& sk = skin_.skeleton;
        for (const int n : jointNodes) {
            std::vector<int> chain;  // n とまだ入っていない祖先の骨 (子から親へ)
            for (int k = n; k >= 0 && boneOfNode_[static_cast<size_t>(k)] < 0; k = jointParent[static_cast<size_t>(k)]) {
                if (chain.size() > static_cast<size_t>(kMaxNodeDepth)) return Fail(error_, "ノードの親子が深すぎるか、輪になっています");
                chain.push_back(k);
            }
            for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
                const int node = *it;
                const json::Value& nd = nodes.At(static_cast<size_t>(node));
                const int parentBone = jointParent[static_cast<size_t>(node)] >= 0 ? boneOfNode_[static_cast<size_t>(jointParent[static_cast<size_t>(node)])] : -1;
                // 親の骨 (無ければ根) とこの骨の間の、骨でないノードの行列。
                Mat4 between;
                for (int k = parentOfNode_[static_cast<size_t>(node)]; k >= 0 && k != jointParent[static_cast<size_t>(node)];
                     k = parentOfNode_[static_cast<size_t>(k)]) {
                    between = NodeLocal(nodes.At(static_cast<size_t>(k))) * between;
                }
                Bone b;
                b.name = nd.Get("name").AsString();
                if (b.name.empty()) b.name = std::format("骨 {}", sk.bones.size());
                b.parent = parentBone;
                const BoneTRS own = NodeTRS(nd);
                b.rest = IsIdentity(between) ? own : DecomposeTRS(between * TRSMatrix(own));
                boneOfNode_[static_cast<size_t>(node)] = static_cast<int>(sk.bones.size());
                nodeRest_.push_back(own);
                between_.push_back(between);
                restModel_.push_back(parentBone >= 0 ? restModel_[static_cast<size_t>(parentBone)] * TRSMatrix(b.rest) : TRSMatrix(b.rest));
                sk.bones.push_back(std::move(b));
            }
        }
        // 逆バインド行列 (無ければ単位行列: glTF の決まり)。2 つのスキンが同じ骨に違う行列を書いていれば最初のもの。
        skin_.inverseBind.assign(sk.bones.size(), Mat4{});
        std::vector<bool> bound(sk.bones.size(), false);
        size_t differ = 0;
        skinBones_.resize(skins.Size());
        for (size_t s = 0; s < skins.Size(); ++s) {
            const json::Value& skin = skins.At(s);
            const json::Value& joints = skin.Get("joints");
            Accessor ibm;
            if (const json::Value* a = skin.Find("inverseBindMatrices")) {
                if (!Open(a->AsInt(-1), 16, ibm)) return false;
                if (ibm.components != 16 || ibm.componentType != 5126 || ibm.count < joints.Size()) {
                    return Fail(error_, std::format("スキン {} の逆バインド行列 (inverseBindMatrices) が正しくありません", s));
                }
            }
            for (size_t j = 0; j < joints.Size(); ++j) {
                const int bone = boneOfNode_[static_cast<size_t>(joints.At(j).AsInt(-1))];
                skinBones_[s].push_back(bone);
                Mat4 m;
                if (ibm.count > 0) {
                    for (int c = 0; c < 4; ++c) {
                        for (int r = 0; r < 4; ++r) m.m[c][r] = ibm.Float(j, c * 4 + r);
                    }
                }
                Mat4& have = skin_.inverseBind[static_cast<size_t>(bone)];
                if (!bound[static_cast<size_t>(bone)]) {
                    have = m;
                    bound[static_cast<size_t>(bone)] = true;
                    continue;
                }
                bool same = true;
                for (int c = 0; c < 4; ++c) {
                    for (int r = 0; r < 4; ++r) same = same && std::fabs(have.m[c][r] - m.m[c][r]) <= 1e-4f * std::max(1.f, std::fabs(m.m[c][r]));
                }
                if (!same) ++differ;
            }
        }
        if (differ > 0) {
            out_.warnings.push_back(std::format("{} 本の骨で、スキンによってバインドの姿勢が違います (最初のスキンのものを使います)", differ));
        }
        skinned_ = true;
        return true;
    }

    // スキンの無いメッシュで、どの骨の下にも無いものを付ける、動かない骨 (要るときに 1 本だけ作る)。-1: 骨が多すぎる。
    int StaticBone() {
        if (staticBone_ >= 0) return staticBone_;
        Skeleton& sk = skin_.skeleton;
        if (sk.bones.size() >= kMaxBones) {
            Fail(error_, std::format("骨が {} 本を超えるので読めません", kMaxBones));
            return -1;
        }
        Bone b;
        b.name = std::string(kStaticBoneName);
        staticBone_ = static_cast<int>(sk.bones.size());
        sk.bones.push_back(std::move(b));
        skin_.inverseBind.push_back(Mat4{});
        nodeRest_.push_back({});
        between_.push_back(Mat4{});
        restModel_.push_back(Mat4{});
        return staticBone_;
    }

    // スキンのあるプリミティブの頂点ごとの骨とウェイト (JOINTS_n / WEIGHTS_n。n = 0, 1, ...)。
    bool SkinOf(const json::Value& attrs, size_t count, int64_t skin, std::vector<SkinVertex>& out) {
        if (skin < 0 || static_cast<size_t>(skin) >= skinBones_.size()) return Fail(error_, std::format("スキン {} がありません", skin));
        const std::vector<int>& bones = skinBones_[static_cast<size_t>(skin)];
        std::vector<std::pair<Accessor, Accessor>> sets;
        for (int k = 0; k < 8; ++k) {
            const json::Value* j = attrs.Find(std::format("JOINTS_{}", k));
            const json::Value* w = attrs.Find(std::format("WEIGHTS_{}", k));
            if (!j || !w) break;
            Accessor ja, wa;
            if (!Open(j->AsInt(-1), 4, ja) || !Open(w->AsInt(-1), 4, wa)) return false;
            if ((ja.componentType != 5121 && ja.componentType != 5123) || ja.normalized) {
                return Fail(error_, std::format("骨の番号 (JOINTS_{}) の型が正しくありません (unsigned byte か unsigned short)", k));
            }
            if (wa.componentType != 5126 && !((wa.componentType == 5121 || wa.componentType == 5123) && wa.normalized)) {
                return Fail(error_, std::format("ウェイト (WEIGHTS_{}) の型が正しくありません (float か、正規化した unsigned byte / short)", k));
            }
            if (ja.count < count || wa.count < count) return Fail(error_, std::format("骨の番号かウェイト (JOINTS_{} / WEIGHTS_{}) の数が頂点より少なすぎます", k, k));
            sets.push_back({ja, wa});
        }
        if (!budget_.Take(0, uint64_t{count} * sizeof(SkinVertex), error_)) return false;
        out.resize(count);
        const uint32_t fallback = static_cast<uint32_t>(bones[0]);
        std::vector<std::pair<uint32_t, float>> influences;
        for (size_t i = 0; i < count; ++i) {
            influences.clear();
            for (const auto& [ja, wa] : sets) {
                for (int c = 0; c < 4; ++c) {
                    const float weight = wa.Float(i, c);
                    if (!(weight > 0.f)) continue;
                    const uint32_t j = static_cast<uint32_t>(ja.Float(i, c));  // (正規化しない整数: そのままの数)
                    if (j >= bones.size()) return Fail(error_, std::format("骨の番号 {} がスキンの骨の数 ({}) を超えています", j, bones.size()));
                    influences.push_back({static_cast<uint32_t>(bones[j]), weight});
                }
            }
            bool dropped = false;
            out[i] = PackInfluences(influences, fallback, &dropped);
            if (dropped) ++dropped_;
        }
        return true;
    }
    bool LoadBuffers() {
        const json::Value& buffers = doc_.Get("buffers");
        for (size_t i = 0; i < buffers.Size(); ++i) {
            const json::Value& b = buffers.At(i);
            const size_t length = static_cast<size_t>(std::max<int64_t>(b.Get("byteLength").AsInt(0), 0));
            const json::Value* uri = b.Find("uri");
            std::vector<uint8_t> data;
            if (!uri) {
                if (i != 0 || glbBin_.empty()) return Fail(error_, std::format("バッファー {} の中身がありません", i));
                data.assign(glbBin_.begin(), glbBin_.end());
            } else {
                const std::string& u = uri->AsString();
                if (u.starts_with("data:")) {
                    const size_t comma = u.find(',');
                    if (comma == std::string::npos || u.substr(0, comma).find(";base64") == std::string::npos) {
                        return Fail(error_, std::format("バッファー {} の data: URI が base64 ではありません", i));
                    }
                    auto decoded = DecodeBase64(std::string_view(u).substr(comma + 1));
                    if (!decoded) return Fail(error_, std::format("バッファー {} の base64 が壊れています", i));
                    data = std::move(*decoded);
                } else {
                    const std::string name = DecodePercent(u);
                    auto file = read_ ? read_(name) : std::nullopt;
                    if (!file) return Fail(error_, std::format("バッファーのファイル「{}」を読めませんでした", name));
                    data = std::move(*file);
                }
            }
            if (data.size() < length) {
                return Fail(error_, std::format("バッファー {} が短すぎます ({} バイトのはずが {} バイト)", i, length, data.size()));
            }
            if (!budget_.Take(0, data.size(), error_)) return false;
            buffers_.push_back(std::move(data));
        }
        return true;
    }

    // 各マテリアルの色と絵 (pbrMetallicRoughness: baseColorFactor x baseColorTexture)。
    bool LoadMaterials() {
        const json::Value& materials = doc_.Get("materials");
        for (size_t i = 0; i < materials.Size(); ++i) {
            const json::Value& m = materials.At(i);
            MeshMaterial mat;
            mat.name = m.Get("name").AsString();
            if (mat.name.empty()) mat.name = std::format("材質 {}", i);
            const json::Value& pbr = m.Get("pbrMetallicRoughness");
            const json::Value& f = pbr.Get("baseColorFactor");
            // glTF の書き方のままリニアの光 (レンダラーはリニアの光で動く)。
            mat.baseColor = {Unit(Number(f, 0, 1)), Unit(Number(f, 1, 1)), Unit(Number(f, 2, 1)), Unit(Number(f, 3, 1))};
            // glTF の既定値: 粗い金属 (ほとんどのファイルは両方を書く)。
            mat.metallic = Unit(Number(pbr.Get("metallicFactor"), 0, 1.f, true));
            mat.roughness = Unit(Number(pbr.Get("roughnessFactor"), 0, 1.f, true));
            const json::Value& e = m.Get("emissiveFactor");
            // KHR_materials_emissive_strength: 1 より明るい。
            const float strength = std::max(0.f, Number(m.Get("extensions").Get("KHR_materials_emissive_strength").Get("emissiveStrength"), 0, 1.f, true));
            mat.emissive = {std::max(0.f, Number(e, 0, 0)) * strength, std::max(0.f, Number(e, 1, 0)) * strength,
                            std::max(0.f, Number(e, 2, 0)) * strength, 1};
            const std::string& mode = m.Get("alphaMode").AsString();
            mat.alpha = mode == "MASK" ? AlphaMode::Mask : mode == "BLEND" ? AlphaMode::Blend : AlphaMode::Opaque;
            if (const json::Value* cut = m.Find("alphaCutoff"); cut && cut->IsNumber()) mat.alphaCutoff = static_cast<float>(cut->AsDouble());
            if (!TextureImage(pbr.Find("baseColorTexture"), mat.image) || !TextureImage(pbr.Find("metallicRoughnessTexture"), mat.metallicRoughnessImage) ||
                !TextureImage(m.Find("normalTexture"), mat.normalImage) || !TextureImage(m.Find("emissiveTexture"), mat.emissiveImage)) {
                return false;
            }
            if (const json::Value* n = m.Find("normalTexture")) mat.normalScale = Number(n->Get("scale"), 0, 1.f, true);
            // VRM 1.0 の MToon -> アニメ塗り (Vrm.h)。
            if (const json::Value* mt = m.Get("extensions").Find("VRMC_materials_mtoon"); mt && mt->IsObject()) mat.toon = ToonOver(ToonFromMtoon1(*mt), mat.baseColor);
            out_.materials.push_back(std::move(mat));
        }
        // VRM 0.x の MToon: extensions.VRM.materialProperties (マテリアルの名前で。無ければ同じ番号)。
        const json::Value& props = doc_.Get("extensions").Get("VRM").Get("materialProperties");
        for (size_t i = 0; i < props.Size(); ++i) {
            const json::Value& p = props.At(i);
            const std::string& name = p.Get("name").AsString();
            auto it = std::find_if(out_.materials.begin(), out_.materials.end(), [&](const MeshMaterial& m) { return !name.empty() && m.name == name; });
            if (it == out_.materials.end() && i < out_.materials.size()) it = out_.materials.begin() + static_cast<std::ptrdiff_t>(i);
            if (it == out_.materials.end() || it->toon.on) continue;
            if (const ToonLook t = ToonFromMtoon0(p); t.on) it->toon = ToonOver(t, it->baseColor);
        }
        return true;
    }

    // MToon の影の色は色 (baseColorFactor) を掛けない。こちらの影の色は色に掛かる (Toon.h) ので、色で割っておく。
    static ToonLook ToonOver(ToonLook t, Color base) {
        auto div = [](float s, float b) { return b > 1e-4f ? std::min(s / b, 16.f) : s; };
        t.shade = {div(t.shade.r, base.r), div(t.shade.g, base.g), div(t.shade.b, base.b), 1};
        return t;
    }

    // --- VRM の表情 (Vrm.h): 表情ごとに、形を重みで足した形をその名前で足す -------------------------------------------
    // VRM 1.0: extensions.VRMC_vrm.expressions の preset と custom (名前はキー。morphTargetBinds の node のメッシュの index 番の
    // 形 x weight)。VRM 0.x: extensions.VRM.blendShapeMaster.blendShapeGroups (名前は presetName (unknown のときは name)。
    // binds の mesh の index 番の形 x weight / 100)。同じ名前の形がもうあれば足さない。
    void ReadExpressions() {
        struct Bind {
            int64_t mesh;
            int64_t target;
            float weight;
        };
        std::vector<std::pair<std::string, std::vector<Bind>>> expressions;
        const json::Value& ext = doc_.Get("extensions");
        const json::Value& nodes = doc_.Get("nodes");
        if (const json::Value* vrm = ext.Find("VRMC_vrm"); vrm && vrm->IsObject()) {
            for (const char* group : {"preset", "custom"}) {
                for (const auto& [name, e] : vrm->Get("expressions").Get(group).Members()) {
                    std::vector<Bind> binds;
                    for (const json::Value& b : e.Get("morphTargetBinds").Items()) {
                        const int64_t node = b.Get("node").AsInt(-1);
                        if (node < 0 || static_cast<size_t>(node) >= nodes.Size()) continue;
                        binds.push_back({nodes.At(static_cast<size_t>(node)).Get("mesh").AsInt(-1), b.Get("index").AsInt(-1),
                                         static_cast<float>(b.Get("weight").AsDouble(1.0))});
                    }
                    expressions.emplace_back(name, std::move(binds));
                }
            }
        } else if (const json::Value* v0 = ext.Find("VRM"); v0 && v0->IsObject()) {
            for (const json::Value& g : v0->Get("blendShapeMaster").Get("blendShapeGroups").Items()) {
                std::string name = g.Get("presetName").AsString();
                if (name.empty() || name == "unknown") name = g.Get("name").AsString();
                std::vector<Bind> binds;
                for (const json::Value& b : g.Get("binds").Items()) {
                    binds.push_back({b.Get("mesh").AsInt(-1), b.Get("index").AsInt(-1), static_cast<float>(b.Get("weight").AsDouble(100.0) / 100.0)});
                }
                expressions.emplace_back(std::move(name), std::move(binds));
            }
        }
        for (const auto& [name, binds] : expressions) {
            if (name.empty() || binds.empty() || FindMorph(out_.morphs, name) >= 0) continue;
            if (out_.morphs.size() >= kMaxMorphTargets) break;
            // 頂点ごとに 重み x 差 を足す (形の頂点の列は並んでいないかもしれない: 頂点の番号で集める)。
            std::unordered_map<uint32_t, std::pair<Vec3, Vec3>> sum;
            bool normals = false;
            for (const Bind& b : binds) {
                const auto found = meshMorphs_.find(b.mesh);
                if (found == meshMorphs_.end() || b.target < 0 || static_cast<size_t>(b.target) >= found->second.size()) continue;
                const int mi = found->second[static_cast<size_t>(b.target)];
                if (mi < 0) continue;
                const MorphTarget& m = out_.morphs[static_cast<size_t>(mi)];
                normals = normals || !m.normal.empty();
                for (size_t k = 0; k < m.vertices.size() && k < m.position.size(); ++k) {
                    auto& [p, n] = sum[m.vertices[k]];
                    p = p + m.position[k] * b.weight;
                    if (k < m.normal.size()) n = n + m.normal[k] * b.weight;
                }
            }
            if (sum.empty()) continue;
            MorphTarget e{name, {}, {}, {}};
            for (const auto& [v, d] : sum) {
                e.vertices.push_back(v);
                e.position.push_back(d.first);
                if (normals) e.normal.push_back(d.second);
            }
            out_.morphs.push_back(std::move(e));
            out_.morphDefaults.push_back(0.f);
        }
    }

    static constexpr int kBroken = -2;

    // マテリアルの textureInfo ({"index": texture}) -> `out` の out_.images の 1 つ (無いとき、
    // またはテクスチャに絵が無いときはそのまま)。false: 理由を知らせる。
    bool TextureImage(const json::Value* info, int& out) {
        if (!info) return true;
        const int64_t t = info->Get("index").AsInt(-1);
        const json::Value& textures = doc_.Get("textures");
        if (t < 0 || static_cast<size_t>(t) >= textures.Size()) return Fail(error_, std::format("テクスチャ {} がありません", t));
        if (const json::Value* source = textures.At(static_cast<size_t>(t)).Find("source")) {
            const int image = Image(source->AsInt(-1));
            if (image == kBroken) return false;
            out = image;
        }
        return true;
    }

    // glTF の画像 `index` を out_.images の 1 つとして (各 1 回だけ読む)。-1: 絵が無い。kBroken: 理由を知らせる。
    int Image(int64_t index) {
        const json::Value& images = doc_.Get("images");
        if (index < 0 || static_cast<size_t>(index) >= images.Size()) {
            Fail(error_, std::format("画像 {} がありません", index));
            return kBroken;
        }
        if (imageOf_.size() < images.Size()) imageOf_.resize(images.Size(), kBroken);
        int& known = imageOf_[static_cast<size_t>(index)];
        if (known != kBroken) return known;
        const json::Value& im = images.At(static_cast<size_t>(index));
        MeshImage out;
        out.name = im.Get("name").AsString();
        if (const json::Value* uri = im.Find("uri")) {
            const std::string& u = uri->AsString();
            if (u.starts_with("data:")) {
                const size_t comma = u.find(',');
                auto decoded = comma == std::string::npos || u.substr(0, comma).find(";base64") == std::string::npos
                                   ? std::nullopt
                                   : DecodeBase64(std::string_view(u).substr(comma + 1));
                if (!decoded) {
                    Fail(error_, std::format("画像 {} の data: URI が読めません (base64 ではないか、壊れています)", index));
                    return kBroken;
                }
                out.bytes = std::move(*decoded);
            } else {
                out.file = DecodePercent(u);
                if (out.name.empty()) out.name = out.file;
            }
        } else if (const json::Value* view = im.Find("bufferView")) {
            const auto bytes = View(view->AsInt(-1));
            if (!bytes) return kBroken;
            out.bytes.assign(bytes->begin(), bytes->end());
        } else {
            known = -1;  // 塗るものが無い
            return known;
        }
        if (out.name.empty()) out.name = std::format("画像 {}", index);
        known = static_cast<int>(out_.images.size());
        out_.images.push_back(std::move(out));
        return known;
    }

    // バッファービューのバイト列。バッファーの中に収まるか確かめる。
    std::optional<std::span<const uint8_t>> View(int64_t vi) {
        const json::Value& views = doc_.Get("bufferViews");
        if (vi < 0 || static_cast<size_t>(vi) >= views.Size()) {
            Fail(error_, std::format("バッファービュー {} がありません", vi));
            return std::nullopt;
        }
        const json::Value& v = views.At(static_cast<size_t>(vi));
        const int64_t bi = v.Get("buffer").AsInt(-1);
        if (bi < 0 || static_cast<size_t>(bi) >= buffers_.size()) {
            Fail(error_, std::format("バッファー {} がありません", bi));
            return std::nullopt;
        }
        const std::vector<uint8_t>& buffer = buffers_[static_cast<size_t>(bi)];
        const int64_t offset = v.Get("byteOffset").AsInt(0), length = v.Get("byteLength").AsInt(-1);
        if (offset < 0 || length < 0 || static_cast<uint64_t>(offset) + static_cast<uint64_t>(length) > buffer.size()) {
            Fail(error_, std::format("バッファービュー {} がバッファーからはみ出しています", vi));
            return std::nullopt;
        }
        return std::span<const uint8_t>(buffer.data() + offset, static_cast<size_t>(length));
    }

    // `bone`: このノードの一番近い祖先の骨 (-1: 無い。スキンのあるモデルだけ)。
    bool Node(int64_t index, const Mat4& parent, int depth, int bone) {
        // 訪れるたびに数える: ノードは、どの階層でも同じ子を 2 回名指しできる (2^深さ 回の探索)。
        if (!budget_.Step(error_)) return false;
        const json::Value& nodes = doc_.Get("nodes");
        if (index < 0 || static_cast<size_t>(index) >= nodes.Size()) return Fail(error_, std::format("ノード {} がありません", index));
        if (depth > kMaxNodeDepth) return Fail(error_, "ノードの親子が深すぎるか、輪になっています");
        const json::Value& n = nodes.At(static_cast<size_t>(index));
        const Mat4 world = parent * NodeLocal(n);
        if (skinned_ && boneOfNode_[static_cast<size_t>(index)] >= 0) bone = boneOfNode_[static_cast<size_t>(index)];
        // 自分で作った LOD: ノードの名前が _LOD1 … (その子も同じ段)。
        const int outerLod = nodeLod_;
        if (const int l = LodOfName(n.Get("name").AsString()); l > 0) nodeLod_ = l;
        if (const json::Value* mesh = n.Find("mesh")) {
            const json::Value* skin = n.Find("skin");
            if (!Mesh(mesh->AsInt(-1), world, skin ? skin->AsInt(-1) : -1, bone)) return false;
        }
        for (const json::Value& c : n.Get("children").Items()) {
            if (!Node(c.AsInt(-1), world, depth + 1, bone)) return false;
        }
        nodeLod_ = outerLod;
        return true;
    }

    // `skin`: ノードの skin (-1: 無い)。`bone`: ノードかその祖先の一番近い骨。
    bool Mesh(int64_t index, const Mat4& world, int64_t skin, int bone) {
        const json::Value& meshes = doc_.Get("meshes");
        if (index < 0 || static_cast<size_t>(index) >= meshes.Size()) return Fail(error_, std::format("メッシュ {} がありません", index));
        mesh_ = index;
        lodNow_ = nodeLod_ > 0 ? nodeLod_ : LodOfName(meshes.At(static_cast<size_t>(index)).Get("name").AsString());  // (ノードかメッシュの名前)
        for (const json::Value& prim : meshes.At(static_cast<size_t>(index)).Get("primitives").Items()) {
            if (!Primitive(prim, world, skin, bone)) return false;
        }
        return true;
    }

    // --- ブレンドシェイプ (primitives の targets。docs/ANIMATION.md 7-2-2) ------------------------------------
    // メッシュ `mesh_` の形 k の、モデルの中の形の番号 (名前の同じ形は 1 つにまとめる)。上限を超えた: -1。
    int MorphOf(size_t k) {
        auto& map = meshMorphs_[mesh_];
        if (k < map.size() && map[k] != -2) return map[k];
        if (map.size() <= k) map.resize(k + 1, -2);
        const json::Value& m = doc_.Get("meshes").At(static_cast<size_t>(mesh_));
        const json::Value& names = m.Get("extras").Get("targetNames");
        std::string name = k < names.Size() ? names.At(k).AsString() : std::string();
        if (name.empty()) name = std::format("形 {}", k);
        int at = FindMorph(out_.morphs, name);
        if (at < 0) {
            if (out_.morphs.size() >= kMaxMorphTargets) {
                if (!toldMorphs_) out_.warnings.push_back(std::format("ブレンドシェイプが多すぎます ({} より後は読みません)", kMaxMorphTargets));
                toldMorphs_ = true;
                map[k] = -1;
                return -1;
            }
            at = static_cast<int>(out_.morphs.size());
            out_.morphs.push_back({name, {}, {}, {}});
            out_.morphDefaults.push_back(Number(m.Get("weights"), k, 0.f));
        }
        map[k] = at;
        return at;
    }

    // プリミティブの形を、モデルに足した頂点 (`base` から `count` 個。置いた行列 `placed`) の差として読む。
    bool Targets(const json::Value& prim, const Mat4& placed, uint32_t base, size_t count) {
        const json::Value& targets = prim.Get("targets");
        if (!targets.IsArray() || targets.Size() == 0) return true;
        const auto inv = Inverse(placed);
        const Mat4 normalM = inv ? *inv : Mat4{};
        for (size_t k = 0; k < targets.Size(); ++k) {
            const int mi = MorphOf(k);
            if (mi < 0) continue;
            MorphTarget& m = out_.morphs[static_cast<size_t>(mi)];
            const json::Value& t = targets.At(k);
            Accessor dp, dn;
            const json::Value* pi = t.Find("POSITION");
            const json::Value* ni = t.Find("NORMAL");
            if (pi && !Open(pi->AsInt(-1), 3, dp)) return false;
            if (ni && !Open(ni->AsInt(-1), 3, dn)) return false;
            if ((pi && dp.count < count) || (ni && dn.count < count)) return Fail(error_, "ブレンドシェイプ (targets) の数が頂点より少なすぎます");
            if (!budget_.Take(0, uint64_t{count} * (sizeof(uint32_t) + 2 * sizeof(Vec3)), error_)) return false;
            // 法線の差を持つ形は、全部の頂点に法線の列を揃える (形ごとに同じ長さ)。
            const bool normals = ni != nullptr || !m.normal.empty();
            if (normals && m.normal.size() < m.vertices.size()) m.normal.resize(m.vertices.size());
            for (size_t i = 0; i < count; ++i) {
                const Vec3 d = pi ? Vec3{dp.Float(i, 0), dp.Float(i, 1), dp.Float(i, 2)} : Vec3{};
                const Vec3 e = ni ? Vec3{dn.Float(i, 0), dn.Float(i, 1), dn.Float(i, 2)} : Vec3{};
                if (d.x == 0 && d.y == 0 && d.z == 0 && e.x == 0 && e.y == 0 && e.z == 0) continue;
                if (m.vertices.size() >= kMaxMorphVertices) break;
                m.vertices.push_back(base + static_cast<uint32_t>(i));
                m.position.push_back(TransformDirection(placed, d));
                if (normals) {
                    m.normal.push_back({normalM.m[0][0] * e.x + normalM.m[0][1] * e.y + normalM.m[0][2] * e.z,
                                        normalM.m[1][0] * e.x + normalM.m[1][1] * e.y + normalM.m[1][2] * e.z,
                                        normalM.m[2][0] * e.x + normalM.m[2][1] * e.y + normalM.m[2][2] * e.z});
                }
            }
        }
        return true;
    }

    bool Primitive(const json::Value& prim, const Mat4& world, int64_t skin, int bone) {
        const int64_t mode = prim.Get("mode").AsInt(4);
        if (mode != 4 && mode != 5 && mode != 6) {
            ++skipped_;  // 点と線: 塗るものが無い
            return true;
        }
        int material = -1;
        if (const json::Value* m = prim.Find("material")) {
            const int64_t k = m->AsInt(-1);
            if (k < 0 || static_cast<size_t>(k) >= out_.materials.size()) return Fail(error_, std::format("材質 {} がありません", k));
            material = static_cast<int>(k);
        }
        const json::Value& attrs = prim.Get("attributes");
        const json::Value* posIndex = attrs.Find("POSITION");
        if (!posIndex) return Fail(error_, "頂点の位置 (POSITION) のないプリミティブがあります");
        Accessor pos;
        if (!Open(posIndex->AsInt(-1), 3, pos)) return false;
        // パーツと、モデルの中でのそのコピー (データの無いアクセサーは、個数を無料で名指しできる)。
        if (!budget_.Take(pos.count, uint64_t{pos.count} * sizeof(MeshVertex) * 2, error_)) return false;
        MeshData part;
        part.vertices.resize(pos.count);
        for (size_t i = 0; i < pos.count; ++i) part.vertices[i].position = {pos.Float(i, 0), pos.Float(i, 1), pos.Float(i, 2)};
        bool hasNormals = false;
        if (const json::Value* n = attrs.Find("NORMAL")) {
            Accessor nrm;
            if (!Open(n->AsInt(-1), 3, nrm)) return false;
            if (nrm.count < pos.count) return Fail(error_, "法線 (NORMAL) の数が頂点より少なすぎます");
            for (size_t i = 0; i < pos.count; ++i) part.vertices[i].normal = {nrm.Float(i, 0), nrm.Float(i, 1), nrm.Float(i, 2)};
            hasNormals = true;
        }
        if (const json::Value* t = attrs.Find("TEXCOORD_0")) {
            Accessor uv;
            if (!Open(t->AsInt(-1), 2, uv)) return false;
            if (uv.count < pos.count) return Fail(error_, "UV (TEXCOORD_0) の数が頂点より少なすぎます");
            for (size_t i = 0; i < pos.count; ++i) part.vertices[i].uv = {uv.Float(i, 0), uv.Float(i, 1)};
        }

        // 角を順に並べ、モードに従って三角形に切る。
        std::vector<uint32_t> corners;
        if (const json::Value* ind = prim.Find("indices")) {
            Accessor ix;
            if (!Open(ind->AsInt(-1), 1, ix)) return false;
            if (ix.componentType != 5121 && ix.componentType != 5123 && ix.componentType != 5125) {
                return Fail(error_, "インデックスの型が正しくありません");
            }
            if (!budget_.Take(0, uint64_t{ix.count} * sizeof(uint32_t) * 3 + ix.count / 3 * sizeof(int), error_)) return false;
            corners.resize(ix.count);
            for (size_t i = 0; i < ix.count; ++i) {
                corners[i] = ix.Index(i);
                if (corners[i] >= pos.count) return Fail(error_, std::format("インデックス {} が頂点の数 ({}) を超えています", corners[i], pos.count));
            }
        } else {
            if (!budget_.Take(0, uint64_t{pos.count} * sizeof(uint32_t) * 3 + pos.count / 3 * sizeof(int), error_)) return false;
            corners.resize(pos.count);
            for (size_t i = 0; i < pos.count; ++i) corners[i] = static_cast<uint32_t>(i);
        }
        if (mode == 4) {
            corners.resize(corners.size() / 3 * 3);
            part.indices = std::move(corners);
        } else {
            for (size_t i = 2; i < corners.size(); ++i) {
                if (mode == 5) {  // ストリップ: 1 つおきの三角形は逆向きになる
                    const bool odd = (i % 2) == 1;
                    part.indices.insert(part.indices.end(), {corners[i - 2], odd ? corners[i] : corners[i - 1], odd ? corners[i - 1] : corners[i]});
                } else {  // ファン
                    part.indices.insert(part.indices.end(), {corners[0], corners[i - 1], corners[i]});
                }
            }
        }
        if (!hasNormals) ComputeNormals(part);
        const uint32_t base = static_cast<uint32_t>(out_.vertices.size());
        Mat4 placed = world;
        if (!skinned_) {
            Append(part, world);
        } else if (skin >= 0) {
            // スキンのあるメッシュ: 頂点は骨の行列だけで動く。ノードの行列は掛けない (glTF の決まり)。
            std::vector<SkinVertex> weights;
            if (!SkinOf(attrs, pos.count, skin, weights)) return false;
            Append(part, Mat4{});
            placed = Mat4{};
            skin_.vertices.insert(skin_.vertices.end(), weights.begin(), weights.end());
        } else {
            // スキンの無いメッシュ: 一番近い祖先の骨 (無ければ動かない骨) にウェイト 1 で付ける。休みの
            // 姿勢でノードの置き場所に来るように、頂点を骨の空間に移してからバインドの姿勢に置く:
            //   頂点 = 逆バインド⁻¹ x 休みの骨の行列⁻¹ x ノードのワールド行列 x 頂点
            // (スキンの行列 = 休みの骨の行列 x 逆バインド なので、休みの姿勢ではちょうど ノードのワールド行列 x 頂点)。
            const int b = bone >= 0 ? bone : StaticBone();
            if (b < 0) return false;
            Mat4 place = world;
            const auto unbind = Inverse(skin_.inverseBind[static_cast<size_t>(b)]);
            const auto unrest = Inverse(restModel_[static_cast<size_t>(b)]);
            if (unbind && unrest) place = *unbind * *unrest * world;
            if (!budget_.Take(0, uint64_t{pos.count} * sizeof(SkinVertex), error_)) return false;
            Append(part, place);
            placed = place;
            SkinVertex one;
            one.bone[0] = static_cast<uint16_t>(b);
            one.weight[0] = 65535;
            skin_.vertices.resize(out_.vertices.size(), one);
        }
        triangleMaterial_.resize(out_.indices.size() / 3, material);
        triangleLod_.resize(out_.indices.size() / 3, lodNow_);
        return Targets(prim, placed, base, pos.count);
    }

    // ノードの位置を頂点に反映する (モデルの空間での 1 つのメッシュ)。
    void Append(const MeshData& part, const Mat4& world) { AppendPlaced(out_, part, world); }

    // --- アニメーション (animations) ----------------------------------------------------------
    // 骨のノードの translation / rotation / scale のチャンネルを、kDefaultClipRate ごとにサンプルし直して
    // クリップにする (時刻 0 から最後のキーまで)。骨でないノードと weights (モーフ) は読まない。
    bool LoadClips() {
        const json::Value& anims = doc_.Get("animations");
        if (!anims.IsArray()) return true;
        const Skeleton& sk = skin_.skeleton;
        const size_t bones = sk.bones.size();
        std::vector<bool> animated(bones, false);
        for (size_t ai = 0; ai < anims.Size(); ++ai) {
            const json::Value& a = anims.At(ai);
            const json::Value& samplers = a.Get("samplers");
            // 骨ごと、位置・回転・大きさのそれぞれのサンプラー (-1: 無い)。形の重みのチャンネル (サンプラー・メッシュ)。
            std::vector<std::array<int64_t, 3>> use(bones, {-1, -1, -1});
            std::vector<std::pair<int64_t, int64_t>> weightUse;
            bool any = false;
            for (const json::Value& ch : a.Get("channels").Items()) {
                if (!budget_.Step(error_)) return false;
                const json::Value& target = ch.Get("target");
                const std::string& path = target.Get("path").AsString();
                if (path == "weights") {
                    const int64_t node = target.Get("node").AsInt(-1);
                    const int64_t si = ch.Get("sampler").AsInt(-1);
                    const json::Value& nodes = doc_.Get("nodes");
                    if (node < 0 || static_cast<size_t>(node) >= nodes.Size() || si < 0 || static_cast<size_t>(si) >= samplers.Size()) continue;
                    const int64_t mesh = nodes.At(static_cast<size_t>(node)).Get("mesh").AsInt(-1);
                    const auto mm = meshMorphs_.find(mesh);
                    if (mm == meshMorphs_.end() || mm->second.empty()) continue;
                    weightUse.push_back({si, mesh});
                    any = true;
                    continue;
                }
                const int p = path == "translation" ? 0 : path == "rotation" ? 1 : path == "scale" ? 2 : -1;
                const int64_t node = target.Get("node").AsInt(-1);
                if (p < 0 || node < 0 || static_cast<size_t>(node) >= boneOfNode_.size() || boneOfNode_[static_cast<size_t>(node)] < 0) continue;
                const int64_t si = ch.Get("sampler").AsInt(-1);
                if (si < 0 || static_cast<size_t>(si) >= samplers.Size()) return Fail(error_, std::format("アニメーション {} のサンプラー {} がありません", ai, si));
                int64_t& slot = use[static_cast<size_t>(boneOfNode_[static_cast<size_t>(node)])][static_cast<size_t>(p)];
                if (slot < 0) slot = si, any = true;  // 同じ骨の同じものが 2 つ: 最初のもの
            }
            if (!any) continue;  // 骨を動かさない (骨でないノードだけ)
            std::vector<Curve> curves(samplers.Size());
            float duration = 0;
            size_t tracks = 0;
            for (size_t b = 0; b < bones; ++b) {
                bool moved = false;
                for (int p = 0; p < 3; ++p) {
                    const int64_t si = use[b][static_cast<size_t>(p)];
                    if (si < 0) continue;
                    moved = true;
                    Curve& c = curves[static_cast<size_t>(si)];
                    const int comps = p == 1 ? 4 : 3;
                    if (c.comps == 0 && !LoadCurve(samplers.At(static_cast<size_t>(si)), comps, c, ai, si)) return false;
                    if (c.comps != comps) return Fail(error_, std::format("アニメーション {} のサンプラー {} が、違う種類のチャンネルに使われています", ai, si));
                    if (p == 1) c.quat = true;
                    duration = std::max(duration, c.times.back());
                }
                tracks += moved ? 1 : 0;
            }
            // 形の重み: 出力はキーごとに「そのメッシュの形の数」個のスカラー。
            std::vector<Curve> weightCurves(weightUse.size());
            for (size_t w = 0; w < weightUse.size(); ++w) {
                const size_t n = meshMorphs_[weightUse[w].second].size();
                if (!LoadWeights(samplers.At(static_cast<size_t>(weightUse[w].first)), n, weightCurves[w], ai, weightUse[w].first)) return false;
                duration = std::max(duration, weightCurves[w].times.back());
            }
            Clip clip;
            clip.name = a.Get("name").AsString();
            if (clip.name.empty()) clip.name = std::format("アニメーション {}", ai);
            clip.rate = kDefaultClipRate;
            if (static_cast<double>(duration) * clip.rate > static_cast<double>(kMaxCount)) {
                return Fail(error_, std::format("アニメーション「{}」が長すぎます ({} 秒)", clip.name, duration));
            }
            clip.duration = duration;
            clip.frames = ClipFrames(duration, clip.rate);
            if (!budget_.Take(0, uint64_t{clip.frames} * tracks * (sizeof(Vec3) * 2 + sizeof(Quat)), error_)) return false;
            for (size_t b = 0; b < bones; ++b) {
                const auto& u = use[b];
                if (u[0] < 0 && u[1] < 0 && u[2] < 0) continue;
                animated[b] = true;
                // 骨と親の骨の間に骨でないノードがあれば、その行列を掛けて分け直す (3 つとも変わりうる)。
                const bool folded = !IsIdentity(between_[b]);
                BoneTrack track;
                track.bone = sk.bones[b].name;
                for (uint32_t k = 0; k < clip.frames; ++k) {
                    const float t = std::min(static_cast<float>(k) / clip.rate, duration);
                    BoneTRS v = nodeRest_[b];
                    float out[4];
                    if (u[0] >= 0) {
                        curves[static_cast<size_t>(u[0])].Sample(t, out);
                        v.t = {out[0], out[1], out[2]};
                    }
                    if (u[1] >= 0) {
                        curves[static_cast<size_t>(u[1])].Sample(t, out);
                        v.r = {out[0], out[1], out[2], out[3]};
                    }
                    if (u[2] >= 0) {
                        curves[static_cast<size_t>(u[2])].Sample(t, out);
                        v.s = {out[0], out[1], out[2]};
                    }
                    if (folded) v = DecomposeTRS(between_[b] * TRSMatrix(v));
                    // 前のサンプルと同じ側の四元数に (q と -q は同じ回転。補間が遠回りしないように)。
                    if (!track.r.empty() && QuatDot(track.r.back(), v.r) < 0) v.r = {-v.r.x, -v.r.y, -v.r.z, -v.r.w};
                    if (folded || u[0] >= 0) track.t.push_back(v.t);
                    if (folded || u[1] >= 0) track.r.push_back(v.r);
                    if (folded || u[2] >= 0) track.s.push_back(v.s);
                }
                Squash(track.t, CloseV);
                Squash(track.r, CloseQ);
                Squash(track.s, CloseV);
                clip.tracks.push_back(std::move(track));
            }
            std::vector<float> buf;
            for (size_t w = 0; w < weightUse.size(); ++w) {
                const std::vector<int>& map = meshMorphs_[weightUse[w].second];
                const Curve& c = weightCurves[w];
                buf.resize(static_cast<size_t>(c.comps));
                // 形の重みのトラックも数える (骨のトラックと同じ: 細工したファイルが上限を素通りしていた - 2026-12-04)。
                if (!budget_.Take(0, uint64_t{clip.frames} * map.size() * sizeof(float), error_)) return false;
                std::vector<MorphTrack> tracksOf(map.size());
                for (uint32_t k = 0; k < clip.frames; ++k) {
                    c.Sample(std::min(static_cast<float>(k) / clip.rate, duration), buf.data());
                    for (size_t j = 0; j < map.size(); ++j) tracksOf[j].weights.push_back(j < buf.size() ? buf[j] : 0.f);
                }
                for (size_t j = 0; j < map.size(); ++j) {
                    if (map[j] < 0) continue;
                    tracksOf[j].target = out_.morphs[static_cast<size_t>(map[j])].name;
                    Squash(tracksOf[j].weights, Close);
                    if (FindMorphTrack(clip, tracksOf[j].target) < 0) clip.morphs.push_back(std::move(tracksOf[j]));
                }
            }
            out_.clips.push_back(std::move(clip));
        }
        // クリップは骨を名前で指す: 同じ名前の骨があると、動くのは最初の骨だけ。
        size_t ambiguous = 0;
        for (size_t b = 0; b < bones; ++b) {
            if (!animated[b]) continue;
            for (size_t o = 0; o < bones; ++o) {
                if (o != b && sk.bones[o].name == sk.bones[b].name) {
                    ++ambiguous;
                    break;
                }
            }
        }
        if (ambiguous > 0) {
            out_.warnings.push_back(std::format("動く骨のうち {} 本は、同じ名前の骨がほかにあります (クリップは名前で骨を指すので、その名前の最初の骨が動きます)", ambiguous));
        }
        return true;
    }

    // --- 揺れる骨の設定 (VRM。docs/ANIMATION.md 7-2-3) ---------------------------------------------------------
    // VRM 1.0 の extensions.VRMC_springBone (springs の joints を順に) と、VRM 0.x の extensions.VRM.secondaryAnimation
    // (boneGroups の bones: その骨と下全部)。当たりは球だけ (カプセルは頭の球にして、警告)。当たりのグループは
    // 分けずに、どの鎖も全部の当たりを見る。VRM 0.x の値は Unity の向き (X が反対) なので X を返す。
    void ReadSprings() {
        const json::Value& ext = doc_.Get("extensions");
        auto boneOf = [&](const json::Value& node) -> std::string {
            const int64_t n = node.AsInt(-1);
            if (n < 0 || static_cast<size_t>(n) >= boneOfNode_.size() || boneOfNode_[static_cast<size_t>(n)] < 0) return {};
            return skin_.skeleton.bones[static_cast<size_t>(boneOfNode_[static_cast<size_t>(n)])].name;
        };
        auto vec = [](const json::Value& v, Vec3 def) {
            if (v.IsArray() && v.Size() >= 3) return Vec3{Number(v, 0, def.x), Number(v, 1, def.y), Number(v, 2, def.z)};
            if (v.IsObject()) return Vec3{static_cast<float>(v.Get("x").AsDouble(def.x)), static_cast<float>(v.Get("y").AsDouble(def.y)), static_cast<float>(v.Get("z").AsDouble(def.z))};
            return def;
        };
        bool capsule = false;
        if (const json::Value* sb = ext.Find("VRMC_springBone"); sb && sb->IsObject()) {
            for (const json::Value& c : sb->Get("colliders").Items()) {
                SpringColliderSetting s;
                s.bone = boneOf(c.Get("node"));
                const json::Value& shape = c.Get("shape");
                const json::Value* sphere = shape.Find("sphere");
                const json::Value* cap = shape.Find("capsule");
                if (cap) capsule = true;
                const json::Value* use = sphere ? sphere : cap;
                if (s.bone.empty() || !use) continue;
                s.offset = vec(use->Get("offset"), {});
                s.radius = static_cast<float>(use->Get("radius").AsDouble(0.1));
                skin_.springColliders.push_back(std::move(s));
            }
            for (const json::Value& sp : sb->Get("springs").Items()) {
                SpringChainSetting chain;
                chain.name = sp.Get("name").AsString();
                for (const json::Value& j : sp.Get("joints").Items()) {
                    SpringJointSetting js;
                    js.bone = boneOf(j.Get("node"));
                    if (js.bone.empty()) continue;
                    js.stiffness = static_cast<float>(j.Get("stiffness").AsDouble(1.0));
                    js.drag = static_cast<float>(j.Get("dragForce").AsDouble(0.5));
                    js.gravity = static_cast<float>(j.Get("gravityPower").AsDouble(0.0));
                    js.radius = static_cast<float>(j.Get("hitRadius").AsDouble(0.0));
                    js.gravityDir = vec(j.Get("gravityDir"), {0, -1, 0});
                    chain.joints.push_back(std::move(js));
                }
                if (chain.joints.size() >= 2) skin_.springs.push_back(std::move(chain));
            }
        } else if (const json::Value* v0 = ext.Find("VRM"); v0 && v0->IsObject()) {
            const json::Value& sa = v0->Get("secondaryAnimation");
            auto unity = [](Vec3 v) { return Vec3{-v.x, v.y, v.z}; };
            for (const json::Value& g : sa.Get("colliderGroups").Items()) {
                const std::string bone = boneOf(g.Get("node"));
                if (bone.empty()) continue;
                for (const json::Value& c : g.Get("colliders").Items()) {
                    SpringColliderSetting s;
                    s.bone = bone;
                    s.offset = unity(vec(c.Get("offset"), {}));
                    s.radius = static_cast<float>(c.Get("radius").AsDouble(0.1));
                    skin_.springColliders.push_back(std::move(s));
                }
            }
            for (const json::Value& g : sa.Get("boneGroups").Items()) {
                for (const json::Value& b : g.Get("bones").Items()) {
                    SpringChainSetting chain;
                    chain.name = g.Get("comment").AsString();
                    chain.below = true;
                    SpringJointSetting js;
                    js.bone = boneOf(b);
                    if (js.bone.empty()) continue;
                    js.stiffness = static_cast<float>(g.Get("stiffiness").AsDouble(1.0));  // (VRM 0.x の綴りのまま)
                    js.drag = static_cast<float>(g.Get("dragForce").AsDouble(0.4));
                    js.gravity = static_cast<float>(g.Get("gravityPower").AsDouble(0.0));
                    js.radius = static_cast<float>(g.Get("hitRadius").AsDouble(0.02));
                    js.gravityDir = unity(vec(g.Get("gravityDir"), {0, -1, 0}));
                    chain.joints.push_back(std::move(js));
                    skin_.springs.push_back(std::move(chain));
                }
            }
        }
        if (capsule) out_.warnings.push_back("VRM の揺れの当たりのカプセルは、頭の球として使います");
    }

    static int FindMorphTrack(const Clip& clip, std::string_view name) {
        for (size_t i = 0; i < clip.morphs.size(); ++i) {
            if (clip.morphs[i].target == name) return static_cast<int>(i);
        }
        return -1;
    }

    // 形の重みのサンプラー: 出力はスカラーの列 (キーごとに n 個)。Curve の comps を n にして持つ。
    bool LoadWeights(const json::Value& s, size_t n, Curve& c, size_t ai, int64_t si) {
        const std::string& mode = s.Get("interpolation").AsString();
        c.interp = mode == "STEP" ? Interp::Step : mode == "CUBICSPLINE" ? Interp::Cubic : Interp::Linear;
        Accessor in, out;
        if (!Open(s.Get("input").AsInt(-1), 1, in) || !Open(s.Get("output").AsInt(-1), 1, out)) return false;
        if (in.componentType != 5126 || in.count == 0) return Fail(error_, std::format("アニメーション {} のサンプラー {} の時刻が正しくありません", ai, si));
        const size_t values = in.count * (c.interp == Interp::Cubic ? 3 : 1) * n;
        if (out.count < values) return Fail(error_, std::format("アニメーション {} のサンプラー {} の形の重みの数が足りません", ai, si));
        if (!budget_.Take(0, (uint64_t{in.count} + values) * sizeof(float), error_)) return false;
        c.times.resize(in.count);
        for (size_t i = 0; i < in.count; ++i) {
            c.times[i] = in.Float(i, 0);
            if (!std::isfinite(c.times[i]) || c.times[i] < 0 || (i > 0 && c.times[i] < c.times[i - 1])) {
                return Fail(error_, std::format("アニメーション {} のサンプラー {} の時刻が正しくありません (0 以上で、増えていく数)", ai, si));
            }
        }
        c.values.resize(values);
        for (size_t i = 0; i < values; ++i) c.values[i] = out.Float(i, 0);
        c.comps = static_cast<int>(n);
        return true;
    }

    // サンプラー 1 つ (input: 時刻、output: 値、interpolation)。
    bool LoadCurve(const json::Value& s, int comps, Curve& c, size_t ai, int64_t si) {
        const std::string& mode = s.Get("interpolation").AsString();
        c.interp = mode == "STEP" ? Interp::Step : mode == "CUBICSPLINE" ? Interp::Cubic : Interp::Linear;
        Accessor in, out;
        if (!Open(s.Get("input").AsInt(-1), 1, in) || !Open(s.Get("output").AsInt(-1), comps, out)) return false;
        if (in.componentType != 5126) return Fail(error_, std::format("アニメーション {} のサンプラー {} の時刻が float ではありません", ai, si));
        if (in.count == 0) return Fail(error_, std::format("アニメーション {} のサンプラー {} にキーがありません", ai, si));
        const size_t values = in.count * (c.interp == Interp::Cubic ? 3 : 1);
        if (out.count < values) return Fail(error_, std::format("アニメーション {} のサンプラー {} の値の数がキーより少なすぎます", ai, si));
        if (!budget_.Take(0, (uint64_t{in.count} + uint64_t{values} * static_cast<uint64_t>(comps)) * sizeof(float), error_)) return false;
        c.times.resize(in.count);
        for (size_t i = 0; i < in.count; ++i) {
            c.times[i] = in.Float(i, 0);
            if (!std::isfinite(c.times[i]) || c.times[i] < 0 || (i > 0 && c.times[i] < c.times[i - 1])) {
                return Fail(error_, std::format("アニメーション {} のサンプラー {} の時刻が正しくありません (0 以上で、増えていく数)", ai, si));
            }
        }
        c.values.resize(values * static_cast<size_t>(comps));
        for (size_t i = 0; i < values; ++i) {
            for (int k = 0; k < comps; ++k) c.values[i * static_cast<size_t>(comps) + static_cast<size_t>(k)] = out.Float(i, k);
        }
        c.comps = comps;
        return true;
    }

    // アクセサーの数。バッファーの中に収まるか確かめる。
    bool Open(int64_t index, int wantComponents, Accessor& out) {
        const json::Value& accessors = doc_.Get("accessors");
        if (index < 0 || static_cast<size_t>(index) >= accessors.Size()) return Fail(error_, std::format("アクセサー {} がありません", index));
        const json::Value& a = accessors.At(static_cast<size_t>(index));
        if (a.Find("sparse")) return Fail(error_, "疎なアクセサー (sparse) にはまだ対応していません");
        out.componentType = a.Get("componentType").AsInt(0);
        out.components = ComponentCount(a.Get("type").AsString());
        out.normalized = a.Get("normalized").AsBool(false);
        const int64_t count = a.Get("count").AsInt(-1);
        const int size = ComponentSize(out.componentType);
        if (size == 0 || out.components == 0 || count < 0 || static_cast<size_t>(count) > kMaxCount) {
            return Fail(error_, std::format("アクセサー {} の型か数が正しくありません", index));
        }
        if (out.components < wantComponents) return Fail(error_, std::format("アクセサー {} の成分が足りません", index));
        out.count = static_cast<size_t>(count);
        const size_t element = static_cast<size_t>(size) * static_cast<size_t>(out.components);
        const json::Value* viewIndex = a.Find("bufferView");
        if (!viewIndex) return true;  // すべて 0
        const int64_t vi = viewIndex->AsInt(-1);
        const auto view = View(vi);
        if (!view) return false;
        const int64_t stride = doc_.Get("bufferViews").At(static_cast<size_t>(vi)).Get("byteStride").AsInt(0);
        const int64_t offset = a.Get("byteOffset").AsInt(0);
        // (byteStride は glTF では 4..252。大きな数だと下の掛け算があふれて、確かめをすり抜けて外を読んだ - 2026-12-04)
        if (offset < 0 || stride < 0 || stride > 4096 || static_cast<uint64_t>(offset) > view->size()) return Fail(error_, std::format("アクセサー {} がバッファービューからはみ出しています", index));
        out.stride = stride > 0 ? static_cast<size_t>(stride) : element;
        if (out.count > 0) {
            const uint64_t end = static_cast<uint64_t>(offset) + static_cast<uint64_t>(out.count - 1) * out.stride + element;
            if (end > view->size()) return Fail(error_, std::format("アクセサー {} がバッファービューからはみ出しています", index));
        }
        out.base = view->data() + offset;
        return true;
    }

    const json::Value& doc_;
    std::span<const uint8_t> glbBin_;
    const ReadRelated& read_;
    std::string* error_;
    ReadBudget& budget_;
    std::vector<std::vector<uint8_t>> buffers_;
    MeshData out_;
    std::vector<int> triangleMaterial_;  // out_ の三角形 1 つにつき 1 つ
    std::vector<int> triangleLod_;       // ... 自分で作った LOD の段 (名前が _LOD1 …。SortByMaterial が分ける)
    int nodeLod_ = 0;                    // 今のノード (か親) の名前の段
    int lodNow_ = 0;                     // 今読んでいるメッシュの段
    std::vector<int> imageOf_;           // glTF の画像 -> out_.images (kBroken: まだ)
    int skipped_ = 0;
    // 骨 (スキンのあるモデルだけ)
    bool skinned_ = false;
    SkinData skin_;                            // 骨の木・逆バインド・頂点ごとの骨 (out_.vertices と同じ数)
    std::vector<int> parentOfNode_;            // ノード -> 親のノード (-1: 根)
    std::vector<int> boneOfNode_;              // ノード -> 骨 (-1: 骨ではない)
    std::vector<std::vector<int>> skinBones_;  // スキン -> (その joints の番号 -> 骨)
    std::vector<Mat4> between_;                // 骨ごと: 親の骨 (か根) との間の、骨でないノードの行列
    std::vector<BoneTRS> nodeRest_;            // 骨ごと: ノードそのものの値 (クリップの、チャンネルが無いもの)
    std::vector<Mat4> restModel_;              // 骨ごと: 休みの姿勢の骨の行列 (モデルの空間)
    int staticBone_ = -1;                      // 骨の下に無いメッシュの付く、動かない骨
    // ブレンドシェイプ: 今読んでいるメッシュ・メッシュごとの (形 k -> out_.morphs の番号。-1: 捨てた・-2: まだ)
    int64_t mesh_ = -1;
    std::unordered_map<int64_t, std::vector<int>> meshMorphs_;
    bool toldMorphs_ = false;
    size_t dropped_ = 0;                       // 5 本以上の骨が付いていた頂点の数
};

// --- OBJ --------------------------------------------------------------------------------------

std::string_view NextToken(std::string_view& s) {
    size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
    size_t j = i;
    while (j < s.size() && s[j] != ' ' && s[j] != '\t') ++j;
    const std::string_view t = s.substr(i, j - i);
    s.remove_prefix(j);
    return t;
}

bool ParseFloat(std::string_view t, float& out) {
    if (!t.empty() && t[0] == '+') t.remove_prefix(1);
    const auto [end, ec] = std::from_chars(t.data(), t.data() + t.size(), out);
    return ec == std::errc{} && end == t.data() + t.size();
}

bool ParseInt(std::string_view t, int64_t& out) {
    if (t.empty()) return false;
    const auto [end, ec] = std::from_chars(t.data(), t.data() + t.size(), out);
    return ec == std::errc{} && end == t.data() + t.size();
}

// 行の残りから、前後の空白を取ったもの (空白を含む名前: "newmtl red brick")。
std::string_view Rest(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.remove_suffix(1);
    return s;
}

// モデルのテキストファイルに書かれたパス。フォルダの区切りは '/' にする (Windows のツールは '\' で書く)。
std::string Slashes(std::string_view s) {
    std::string out(s);
    std::replace(out.begin(), out.end(), '\\', '/');
    return out;
}

// 相対パスのフォルダ部分。末尾の '/' を含む ("mats/a.mtl" -> "mats/"、"a.mtl" -> "")。
std::string_view FolderOf(std::string_view path) {
    const size_t slash = path.rfind('/');
    return slash == std::string_view::npos ? std::string_view{} : path.substr(0, slash + 1);
}

struct Corner {
    int64_t v = 0, t = -1, n = -1;  // 0 始まり、-1: なし
    bool operator==(const Corner&) const = default;
};
struct CornerHash {
    size_t operator()(const Corner& c) const {
        return std::hash<int64_t>()(c.v) ^ (std::hash<int64_t>()(c.t) * 31) ^ (std::hash<int64_t>()(c.n) * 1000003);
    }
};

}  // namespace

std::optional<MeshData> ParseGltf(std::span<const uint8_t> bytes, const ReadRelated& read, std::string* error, ReadBudget* budget) {
    ReadBudget own;
    ReadBudget& b = budget ? *budget : own;
    std::string_view jsonText;
    std::span<const uint8_t> bin;
    if (bytes.size() >= 4 && ReadU32(bytes.data()) == kGlbMagic) {
        if (bytes.size() < 20) {
            Fail(error, "GLB のファイルが短すぎます");
            return std::nullopt;
        }
        const uint32_t version = ReadU32(bytes.data() + 4);
        if (version != 2) {
            Fail(error, std::format("GLB のバージョン {} には対応していません (2 だけ読めます)", version));
            return std::nullopt;
        }
        const size_t total = std::min<size_t>(ReadU32(bytes.data() + 8), bytes.size());
        size_t at = 12;
        while (at + 8 <= total) {
            const size_t length = ReadU32(bytes.data() + at);
            const uint32_t type = ReadU32(bytes.data() + at + 4);
            at += 8;
            if (length > total - at) {
                Fail(error, "GLB のチャンクがファイルからはみ出しています");
                return std::nullopt;
            }
            if (type == kChunkJson && jsonText.empty()) {
                jsonText = {reinterpret_cast<const char*>(bytes.data() + at), length};
            } else if (type == kChunkBin && bin.empty()) {
                bin = bytes.subspan(at, length);
            }
            at += (length + 3) & ~size_t{3};
        }
        if (jsonText.empty()) {
            Fail(error, "GLB に JSON のチャンクがありません");
            return std::nullopt;
        }
    } else {
        jsonText = {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
    }
    // JSON の木は、テキストの数倍になる (4 倍として数える)。
    if (!b.Take(0, uint64_t{jsonText.size()} * 4, error)) return std::nullopt;
    json::ParseError pe;
    const auto doc = json::Parse(jsonText, &pe);
    if (!doc || !doc->IsObject()) {
        Fail(error, doc ? "glTF の JSON がオブジェクトではありません" : std::format("glTF の JSON を読めません ({} 行 {} 列: {})", pe.line, pe.column, pe.message));
        return std::nullopt;
    }
    return GltfReader(*doc, bin, read, error, b).Read();
}

std::optional<MeshData> ParseObj(std::string_view text, const ReadRelated& read, std::string* error, ReadBudget* budget) {
    ReadBudget own;
    ReadBudget& b = budget ? *budget : own;
    std::vector<Vec3> positions, normals;
    std::vector<Vec2> uvs;
    MeshData mesh;
    // マテリアル: 使われた名前 (usemtl) を順に、と、各名前について .mtl ファイルが言っていること。
    std::vector<std::string> used;
    int current = -1;  // `used` の中の番号。最初の usemtl の前は -1
    std::vector<int> triangleMaterial;
    std::vector<int> triangleLod;          // 自分で作った LOD の段 (o / g の名前が _LOD1 …)
    int objectLod = 0, groupLod = 0;
    std::vector<MeshMaterial> library;
    std::unordered_map<Corner, uint32_t, CornerHash> made;
    bool missingNormal = false;
    size_t lineNo = 0;
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        std::string_view line = text.substr(0, nl);
        text.remove_prefix(nl == std::string_view::npos ? text.size() : nl + 1);
        ++lineNo;
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (const size_t hash = line.find('#'); hash != std::string_view::npos) line = line.substr(0, hash);
        const std::string_view key = NextToken(line);
        auto numbers = [&](int need, int max, float* out) {
            int n = 0;
            for (std::string_view t = NextToken(line); !t.empty(); t = NextToken(line)) {
                if (n < max && !ParseFloat(t, out[n])) return false;
                ++n;
            }
            return n >= need;
        };
        if (key == "v") {
            float p[3] = {0, 0, 0};
            if (!numbers(3, 3, p)) {
                Fail(error, std::format("{} 行目: 頂点 (v) の数字が読めません", lineNo));
                return std::nullopt;
            }
            if (!b.Take(0, sizeof(Vec3), error)) return std::nullopt;
            positions.push_back({p[0], p[1], p[2]});
        } else if (key == "vt") {
            float t[2] = {0, 0};
            if (!numbers(1, 2, t)) {
                Fail(error, std::format("{} 行目: UV (vt) の数字が読めません", lineNo));
                return std::nullopt;
            }
            if (!b.Take(0, sizeof(Vec2), error)) return std::nullopt;
            uvs.push_back({t[0], 1.f - t[1]});  // OBJ の V は上向き
        } else if (key == "vn") {
            float n[3] = {0, 0, 0};
            if (!numbers(3, 3, n)) {
                Fail(error, std::format("{} 行目: 法線 (vn) の数字が読めません", lineNo));
                return std::nullopt;
            }
            if (!b.Take(0, sizeof(Vec3), error)) return std::nullopt;
            normals.push_back(Normalize({n[0], n[1], n[2]}));
        } else if (key == "f") {
            std::vector<uint32_t> poly;
            for (std::string_view t = NextToken(line); !t.empty(); t = NextToken(line)) {
                // a、a/b、a//c、a/b/c (1 始まり。負の数は、そこまでの最後から数える)
                Corner c;
                std::string_view parts[3];
                int count = 0;
                while (count < 3) {
                    const size_t slash = t.find('/');
                    parts[count++] = t.substr(0, slash);
                    if (slash == std::string_view::npos) break;
                    t.remove_prefix(slash + 1);
                }
                auto resolve = [&](std::string_view s, size_t size, int64_t& out, bool required) {
                    if (s.empty()) return !required;
                    int64_t k = 0;
                    if (!ParseInt(s, k) || k == 0) return false;
                    k = k > 0 ? k - 1 : static_cast<int64_t>(size) + k;
                    if (k < 0 || static_cast<size_t>(k) >= size) return false;
                    out = k;
                    return true;
                };
                if (!resolve(parts[0], positions.size(), c.v, true) || (count > 1 && !resolve(parts[1], uvs.size(), c.t, false)) ||
                    (count > 2 && !resolve(parts[2], normals.size(), c.n, false))) {
                    Fail(error, std::format("{} 行目: 面 (f) の頂点の番号が正しくありません", lineNo));
                    return std::nullopt;
                }
                if (c.n < 0) missingNormal = true;
                auto [it, added] = made.try_emplace(c, static_cast<uint32_t>(mesh.vertices.size()));
                if (added) {
                    // 頂点と、角の表でのその項目。
                    if (!b.Take(1, sizeof(MeshVertex) + 48, error)) return std::nullopt;
                    MeshVertex v;
                    v.position = positions[static_cast<size_t>(c.v)];
                    if (c.t >= 0) v.uv = uvs[static_cast<size_t>(c.t)];
                    if (c.n >= 0) v.normal = normals[static_cast<size_t>(c.n)];
                    mesh.vertices.push_back(v);
                }
                poly.push_back(it->second);
            }
            // 最初の角からのファン (OBJ のポリゴンは平らで凸)。
            for (size_t i = 2; i < poly.size(); ++i) {
                if (!b.Take(0, 3 * sizeof(uint32_t) + sizeof(int), error)) return std::nullopt;
                mesh.indices.insert(mesh.indices.end(), {poly[0], poly[i - 1], poly[i]});
                triangleMaterial.push_back(current);
                triangleLod.push_back(groupLod > 0 ? groupLod : objectLod);
            }
        } else if (key == "o") {
            objectLod = LodOfName(Rest(line));
            groupLod = 0;
        } else if (key == "g") {
            groupLod = LodOfName(Rest(line));
        } else if (key == "usemtl") {
            const std::string name(Rest(line));
            const auto it = std::find(used.begin(), used.end(), name);
            current = static_cast<int>(it - used.begin());
            if (it == used.end()) used.push_back(name);
        } else if (key == "mtllib") {
            // ファイル 1 つ、または空白で区切った複数 (空白を含む名前は、まず全体で試す)。
            const std::string_view rest = Rest(line);
            std::vector<std::string> files{Slashes(rest)};
            if (rest.find(' ') != std::string_view::npos) {
                for (std::string_view t = NextToken(line); !t.empty(); t = NextToken(line)) files.push_back(Slashes(t));
            }
            for (size_t k = 0; k < files.size(); ++k) {
                auto bytes = read ? read(files[k]) : std::nullopt;
                if (!bytes) {
                    if (k == 0 && files.size() > 1) continue;  // 空白を含む 1 つの名前ではない: 名前を 1 つずつ
                    mesh.warnings.push_back(std::format("材質のファイル「{}」を読めませんでした (色なしで描きます)", files[k]));
                    continue;
                }
                auto mats = ParseMtl({reinterpret_cast<const char*>(bytes->data()), bytes->size()}, FolderOf(files[k]), mesh.images);
                library.insert(library.end(), std::make_move_iterator(mats.begin()), std::make_move_iterator(mats.end()));
                if (k == 0) break;  // 行全体が 1 つのファイルだった
            }
        }
        // それ以外 (s, l, p ...) は形には要らない。
    }
    if (mesh.indices.empty()) {
        Fail(error, "三角形の面 (f) がありません");
        return std::nullopt;
    }
    if (missingNormal) ComputeNormals(mesh);
    ComputeBounds(mesh);
    // 使われているマテリアルを名前で (どの .mtl にも無い名前は白で描く)。
    for (const std::string& name : used) {
        const auto it = std::find_if(library.begin(), library.end(), [&](const MeshMaterial& m) { return m.name == name; });
        if (it != library.end()) {
            mesh.materials.push_back(*it);
        } else {
            MeshMaterial m;
            m.name = name;
            mesh.materials.push_back(std::move(m));
            if (!library.empty()) mesh.warnings.push_back(std::format("材質「{}」が .mtl にありません (色なしで描きます)", name));
        }
    }
    SortByMaterial(mesh, triangleMaterial, triangleLod);
    return mesh;
}

std::vector<MeshMaterial> ParseMtl(std::string_view text, std::string_view folder, std::vector<MeshImage>& images) {
    std::vector<MeshMaterial> out;
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        std::string_view line = text.substr(0, nl);
        text.remove_prefix(nl == std::string_view::npos ? text.size() : nl + 1);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (const size_t hash = line.find('#'); hash != std::string_view::npos) line = line.substr(0, hash);
        const std::string_view key = NextToken(line);
        if (key == "newmtl") {
            MeshMaterial m;
            m.name = std::string(Rest(line));
            out.push_back(std::move(m));
            continue;
        }
        if (out.empty()) continue;  // 最初のマテリアルの前: 渡す先が無い
        MeshMaterial& m = out.back();
        if (key == "Kd") {
            float rgb[3] = {1, 1, 1};
            int n = 0;
            for (std::string_view t = NextToken(line); !t.empty() && n < 3; t = NextToken(line)) {
                if (!ParseFloat(t, rgb[n])) break;
                ++n;
            }
            if (n == 1) rgb[1] = rgb[2] = rgb[0];  // 数が 1 つ: グレー
            // 画面の色 (どのペイントツールもこれ) をリニアの光に。
            if (n == 1 || n == 3) m.baseColor = {ScreenToLinear(rgb[0]), ScreenToLinear(rgb[1]), ScreenToLinear(rgb[2]), m.baseColor.a};
        } else if (key == "Ke") {
            float rgb[3] = {0, 0, 0};
            int n = 0;
            for (std::string_view t = NextToken(line); !t.empty() && n < 3; t = NextToken(line)) {
                if (!ParseFloat(t, rgb[n])) break;
                ++n;
            }
            if (n == 1) rgb[1] = rgb[2] = rgb[0];
            if (n == 1 || n == 3) m.emissive = {ScreenToLinear(rgb[0]), ScreenToLinear(rgb[1]), ScreenToLinear(rgb[2]), 1};
        } else if (key == "Ns") {
            // シャイネス (0 .. 1000) をラフネスに。Blender が読み戻すのと同じ (Blender は (1 - roughness)² x 1000 で書く)。
            float ns = 0;
            if (ParseFloat(NextToken(line), ns)) m.roughness = 1.f - std::sqrt(std::clamp(ns, 0.f, 1000.f) / 1000.f);
        } else if (key == "Pr" || key == "Pm") {
            // .mtl への PBR の追加分: roughness / metallic。
            float v = 0;
            if (ParseFloat(NextToken(line), v)) (key == "Pr" ? m.roughness : m.metallic) = std::clamp(v, 0.f, 1.f);
        } else if (key == "d" || key == "Tr") {
            float v = 1;
            if (ParseFloat(NextToken(line), v)) {
                m.baseColor.a = std::clamp(key == "d" ? v : 1.f - v, 0.f, 1.f);
                m.alpha = m.baseColor.a < 1.f ? AlphaMode::Blend : AlphaMode::Opaque;
            }
        } else if (key == "map_Kd" || key == "map_Ke" || key == "norm" || key == "map_Bump" || key == "bump") {
            // オプション (-s 1 1 1、-clamp on、-bm 0.5 ...) はファイル名の前に来て、ファイル名は残りの部分。
            // バンプマップは法線マップとして扱う (Blender が書き出すのがそれ)。-bm はその強さ。
            std::string_view rest = Rest(line);
            float bm = 1.f;
            while (rest.starts_with("-")) {
                std::string_view probe = rest;
                const std::string_view option = NextToken(probe);
                const bool numbers = option == "-o" || option == "-s" || option == "-t";  // 1 〜 3 個の数
                int args = numbers ? 3 : option == "-mm" ? 2 : 1;
                for (; args > 0; --args) {
                    std::string_view look = probe;
                    const std::string_view t = NextToken(look);
                    float value = 0;
                    if (t.empty() || (numbers && !ParseFloat(t, value))) break;
                    if (option == "-bm") ParseFloat(t, bm);
                    probe = look;
                }
                rest = Rest(probe);
            }
            if (rest.empty()) continue;
            const std::string file = std::string(folder) + Slashes(rest);
            const auto it = std::find_if(images.begin(), images.end(), [&](const MeshImage& im) { return im.file == file; });
            const int image = static_cast<int>(it - images.begin());
            if (it == images.end()) {
                MeshImage im;
                im.file = file;
                im.name = file;
                images.push_back(std::move(im));
            }
            if (key == "map_Kd") {
                m.image = image;
            } else if (key == "map_Ke") {
                m.emissiveImage = image;
                if (m.emissive.r == 0 && m.emissive.g == 0 && m.emissive.b == 0) m.emissive = {1, 1, 1, 1};  // 絵をそのまま
            } else {
                m.normalImage = image;
                m.normalScale = bm;
            }
        }
    }
    return out;
}

float ScreenToLinear(float screen) {
    const float c = std::clamp(screen, 0.f, 1.f);
    if (c >= 1.f) return 1.f;
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

float LinearToScreen(float linear) {
    const float c = std::clamp(linear, 0.f, 1.f);
    if (c >= 1.f) return 1.f;  // ちょうど (カーブの float の合計は、わずかに届かないことがある)
    return c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.f / 2.4f) - 0.055f;
}

void SortByMaterial(MeshData& mesh, std::span<const int> materialOfTriangle, std::span<const int> lodOfTriangle) {
    const size_t triangles = mesh.indices.size() / 3;
    auto lodOf = [&](size_t t) { return t < lodOfTriangle.size() ? lodOfTriangle[t] : 0; };
    bool own = false;
    for (size_t t = 0; t < triangles && !own; ++t) own = lodOf(t) != 0;
    if (own) {
        // 自分で作った LOD: 段ごとに三角形と材質を分け、段 0 を並べてから、段 1.. を段 0 の部品にそろえる。
        std::array<std::vector<uint32_t>, kMaxLods + 1> idx;
        std::array<std::vector<int>, kMaxLods + 1> mat;
        for (size_t t = 0; t < triangles; ++t) {
            const int l = lodOf(t);
            if (l < 0 || l > kMaxLods) continue;  // (_LOD4 から先は使わない)
            const auto k = static_cast<size_t>(l);
            idx[k].insert(idx[k].end(), mesh.indices.begin() + static_cast<std::ptrdiff_t>(t * 3), mesh.indices.begin() + static_cast<std::ptrdiff_t>(t * 3 + 3));
            mat[k].push_back(t < materialOfTriangle.size() ? materialOfTriangle[t] : -1);
        }
        // 段を詰める (段 0 が無い・_LOD1 が無くて _LOD2 がある)。
        size_t used = 0;
        for (size_t k = 0; k <= static_cast<size_t>(kMaxLods); ++k) {
            if (idx[k].empty()) continue;
            if (k != used) {
                idx[used] = std::move(idx[k]);
                mat[used] = std::move(mat[k]);
                idx[k].clear();
                mat[k].clear();
            }
            ++used;
        }
        mesh.indices = std::move(idx[0]);
        SortByMaterial(mesh, mat[0]);
        auto materialOf = [&](int m) { return m >= 0 && static_cast<size_t>(m) < mesh.materials.size() ? m : -1; };
        mesh.lods.clear();
        for (size_t k = 1; k < used; ++k) {
            MeshLod lod;
            lod.parts.reserve(mesh.parts.size());
            for (size_t j = 0; j < mesh.parts.size(); ++j) {
                const int want = mesh.parts[j].material;
                const auto first = std::find_if(mesh.parts.begin(), mesh.parts.end(), [&](const MeshPart& p) { return p.material == want; });
                const uint32_t start = static_cast<uint32_t>(lod.indices.size());
                if (first == mesh.parts.begin() + static_cast<std::ptrdiff_t>(j)) {  // (同じ材質の部品が 2 つあれば最初の方へ)
                    for (size_t t = 0; t < mat[k].size(); ++t) {
                        if (materialOf(mat[k][t]) != want) continue;
                        lod.indices.insert(lod.indices.end(), idx[k].begin() + static_cast<std::ptrdiff_t>(t * 3), idx[k].begin() + static_cast<std::ptrdiff_t>(t * 3 + 3));
                    }
                }
                lod.parts.push_back({start, static_cast<uint32_t>(lod.indices.size()) - start, want});
            }
            if (lod.indices.size() < idx[k].size()) mesh.warnings.push_back(std::format("LOD {} の三角形のうち、LOD 0 に無い材質のものは使いません", k));
            if (!lod.indices.empty()) mesh.lods.push_back(std::move(lod));
        }
        return;
    }
    auto materialOf = [&](size_t t) {
        const int m = t < materialOfTriangle.size() ? materialOfTriangle[t] : -1;
        return m >= 0 && static_cast<size_t>(m) < mesh.materials.size() ? m : -1;
    };
    // 各マテリアルの、最初に現れた順での位置 (スロット 0: マテリアル無し)。
    std::vector<int> rank(mesh.materials.size() + 1, -1);
    std::vector<int> order;
    for (size_t t = 0; t < triangles; ++t) {
        int& r = rank[static_cast<size_t>(materialOf(t) + 1)];
        if (r < 0) {
            r = static_cast<int>(order.size());
            order.push_back(materialOf(t));
        }
    }
    // 数えてから、各三角形をその区間へ (区間の中の順序は保つ)。
    std::vector<uint32_t> start(order.size() + 1, 0);
    for (size_t t = 0; t < triangles; ++t) start[static_cast<size_t>(rank[static_cast<size_t>(materialOf(t) + 1)]) + 1] += 3;
    for (size_t k = 1; k < start.size(); ++k) start[k] += start[k - 1];
    mesh.parts.clear();
    for (size_t k = 0; k < order.size(); ++k) mesh.parts.push_back({start[k], start[k + 1] - start[k], order[k]});
    std::vector<uint32_t> sorted(triangles * 3);
    for (size_t t = 0; t < triangles; ++t) {
        uint32_t& at = start[static_cast<size_t>(rank[static_cast<size_t>(materialOf(t) + 1)])];
        for (size_t k = 0; k < 3; ++k) sorted[at + k] = mesh.indices[t * 3 + k];
        at += 3;
    }
    mesh.indices = std::move(sorted);
}

std::optional<MeshData> ParseMesh(std::string_view extension, std::span<const uint8_t> bytes, const ReadRelated& read, std::string* error,
                                  ReadBudget* budget, bool fileAxes, bool fileUnits) {
    if (SameIgnoringCase(extension, ".gltf") || SameIgnoringCase(extension, ".glb") || SameIgnoringCase(extension, kVrmExtension)) {
        return ParseGltf(bytes, read, error, budget);  // (.vrm は .glb: VRM の拡張は Vrm.h)
    }
    if (SameIgnoringCase(extension, ".obj")) return ParseObj({reinterpret_cast<const char*>(bytes.data()), bytes.size()}, read, error, budget);
    if (SameIgnoringCase(extension, ".fbx")) return ParseFbx(bytes, error, budget, fileAxes, fileUnits);
    Fail(error, std::format("「{}」のモデルは読めません (.gltf / .glb / .vrm / .obj / .fbx が読めます)", extension));
    return std::nullopt;
}

bool ReadBudget::Cancelled(std::string* error) const {
    if (!cancel_ || !cancel_->load(std::memory_order_relaxed)) return false;
    Fail(error, "読み込みを取り消しました");
    return true;
}

bool ReadBudget::Take(uint64_t vertices, uint64_t bytes, std::string* error) {
    if (Cancelled(error)) return false;
    if (vertices > maxVertices_ - vertices_) {
        return Fail(error, std::format("頂点が多すぎるので読みません (1 つのモデルで {} 万個まで)", maxVertices_ / 10'000));
    }
    if (bytes > maxBytes_ - bytes_) {
        return Fail(error, std::format("読むのに要るメモリーが大きすぎるので読みません (1 つのモデルで {} MB まで)", maxBytes_ >> 20));
    }
    vertices_ += vertices;
    bytes_ += bytes;
    return true;
}

bool ReadBudget::Step(std::string* error) {
    if (Cancelled(error)) return false;
    if (steps_ >= maxSteps_) {
        return Fail(error, std::format("ノードやつながりが多すぎるので読みません ({} 万回までたどります。同じ子を何度も指していませんか)", maxSteps_ / 10'000));
    }
    ++steps_;
    return true;
}

void AppendPlaced(MeshData& out, const MeshData& part, const Mat4& world) {
    const auto inv = Inverse(world);
    const Mat4 normalM = inv ? *inv : Mat4{};
    const Vec3 x = TransformDirection(world, {1, 0, 0}), y = TransformDirection(world, {0, 1, 0}), z = TransformDirection(world, {0, 0, 1});
    const bool mirrored = Dot(Cross(x, y), z) < 0;
    const uint32_t base = static_cast<uint32_t>(out.vertices.size());
    for (MeshVertex v : part.vertices) {
        v.position = TransformPoint(world, v.position);
        // 法線は逆転置行列で変換する (不均等に拡大した面に対しても直角のまま)。
        const Vec3 n = v.normal;
        v.normal = Normalize({normalM.m[0][0] * n.x + normalM.m[0][1] * n.y + normalM.m[0][2] * n.z,
                              normalM.m[1][0] * n.x + normalM.m[1][1] * n.y + normalM.m[1][2] * n.z,
                              normalM.m[2][0] * n.x + normalM.m[2][1] * n.y + normalM.m[2][2] * n.z});
        out.vertices.push_back(v);
    }
    for (size_t i = 0; i + 2 < part.indices.size(); i += 3) {
        const uint32_t a = part.indices[i], b = part.indices[i + 1], c = part.indices[i + 2];
        out.indices.insert(out.indices.end(), {base + a, base + (mirrored ? c : b), base + (mirrored ? b : c)});
    }
}

bool IndicesInRange(const MeshData& mesh, std::string* error) {
    const size_t n = mesh.vertices.size();
    for (size_t k = 0; k < mesh.indices.size(); ++k) {
        if (mesh.indices[k] >= n) return Fail(error, std::format("インデックス {} (の {} 番目) が頂点の数 ({}) を超えています", mesh.indices[k], k, n));
    }
    return true;
}

void ComputeNormals(MeshData& mesh) {
    for (MeshVertex& v : mesh.vertices) v.normal = {0, 0, 0};
    for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        MeshVertex& a = mesh.vertices[mesh.indices[i]];
        MeshVertex& b = mesh.vertices[mesh.indices[i + 1]];
        MeshVertex& c = mesh.vertices[mesh.indices[i + 2]];
        const Vec3 n = Cross(b.position - a.position, c.position - a.position);  // 面積の 2 倍の長さ
        a.normal = a.normal + n, b.normal = b.normal + n, c.normal = c.normal + n;
    }
    for (MeshVertex& v : mesh.vertices) {
        v.normal = Normalize(v.normal);
        if (Length(v.normal) == 0) v.normal = {0, 1, 0};
    }
}

void ApplyModelImport(MeshData& mesh, const ModelBasis& basis, bool turnAround, float scale) {
    Vec3 up = Normalize(basis.up), depth = Normalize(basis.depth);
    if (Length(up) == 0 || Length(depth) == 0 || std::fabs(Dot(up, depth)) > 0.999f) up = {0, 1, 0}, depth = {0, 0, -1};
    // 右: 左手系なら 上 × 奥 (このエンジンと同じ)、右手系なら 奥 × 上 (鏡に映す)。
    const Vec3 right = basis.leftHanded ? Cross(up, depth) : Cross(depth, up);
    const float turn = turnAround ? -1.f : 1.f;
    for (MeshVertex& v : mesh.vertices) {
        const Vec3 p = v.position, n = v.normal;
        v.position = {Dot(p, right) * turn * scale, Dot(p, up) * scale, Dot(p, depth) * turn * scale};
        v.normal = {Dot(n, right) * turn, Dot(n, up), Dot(n, depth) * turn};
    }
    // ブレンドシェイプの差は向き: 同じ軸の入れ替えと大きさを掛ける (ずらしは掛けない。法線の差は大きさを掛けない)。
    for (MorphTarget& m : mesh.morphs) {
        for (Vec3& d : m.position) d = {Dot(d, right) * turn * scale, Dot(d, up) * scale, Dot(d, depth) * turn * scale};
        for (Vec3& d : m.normal) d = {Dot(d, right) * turn, Dot(d, up), Dot(d, depth) * turn};
    }
    if (!basis.leftHanded) {
        // 鏡に映した: 三角形を裏返して、表 (反時計回り) を保つ。
        for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) std::swap(mesh.indices[i + 1], mesh.indices[i + 2]);
    }
    ComputeBounds(mesh);
    if (!mesh.skin && mesh.clips.empty()) return;

    // 骨とクリップ: 頂点に掛けたもの (大きさを抜いた座標系の行列 C。鏡のこともある) で、骨の行列を
    // はさむ: L' = C x L x C⁻¹ (位置だけ scale 倍)。親から子へ掛けても C が打ち消し合うので、骨の行列も
    // スキンの行列もはさんだものになり、スキンで動かした頂点 = C x scale x (元の動かした頂点)。
    // 鏡ではさんでも回転は回転のまま (行列式 +1)。四元数で直接: 軸を C で写し、鏡なら逆回りにする。
    // 大きさは軸の入れ替えだけ (ModelBasis の軸はいつも座標軸に沿っている)。
    Mat4 c;
    const Vec3 rows[3] = {right * turn, up, depth * turn};
    for (int r = 0; r < 3; ++r) c.m[0][r] = rows[r].x, c.m[1][r] = rows[r].y, c.m[2][r] = rows[r].z;
    const float mirror = Dot(Cross(rows[0], rows[1]), rows[2]) < 0 ? -1.f : 1.f;
    auto mapT = [&](Vec3 t) { return TransformDirection(c, t) * scale; };
    auto mapR = [&](Quat q) {
        const Vec3 axis = TransformDirection(c, {q.x, q.y, q.z}) * mirror;
        return Quat{axis.x, axis.y, axis.z, q.w};
    };
    auto mapS = [&](Vec3 s) {
        const float in[3] = {s.x, s.y, s.z};
        float out[3] = {0, 0, 0};
        for (int r = 0; r < 3; ++r) {
            for (int k = 0; k < 3; ++k) out[r] += std::fabs(c.m[k][r]) * in[k];
        }
        return Vec3{out[0], out[1], out[2]};
    };
    if (mesh.skin) {
        SkinData& skin = *mesh.skin;
        for (Bone& b : skin.skeleton.bones) b.rest = {mapT(b.rest.t), mapR(b.rest.r), mapS(b.rest.s)};
        // 逆バインド: I' = (scale x C) x I x (scale x C)⁻¹。
        Mat4 sc = c;
        for (int k = 0; k < 3; ++k) {
            for (int r = 0; r < 3; ++r) sc.m[k][r] *= scale;
        }
        if (const auto inv = Inverse(sc)) {
            for (Mat4& m : skin.inverseBind) m = sc * m * *inv;
        }
        std::vector<Vec3> positions(mesh.vertices.size());
        for (size_t i = 0; i < positions.size(); ++i) positions[i] = mesh.vertices[i].position;
        ComputeBoneBounds(skin, positions);
        // 揺れる骨の設定: 骨の空間の位置は骨と同じにはさみ (mapT)、向きは軸だけ、半径は大きさを掛ける。
        for (SpringColliderSetting& col : skin.springColliders) {
            col.offset = mapT(col.offset);
            col.radius *= scale;
        }
        for (SpringChainSetting& ch : skin.springs) {
            for (SpringJointSetting& j : ch.joints) {
                j.radius *= scale;
                j.gravityDir = {Dot(j.gravityDir, right) * turn, Dot(j.gravityDir, up), Dot(j.gravityDir, depth) * turn};
            }
        }
    }
    for (Clip& clip : mesh.clips) {
        for (BoneTrack& track : clip.tracks) {
            for (Vec3& t : track.t) t = mapT(t);
            for (Quat& r : track.r) r = mapR(r);
            for (Vec3& s : track.s) s = mapS(s);
        }
    }
}

void ComputeBounds(MeshData& mesh) {
    if (mesh.vertices.empty()) {
        mesh.min = mesh.max = {0, 0, 0};
        return;
    }
    mesh.min = mesh.max = mesh.vertices[0].position;
    for (const MeshVertex& v : mesh.vertices) {
        const Vec3 p = v.position;
        mesh.min = {std::min(mesh.min.x, p.x), std::min(mesh.min.y, p.y), std::min(mesh.min.z, p.z)};
        mesh.max = {std::max(mesh.max.x, p.x), std::max(mesh.max.y, p.y), std::max(mesh.max.z, p.z)};
    }
}

std::string DecodePercent(std::string_view uri) {
    auto hex = [](char ch) -> int {
        if (ch >= '0' && ch <= '9') return ch - '0';
        if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
        if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
        return -1;
    };
    std::string out;
    for (size_t i = 0; i < uri.size(); ++i) {
        if (uri[i] == '%' && i + 2 < uri.size() && hex(uri[i + 1]) >= 0 && hex(uri[i + 2]) >= 0) {
            out.push_back(static_cast<char>(hex(uri[i + 1]) * 16 + hex(uri[i + 2])));
            i += 2;
        } else {
            out.push_back(uri[i]);
        }
    }
    return out;
}

}  // namespace rm::space3d
