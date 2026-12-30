// 物理 - 物理ワールド (Jolt Physics)。Jolt の型を見るのはこのファイルだけ (設計 9-f: 壁は薄く、
// 1 か所に)。

#include "rm_engine/physics/runtime/PhysicsWorld.h"

#include "base/Log.h"
#include "base/Profiler.h"
#include "core/reflect/Reflect.h"
#include "rm_engine/game_production/runtime/GameSettings.h"
#include "rm_engine/game_production/runtime/LocalTime.h"
#include "rm_engine/game_production/runtime/sdk/RmAbi.h"
#include "rm_engine/game_x_3d/runtime/MadeMeshes.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/physics/runtime/FastMotion.h"
#include "rm_engine/physics/runtime/Gravity.h"
#include "rm_engine/physics/runtime/Joint.h"
#include "rm_engine/physics/runtime/JointMath.h"
#include "rm_engine/physics/runtime/JoltAccess.h"
#include "rm_engine/physics/runtime/OneWay.h"
#include "rm_engine/physics/runtime/Shapes.h"
#include "rm_engine/physics/runtime/StaticShapes.h"
#include "rm_engine/space2d/runtime/Transform2D.h"
#include "rm_engine/space3d/runtime/MeshBake.h"
#include "rm_engine/space3d/runtime/MeshFile.h"
#include "rm_engine/space3d/runtime/Transform.h"
#include "rm_engine/space3d/runtime/View.h"

// Jolt のヘッダーは /W4 で警告を 0 に保つ対象ではない。
#pragma warning(push, 0)
#include <Jolt/Jolt.h>

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyActivationListener.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/ScaledShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/Collision/Shape/TaperedCylinderShape.h>
#include <Jolt/Physics/Collision/GroupFilter.h>
#include <Jolt/Physics/Constraints/ConeConstraint.h>
#include <Jolt/Physics/Constraints/DistanceConstraint.h>
#include <Jolt/Physics/Constraints/FixedConstraint.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Constraints/PointConstraint.h>
#include <Jolt/Physics/Constraints/SliderConstraint.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Vehicle/VehicleConstraint.h>
#include <Jolt/RegisterTypes.h>
#pragma warning(pop)

#include <algorithm>
#include <chrono>
#include <cfloat>
#include <cmath>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <deque>
#include <format>
#include <functional>
#include <limits>
#include <map>
#include <mutex>
#include <numbers>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace rm::physics {

namespace {

using game_production::Component;
using game_production::HookCall;
using game_production::Scene;
using game_production::SceneEntity;

// --- Jolt はプログラム全体で 1 度だけ (2 度はしない: Play / ■ を何度繰り返しても作るのはワールドだけ) ----------
// ジョブのスレッドとステップの作業メモリは、すべてのワールドで共有する (同時に進めるのは 1 つ:
// ゲームのスレッド)。プログラムが終わるまで生かしておく (スレッドとの終了順の問題を避ける)。
struct Jolt {
    JPH::TempAllocatorImpl* temp = nullptr;
    JPH::JobSystemThreadPool* jobs = nullptr;
};
Jolt& JoltOnce() {
    static Jolt j;
    static std::once_flag once;
    std::call_once(once, [] {
        JPH::RegisterDefaultAllocator();
        // Jolt の文 (と Debug での Jolt の確認の失敗) をログへ。前は何も書かずにブレークで止まっていた。
        JPH::Trace = [](const char* fmt, ...) {
            char text[512];
            va_list args;
            va_start(args, fmt);
            std::vsnprintf(text, sizeof text, fmt, args);
            va_end(args);
            log::Info("物理 (Jolt): {}", text);
        };
        JPH_IF_ENABLE_ASSERTS(JPH::AssertFailed = [](const char* expression, const char* message, const char* file, JPH::uint line) {
            // エンジンで回るタイヤが無い乗り物 (飛行機) は正しい使い方だが、Jolt は「回るタイヤの割合の合計が 1」を
            // タイヤの数を見ずに確かめる (WheeledVehicleController::PostCollide)。割合はこの後使われない。
            if (std::string_view(expression).find("sum_torque_factors") != std::string_view::npos) return false;
            log::Error("物理 (Jolt) の確認に失敗しました: {} {} ({}:{})", expression, message ? message : "", file, line);
            return true;  // (デバッガーで止める)
        };)
        JPH::Factory::sInstance = new JPH::Factory();
        JPH::RegisterTypes();
        if (!JPH::VerifyJoltVersionID()) log::Error("物理: Jolt Physics のライブラリとヘッダーの設定が合っていません (RM.Common.props の JPH_*)");
        j.temp = new JPH::TempAllocatorImpl(32 * 1024 * 1024);
        const unsigned hw = std::max(2u, std::thread::hardware_concurrency());
        j.jobs = new JPH::JobSystemThreadPool(JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers, static_cast<int>(std::min(hw - 1, 4u)));
    });
    return j;
}

// --- レイヤー: 動かないものは、動かないものと出会わない。動く物は、当たる組み合わせの表 (CollisionLayers.h) のとおり ------
// Jolt のレイヤー = 物の「レイヤー」の番号 × 2 + 動く (1) / 動かない (0)。広い所の木 (ブロードフェーズ) は今までどおり 2 つ。
namespace Layer {
constexpr JPH::ObjectLayer Of(int layer, bool moving) { return static_cast<JPH::ObjectLayer>(layer * 2 + (moving ? 1 : 0)); }
constexpr bool Moving(JPH::ObjectLayer l) { return (l & 1) != 0; }
constexpr int Number(JPH::ObjectLayer l) { return l >> 1; }
}  // namespace Layer

class BroadPhaseLayers final : public JPH::BroadPhaseLayerInterface {
public:
    JPH::uint GetNumBroadPhaseLayers() const override { return 2; }
    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer layer) const override { return JPH::BroadPhaseLayer(static_cast<JPH::uint8>(Layer::Moving(layer) ? 1 : 0)); }
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer layer) const override { return layer.GetValue() == 0 ? "static" : "moving"; }
#endif
};

class ObjectVsBroadPhase final : public JPH::ObjectVsBroadPhaseLayerFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer layer, JPH::BroadPhaseLayer bp) const override { return Layer::Moving(layer) || bp.GetValue() == 1; }
};

class ObjectPairs final : public JPH::ObjectLayerPairFilter {
public:
    CollisionTable table;  // ステップの外でだけ書き換える (Jolt のジョブのスレッドが読む)
    bool ShouldCollide(JPH::ObjectLayer a, JPH::ObjectLayer b) const override {
        return (Layer::Moving(a) || Layer::Moving(b)) && table.Collides(Layer::Number(a), Layer::Number(b));
    }
};

// 光線・球・重なりの「当たるレイヤー」の印 (bit n = n 番のレイヤー)。
class MaskFilter final : public JPH::ObjectLayerFilter {
public:
    explicit MaskFilter(uint32_t mask) : mask_(mask) {}
    bool ShouldCollide(JPH::ObjectLayer l) const override { return (mask_ >> Layer::Number(l) & 1u) != 0; }

private:
    uint32_t mask_;
};

JPH::Vec3 J(Vec3 v) { return JPH::Vec3(v.x, v.y, v.z); }
Vec3 R(JPH::Vec3Arg v) { return {v.GetX(), v.GetY(), v.GetZ()}; }
Vec3 RPoint(JPH::RVec3Arg p) { return {static_cast<float>(p.GetX()), static_cast<float>(p.GetY()), static_cast<float>(p.GetZ())}; }

JPH::Quat QuatOf(const space3d::Mat4& turn) {
    const JPH::Mat44 m(JPH::Vec4(turn.m[0][0], turn.m[0][1], turn.m[0][2], 0), JPH::Vec4(turn.m[1][0], turn.m[1][1], turn.m[1][2], 0),
                       JPH::Vec4(turn.m[2][0], turn.m[2][1], turn.m[2][2], 0), JPH::Vec4(0, 0, 0, 1));
    return m.GetQuaternion().Normalized();
}

space3d::Mat4 TurnOf(JPH::QuatArg q) {
    const JPH::Mat44 m = JPH::Mat44::sRotation(q);
    space3d::Mat4 out;
    for (int c = 0; c < 3; ++c) {
        const JPH::Vec3 col = m.GetColumn3(c);
        out.m[c][0] = col.GetX();
        out.m[c][1] = col.GetY();
        out.m[c][2] = col.GetZ();
        out.m[c][3] = 0;
    }
    return out;
}

// 数値の指紋 (FNV-1a): 設定の指紋が変わると、物体を作り直す。
struct Fingerprint {
    uint64_t h = 14695981039346656037ull;
    Fingerprint& Add(const void* p, size_t n) {
        const auto* b = static_cast<const uint8_t*>(p);
        for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
        return *this;
    }
    Fingerprint& Add(float v) {
        // 少し丸める: float のノイズの範囲で同じ拡縮は、同じものとする。
        const int64_t q = static_cast<int64_t>(std::llround(static_cast<double>(v) * 10000.0));
        return Add(&q, sizeof(q));
    }
    Fingerprint& Add(Vec3 v) { return Add(v.x).Add(v.y).Add(v.z); }
    Fingerprint& Add(bool v) { return Add(&v, 1); }
    Fingerprint& Add(int v) { return Add(&v, sizeof(v)); }
    Fingerprint& Add(const std::string& s) { return Add(s.data(), s.size()); }
};

uint32_t Key(JPH::BodyID id) { return id.GetIndexAndSequenceNumber(); }

// 高さの格子のマスの材質 (StaticHeightGrid::materials の番号 0〜255): 番号ごとに 1 つの Jolt の材質。光線が当たった
// 材質から番号に戻す (PhysicsWorld::RayHit::material)。プログラムが終わるまで生かしておく (Jolt と同じ)。
const JPH::PhysicsMaterialList& GridMaterials() {
    static const JPH::PhysicsMaterialList* list = [] {
        auto* l = new JPH::PhysicsMaterialList();
        for (int i = 0; i < 256; ++i) l->push_back(new JPH::PhysicsMaterial());
        return l;
    }();
    return *list;
}

// 物体 `body` の材質の番号 `material` の名前 (StaticGeometry::materialNames)。無い: 空。
std::string MaterialNameOf(const std::unordered_map<uint32_t, std::vector<std::string>>& names, uint32_t body, int material) {
    const auto it = names.find(body);
    if (it == names.end() || material < 0 || static_cast<size_t>(material) >= it->second.size()) return {};
    return it->second[static_cast<size_t>(material)];
}

int GridMaterialIndex(const JPH::PhysicsMaterial* m) {
    const JPH::PhysicsMaterialList& list = GridMaterials();
    for (size_t i = 0; i < list.size(); ++i) {
        if (list[i] == m) return static_cast<int>(i);
    }
    return -1;
}

// 高さの格子 -> Jolt の HeightFieldShape (持ち主の大きさ `scale` を掛ける)。点の数はブロック (4 点。小さい格子は 2 点) の
// 倍数に Jolt が切り上げる (65 -> 68): 足された点は Jolt が「当たり無し」で埋めるので、格子の外に三角形は増えない
// (tests/TestTerrainPhysics.cpp が端の区画の縁で確かめる)。全部が穴・数が合わない: null。
// 点を包む凸の形 (つぶれていて作れない: null)。丸める半径は、囲む箱の一番短い辺の 4 分の 1 まで。
JPH::RefConst<JPH::Shape> HullOf(const JPH::Array<JPH::Vec3>& points) {
    if (points.size() < 4) return nullptr;
    JPH::Vec3 lo = points[0], hi = points[0];
    for (const JPH::Vec3& p : points) lo = JPH::Vec3::sMin(lo, p), hi = JPH::Vec3::sMax(hi, p);
    const float extent = (hi - lo).ReduceMin();
    const JPH::ShapeSettings::ShapeResult made = JPH::ConvexHullShapeSettings(points, std::min(JPH::cDefaultConvexRadius, std::max(extent, 0.f) * 0.25f)).Create();
    return made.HasError() ? nullptr : made.Get();
}

// アーチ (Primitives.h の ArchPieces): 四角のかけらを 1 つずつ凸の形にして並べた寄せ集め (へこんだ形: docs/NEXT_DESIGN.md 3-b)。
// 動く物にも使える。大きさ 1 (メッシュの拡大率は呼ぶ側が ScaledShape で掛ける)。
JPH::RefConst<JPH::Shape> ArchShape(space3d::ArchParams arch) {
    JPH::StaticCompoundShapeSettings compound;
    for (const space3d::ArchQuad& q : space3d::ArchPieces(arch)) {
        JPH::Array<JPH::Vec3> points;
        for (const Vec2& p : q) {
            points.push_back(JPH::Vec3(p.x, p.y, -0.5f));
            points.push_back(JPH::Vec3(p.x, p.y, 0.5f));
        }
        if (JPH::RefConst<JPH::Shape> piece = HullOf(points)) compound.AddShape(JPH::Vec3::sZero(), JPH::Quat::sIdentity(), piece);
    }
    const JPH::ShapeSettings::ShapeResult made = compound.Create();
    return made.HasError() ? nullptr : made.Get();
}

// 凸の形・2D の多角形・アーチ以外のメッシュでない形 (ShapeDims の、ずらす前の形)。メッシュ: null。
JPH::RefConst<JPH::Shape> PlainShapeOf(const ShapeDims& d) {
    switch (d.kind) {
        case ShapeDims::Kind::Box: return new JPH::BoxShape(J(d.half), std::min({d.half.x, d.half.y, d.half.z, JPH::cDefaultConvexRadius}) * 0.5f);
        case ShapeDims::Kind::Sphere: return new JPH::SphereShape(d.radius);
        case ShapeDims::Kind::Capsule:
            return d.halfHeight > 1e-4f ? JPH::RefConst<JPH::Shape>(new JPH::CapsuleShape(d.halfHeight, d.radius))
                                        : JPH::RefConst<JPH::Shape>(new JPH::SphereShape(d.radius));
        case ShapeDims::Kind::Cylinder:
        case ShapeDims::Kind::Cone:
            if (d.ellipse) {
                // 楕円 (横の大きさが X と Z で違う): 24 角の筒 / 錐の凸包 (2026-12-11。前は大きい方の円で、外へはみ出した)。
                JPH::Array<JPH::Vec3> points;
                for (const Vec3& p : EllipsePoints(d)) points.push_back(J(p));
                return HullOf(points);
            }
            if (d.kind == ShapeDims::Kind::Cylinder) return new JPH::CylinderShape(d.halfHeight, d.radius, std::min({d.halfHeight, d.radius, JPH::cDefaultConvexRadius}) * 0.5f);
            {
                // 先細りの円柱 (Jolt: 円錐そのものの式で当たる。転がりもなめらか)。先はごく小さく丸める (底の半径の 1%:
                // 見た目は尖ったまま)。先の半径が 0 だと内側の半径が 0 になり、すり抜け防止が使えない (NEXT_DESIGN 12 章の穴 3)。
                const JPH::ShapeSettings::ShapeResult made =
                    JPH::TaperedCylinderShapeSettings(d.halfHeight, ConeTipRadius(d.radius), d.radius, 0.f).Create();
                return made.HasError() ? nullptr : made.Get();
            }
        case ShapeDims::Kind::Pyramid: {
            // 5 つの角を包む凸の形 (凸包): 四角錐はちょうどその形。
            JPH::Array<JPH::Vec3> points;
            for (const Vec3& p : PyramidPoints(d)) points.push_back(JPH::Vec3(p.x, p.y, p.z));
            const float radius = std::min({d.half.x, d.half.y, d.half.z, JPH::cDefaultConvexRadius}) * 0.5f;
            const JPH::ShapeSettings::ShapeResult made = JPH::ConvexHullShapeSettings(points, radius).Create();
            return made.HasError() ? nullptr : made.Get();
        }
        case ShapeDims::Kind::Polygon: {
            // 平面の凸の多角形を、2D の物と同じ厚さ (Z -0.5 .. 0.5) に伸ばした凸の形。
            JPH::Array<JPH::Vec3> points;
            for (const Vec2& p : d.polygon) {
                points.push_back(JPH::Vec3(p.x, p.y, -kPlaneHalfDepth));
                points.push_back(JPH::Vec3(p.x, p.y, kPlaneHalfDepth));
            }
            return HullOf(points);
        }
        case ShapeDims::Kind::Mesh: return nullptr;
    }
    return nullptr;
}

JPH::RefConst<JPH::Shape> HeightGridShape(const StaticHeightGrid& g, Vec3 scale) {
    const int n = g.samples;
    if (n < 3 || g.heights.size() != static_cast<size_t>(n) * static_cast<size_t>(n)) return nullptr;
    const bool holes = g.holes.size() == g.heights.size();
    JPH::HeightFieldShapeSettings s;
    s.mOffset = JPH::Vec3(g.offset.x * scale.x, g.offset.y * scale.y, g.offset.z * scale.z);
    s.mScale = JPH::Vec3(g.cell * std::fabs(scale.x), std::fabs(scale.y), g.cell * std::fabs(scale.z));
    s.mSampleCount = static_cast<JPH::uint32>(n);
    s.mBlockSize = n > 8 ? 4 : 2;  // (ブロックが 2 つ以上要る: 点 3 つから)
    s.mHeightSamples.resize(g.heights.size());
    bool any = false;
    for (size_t i = 0; i < g.heights.size(); ++i) {
        const bool hole = (holes && g.holes[i] != 0) || !std::isfinite(g.heights[i]);
        s.mHeightSamples[i] = hole ? JPH::HeightFieldShapeConstants::cNoCollisionValue : g.heights[i];
        any = any || !hole;
    }
    if (!any) return nullptr;
    const size_t cells = static_cast<size_t>(n - 1) * static_cast<size_t>(n - 1);
    if (g.materials.size() == cells) {
        const uint8_t most = *std::max_element(g.materials.begin(), g.materials.end());
        s.mMaterialIndices.assign(g.materials.begin(), g.materials.end());
        const JPH::PhysicsMaterialList& all = GridMaterials();
        s.mMaterials.assign(all.begin(), all.begin() + most + 1);
    }
    // 高さを縮めたときのずれを maxError m 以下に (Jolt の数は格子の中の値: 大きさ Y で割る)。
    // CalculateBitsPerSampleForError は点の数がブロックの倍数だと決めてかかる (65 点だと端のブロックで配列の外を読む:
    // Debug では Jolt の確認で止まり、Release では黙ってごみを読んでいた - 2026-12-04)。Create がするのと同じように、
    // 倍数に切り上げて「当たり無し」で埋めた写しで数える。
    const float maxError = std::max(g.maxError, 1e-5f) / std::max(std::fabs(scale.y), 1e-6f);
    const JPH::uint32 block = s.mBlockSize, count = s.mSampleCount;
    const JPH::uint32 padded = (count + block - 1) / block * block;
    if (padded == count) {
        s.mBitsPerSample = s.CalculateBitsPerSampleForError(maxError);
    } else {
        JPH::HeightFieldShapeSettings p;
        p.mSampleCount = padded;
        p.mBlockSize = block;
        p.mHeightSamples.resize(static_cast<size_t>(padded) * padded, JPH::HeightFieldShapeConstants::cNoCollisionValue);
        for (JPH::uint32 y = 0; y < count; ++y) {
            for (JPH::uint32 x = 0; x < count; ++x) p.mHeightSamples[static_cast<size_t>(y) * padded + x] = s.mHeightSamples[static_cast<size_t>(y) * count + x];
        }
        s.mBitsPerSample = p.CalculateBitsPerSampleForError(maxError);
    }
    const JPH::ShapeSettings::ShapeResult made = s.Create();
    if (made.HasError()) {
        log::Warn("物理: 高さの格子を作れません: {}", made.GetError().c_str());
        return nullptr;
    }
    return made.Get();
}

// 特別な形: 口 static_shapes の形 (すり抜け床・コンベアー・知らせ) と、すり抜け (片側からだけ当たる) のコライダーを持つ物の
// 物体 (docs/ONE_WAY.md 3 章)。ステップの外でだけ書き換える。
struct Surface {
    bool oneWay = false, report = false;
    JPH::Vec3 up = JPH::Vec3::sAxisY();       // 受け止める側 (ワールド、長さ 1。OneWayUpWorld)
    JPH::Vec3 velocity = JPH::Vec3::sZero();  // 表面の速さ (ワールド)
    JPH::BodyID body;                         // この物体 (毎ステップ当たりの覚えを捨てる)
    int owner = 0;
    uint64_t key = 0;
};

// 1 ステップの間に何が触れ、何が離れたか (Jolt がそのジョブのスレッドから呼ぶ)。
class Contacts final : public JPH::ContactListener {
public:
    std::unordered_map<uint32_t, Surface> surfaces;  // 物体ごと
    // 横に運ばない動く物体 (KinematicCarry::Slip)。ステップの外でだけ書き換える。
    std::unordered_set<uint32_t> slipping;
    // 下に降りている物 (PhysicsWorld::DropThrough。エンティティ): すり抜けの形を通り抜ける。ステップの外でだけ書き換える。
    std::unordered_set<int> dropping;

    // すり抜け: 受け止める側から来た (浅くめり込んだ) 物だけを受け止める。
    JPH::ValidateResult OnContactValidate(const JPH::Body& a, const JPH::Body& b, JPH::RVec3Arg, const JPH::CollideShapeResult& r) override {
        if (const Surface* s = Of(a.GetID()); s && s->oneWay && !Solid(*s, a, b, r.mPenetrationAxis.NormalizedOr(JPH::Vec3::sAxisY()), r.mPenetrationDepth)) {
            return JPH::ValidateResult::RejectContact;
        }
        if (const Surface* s = Of(b.GetID()); s && s->oneWay && !Solid(*s, b, a, -r.mPenetrationAxis.NormalizedOr(JPH::Vec3::sAxisY()), r.mPenetrationDepth)) {
            return JPH::ValidateResult::RejectContact;
        }
        return JPH::ValidateResult::AcceptContact;
    }
    void OnContactAdded(const JPH::Body& a, const JPH::Body& b, const JPH::ContactManifold& m, JPH::ContactSettings& settings) override {
        Count(a.GetID(), b.GetID(), +1);
        Belt(a, b, settings);
        Note(a, b, m, true);
        Note(b, a, m, false);
    }
    void OnContactPersisted(const JPH::Body& a, const JPH::Body& b, const JPH::ContactManifold&, JPH::ContactSettings& settings) override { Belt(a, b, settings); }
    // キャラクター (物体ではない) からの知らせ。相手の物体は持たないので、エンティティをそのまま。
    void Report(const StaticContact& c) {
        std::lock_guard lock(mu_);
        for (const StaticContact& r : characterReports_) {
            if (r.owner == c.owner && r.key == c.key && r.other == c.other) return;
        }
        characterReports_.push_back(c);
    }
    void TakeCharacterReports(std::vector<StaticContact>& out) {
        std::lock_guard lock(mu_);
        out.insert(out.end(), characterReports_.begin(), characterReports_.end());
        characterReports_.clear();
    }
    const Surface* Of(JPH::BodyID id) const {
        const auto it = surfaces.find(Key(id));
        return it == surfaces.end() ? nullptr : &it->second;
    }
    void TakeReports(std::vector<StaticContact>& out, std::vector<uint32_t>& others) {
        std::lock_guard lock(mu_);
        out = std::move(reports_);
        others = std::move(reportOthers_);
        reports_.clear();
        reportOthers_.clear();
    }
    void OnContactRemoved(const JPH::SubShapeIDPair& pair) override { Count(pair.GetBody1ID(), pair.GetBody2ID(), -1); }

    size_t Touching() {
        std::lock_guard lock(mu_);
        return touching_.size();
    }
    // 物体の組が、いま触れているか、このステップで触れ始めた・離れたか (Take の前に)。
    bool Knows(uint32_t a, uint32_t b) {
        if (a > b) std::swap(a, b);
        std::lock_guard lock(mu_);
        return touching_.contains({a, b}) || began_.contains({a, b}) || ended_.contains({a, b}) || dozing_.contains({a, b});
    }
    // Update の後、Take の前に。Jolt は物体が眠ると、触れていた組を「離れた」と知らせ、起きるとまた「触れた」と知らせる。
    // それを触れ終わり・触れ始めにしない: 両方とも動いていない (眠った・動かない物) のに離れた組は「眠っている」で覚え、
    // 起きて触れ直したら何も出さない。起きたのに触れ直さなかったら、そこで離れた。`active`: その物体が起きているか。
    void Settle(const std::function<bool(uint32_t)>& active) {
        std::lock_guard lock(mu_);
        for (auto it = began_.begin(); it != began_.end();) it = dozing_.erase(*it) ? began_.erase(it) : std::next(it);
        for (auto it = dozing_.begin(); it != dozing_.end();) {
            if ((active(it->first) || active(it->second)) && !touching_.contains(*it)) {
                ended_.insert(*it);
                it = dozing_.erase(it);
            } else {
                ++it;
            }
        }
        for (auto it = ended_.begin(); it != ended_.end();) {
            if (!active(it->first) && !active(it->second)) {
                dozing_.insert(*it);
                it = ended_.erase(it);
            } else {
                ++it;
            }
        }
    }
    // 前に呼んでから触れ始めた / 触れなくなった (物体ごとの) 組。
    void Take(std::vector<std::pair<uint32_t, uint32_t>>& began, std::vector<std::pair<uint32_t, uint32_t>>& ended) {
        std::lock_guard lock(mu_);
        began.assign(began_.begin(), began_.end());
        ended.assign(ended_.begin(), ended_.end());
        began_.clear();
        ended_.clear();
    }
    // ワールドから消えた物体: それが触れていたものは忘れる (その分の終了は出さない)。
    void Forget(uint32_t body) {
        std::lock_guard lock(mu_);
        std::erase_if(touching_, [&](const auto& kv) { return kv.first.first == body || kv.first.second == body; });
        std::erase_if(began_, [&](const auto& p) { return p.first == body || p.second == body; });
        std::erase_if(ended_, [&](const auto& p) { return p.first == body || p.second == body; });
        std::erase_if(dozing_, [&](const auto& p) { return p.first == body || p.second == body; });
    }

private:
    std::vector<StaticContact> characterReports_;
    // `normal`: 形 (`self`) から相手へ。下に降りている相手は通す。
    bool Solid(const Surface& s, const JPH::Body& self, const JPH::Body& other, JPH::Vec3 normal, float depth) const {
        if (!dropping.empty() && dropping.contains(static_cast<int>(other.GetUserData()))) return false;
        return OneWayBodyAccepts(R(s.up), R(normal), R(other.GetLinearVelocity() - self.GetLinearVelocity()), depth);
    }
    void Belt(const JPH::Body& a, const JPH::Body& b, JPH::ContactSettings& settings) const {
        // Jolt の決まり: 相対の表面の速さ = 物体 2 の表面の速さ - 物体 1 の表面の速さ。
        if (const Surface* s = Of(a.GetID()); s && !s->velocity.IsNearZero()) settings.mRelativeLinearSurfaceVelocity -= s->velocity;
        if (const Surface* s = Of(b.GetID()); s && !s->velocity.IsNearZero()) settings.mRelativeLinearSurfaceVelocity += s->velocity;
        // 横に運ばない動く物体: その表面が物体の動きと逆に動くことにする (摩擦が見る、その物体の動きが 0 になる。
        // 押す・押し上げるのはそのまま: 表面の速さは摩擦にだけ効く)。角の速さは物体 1 の重心から見たもの (Jolt の決まり)。
        if (!slipping.empty()) {
            if (slipping.contains(Key(a.GetID()))) {
                settings.mRelativeLinearSurfaceVelocity += a.GetLinearVelocity();
                settings.mRelativeAngularSurfaceVelocity += a.GetAngularVelocity();
            }
            if (slipping.contains(Key(b.GetID()))) {
                const JPH::Vec3 w = b.GetAngularVelocity();
                settings.mRelativeLinearSurfaceVelocity -= b.GetLinearVelocity() + w.Cross(JPH::Vec3(a.GetCenterOfMassPosition() - b.GetCenterOfMassPosition()));
                settings.mRelativeAngularSurfaceVelocity -= w;
            }
        }
    }
    void Note(const JPH::Body& piece, const JPH::Body& other, const JPH::ContactManifold& m, bool pieceIsFirst) {
        const Surface* s = Of(piece.GetID());
        if (!s || !s->report || m.mRelativeContactPointsOn1.empty()) return;
        const JPH::Vec3 normal = pieceIsFirst ? m.mWorldSpaceNormal : -m.mWorldSpaceNormal;
        const JPH::RVec3 point = pieceIsFirst ? m.GetWorldSpaceContactPointOn1(0) : m.GetWorldSpaceContactPointOn2(0);
        StaticContact c;
        c.owner = s->owner;
        c.key = s->key;
        c.point = {static_cast<float>(point.GetX()), static_cast<float>(point.GetY()), static_cast<float>(point.GetZ())};
        c.normal = {normal.GetX(), normal.GetY(), normal.GetZ()};
        const JPH::RVec3 center = other.GetCenterOfMassPosition();
        c.otherCenter = {static_cast<float>(center.GetX()), static_cast<float>(center.GetY()), static_cast<float>(center.GetZ())};
        c.speed = std::max(0.f, -(other.GetLinearVelocity() - piece.GetLinearVelocity()).Dot(normal));
        std::lock_guard lock(mu_);
        for (size_t i = 0; i < reports_.size(); ++i) {  // (同じ組の何枚もの面は 1 つに)
            if (reportOthers_[i] == Key(other.GetID()) && reports_[i].owner == c.owner && reports_[i].key == c.key) {
                if (c.speed > reports_[i].speed) reports_[i] = c;
                return;
            }
        }
        reports_.push_back(c);
        reportOthers_.push_back(Key(other.GetID()));
    }
    std::vector<StaticContact> reports_;
    std::vector<uint32_t> reportOthers_;  // reports_ と同じ並びの相手の物体
    // 接触はサブ形状 (メッシュの三角形など) の組ごとに来る: 物体の組は、どれかが触れている間は触れている。
    void Count(JPH::BodyID x, JPH::BodyID y, int d) {
        uint32_t a = Key(x), b = Key(y);
        if (a > b) std::swap(a, b);
        std::lock_guard lock(mu_);
        // (知らない組への離れた知らせ - その物体はもう無く、Jolt が後から知らせる - は項目を作らない:
        // 前は 0 の項目がずっと残っていた)
        if (d < 0 && !touching_.contains({a, b})) return;
        int& n = touching_[{a, b}];
        const int before = n;
        n = std::max(0, n + d);
        if (before == 0 && n > 0) {
            if (!ended_.erase({a, b})) began_.insert({a, b});  // (1 ステップの中で離れてまた触れた: 何もしない)
        } else if (before > 0 && n == 0) {
            if (!began_.erase({a, b})) ended_.insert({a, b});
            touching_.erase({a, b});
        }
    }
    std::mutex mu_;
    std::map<std::pair<uint32_t, uint32_t>, int> touching_;
    std::set<std::pair<uint32_t, uint32_t>> began_, ended_;
    std::set<std::pair<uint32_t, uint32_t>> dozing_;  // 眠って Jolt が忘れた、触れている組 (Settle)
};

// キャラクター (CharacterVirtual) と特別な形: すり抜け床・ベルトコンベアー・仕掛けの知らせ・天井に当たった印。
class CharacterSurfaces final : public JPH::CharacterContactListener {
public:
    explicit CharacterSurfaces(Contacts& contacts) : contacts_(contacts) {}
    std::unordered_set<int> hitHead;  // このステップで天井に当たったキャラクター
    // キャラクターの体の形 (エンティティごと。すり抜けの判定が使う)。ステップの外でだけ書き換える。
    std::unordered_map<int, ShapeDims> dims;

    void OnAdjustBodyVelocity(const JPH::CharacterVirtual*, const JPH::Body& body, JPH::Vec3& linear, JPH::Vec3& angular) override {
        // 横に運ばない動く物体: キャラクターから見て上下の動きだけ (エレベーターには乗る)。
        if (contacts_.slipping.contains(Key(body.GetID()))) {
            linear = JPH::Vec3(0, linear.GetY(), 0);
            angular = JPH::Vec3::sZero();
        }
        if (const Surface* s = contacts_.Of(body.GetID())) linear += s->velocity;
    }
    // すり抜け: 体の受け止める側と逆の端 (上向きなら足元) の近くの当たりで、受け止める側へ動いていないときだけ当たる
    // (docs/ONE_WAY.md 3 章)。下に降りているキャラクターは通す。
    bool OnContactValidate(const JPH::CharacterVirtual* ch, const JPH::CharacterContact& c) override {
        const Surface* s = contacts_.Of(c.mBodyB);
        if (!s || !s->oneWay) return true;
        const int entity = static_cast<int>(ch->GetUserData());
        if (!contacts_.dropping.empty() && contacts_.dropping.contains(entity)) return false;
        const auto found = dims.find(entity);
        const ShapeDims d = found != dims.end() ? found->second : DimsOf(Character{});
        const JPH::Quat turn = ch->GetRotation();
        const Vec3 up = R(s->up);
        const Vec3 center = RPoint(ch->GetPosition() + turn * J(d.offset));
        const float lowest = CapsuleLowestAlong(center, R(turn * JPH::Vec3::sAxisY()), d.halfHeight, d.radius, up);
        return OneWayCharacterAccepts(up, R(c.mContactNormal), R(ch->GetLinearVelocity() - c.mLinearVelocity), RPoint(c.mPosition), lowest);
    }
    void OnContactAdded(const JPH::CharacterVirtual* ch, const JPH::CharacterContact& c, JPH::CharacterContactSettings&) override {
        const int entity = static_cast<int>(ch->GetUserData());
        const JPH::Vec3 normal = c.mContactNormal;  // キャラクターへ向く
        if (normal.GetY() < -0.7f) hitHead.insert(entity);
        const Surface* s = contacts_.Of(c.mBodyB);
        if (!s || !s->report) return;
        StaticContact k;
        k.owner = s->owner;
        k.key = s->key;
        k.other = entity;
        k.point = {static_cast<float>(c.mPosition.GetX()), static_cast<float>(c.mPosition.GetY()), static_cast<float>(c.mPosition.GetZ())};
        k.normal = {normal.GetX(), normal.GetY(), normal.GetZ()};
        const JPH::RVec3 center = ch->GetCenterOfMassPosition();
        k.otherCenter = {static_cast<float>(center.GetX()), static_cast<float>(center.GetY()), static_cast<float>(center.GetZ())};
        k.speed = std::max(0.f, -ch->GetLinearVelocity().Dot(normal));
        contacts_.Report(k);
    }

private:
    Contacts& contacts_;
};

// キャラクターは、同じエンティティの物体 (同じ物に付けたコライダー) には当たらない
// (当たると自分の中から押し出され続けて、震えたり浮いたりする)。
class NotOwnBodies final : public JPH::BodyFilter {
public:
    NotOwnBodies(const std::unordered_map<uint32_t, int>& owner, int self) : owner_(owner), self_(self) {}
    bool ShouldCollide(const JPH::BodyID& id) const override {
        const auto o = owner_.find(Key(id));
        return o == owner_.end() || o->second != self_;
    }

private:
    const std::unordered_map<uint32_t, int>& owner_;
    int self_;
};

// 関節でつないだ 2 つはぶつからない (部品「関節」の「つないだ物どうしでぶつかる」が切: docs/PHYSICS_JOINTS.md 3 章)。
// 剛体の物体はどれも、グループ kJointGroup・サブグループ = エンティティの番号を持ち、この 1 つの決まりを共有する。
// Jolt の GroupFilterTable (サブグループの数を先に決める表) の代わりに、外す組 (エンティティの番号の組) を持つ:
// 物体の数が増えても表を作り直さなくてよい。組はステップの外でだけ書き換える (Jolt のジョブのスレッドが読む)。
constexpr JPH::CollisionGroup::GroupID kJointGroup = 1;

class JointPairs final : public JPH::GroupFilter {
public:
    std::unordered_set<uint64_t> apart;  // (小さい方 << 32) | 大きい方

    static uint64_t PairOf(uint32_t a, uint32_t b) { return a < b ? (uint64_t{a} << 32) | b : (uint64_t{b} << 32) | a; }
    bool CanCollide(const JPH::CollisionGroup& a, const JPH::CollisionGroup& b) const override {
        if (apart.empty() || a.GetGroupID() != kJointGroup || b.GetGroupID() != kJointGroup) return true;
        return !apart.contains(PairOf(a.GetSubGroupID(), b.GetSubGroupID()));
    }
};

// 関節が出した、つなぐ点を保つ力積 (N·s。直近のステップの分)。壊れる力と比べる (÷ dt で力)。
float JointImpulse(const JPH::TwoBodyConstraint& c) {
    switch (c.GetSubType()) {
        case JPH::EConstraintSubType::Fixed: return static_cast<const JPH::FixedConstraint&>(c).GetTotalLambdaPosition().Length();
        case JPH::EConstraintSubType::Hinge: return static_cast<const JPH::HingeConstraint&>(c).GetTotalLambdaPosition().Length();
        case JPH::EConstraintSubType::Point: return static_cast<const JPH::PointConstraint&>(c).GetTotalLambdaPosition().Length();
        case JPH::EConstraintSubType::Cone: return static_cast<const JPH::ConeConstraint&>(c).GetTotalLambdaPosition().Length();
        case JPH::EConstraintSubType::Slider: return static_cast<const JPH::SliderConstraint&>(c).GetTotalLambdaPosition().Length();
        case JPH::EConstraintSubType::Distance: return std::fabs(static_cast<const JPH::DistanceConstraint&>(c).GetTotalLambdaPosition());
        default: return 0;
    }
}

constexpr float kDeg = std::numbers::pi_v<float> / 180.f;

// 剛体の「回る速さの上限」(度/秒) を Jolt の値 (ラジアン/秒) に。
float MaxSpinOf(const Rigidbody& rb) { return std::max(rb.maxAngularSpeed, 1.f) * kDeg; }
// 「目標へ動かす」モーターのばね (1 秒に揺れる回数・減衰の比)。Jolt の既定 (2 Hz) だと重さで目標から下がる
// (重力で 9.81 / (2π·2)² ≈ 6 cm)。強さ (力の上限) は部品の「モーターの強さ」。
constexpr float kMotorHz = 8.f, kMotorDamping = 1.f;
// 関節のある島を解く回数 (Jolt の PhysicsSettings の既定は速さ 10・位置 2)。
constexpr JPH::uint kJointVelocitySteps = 30, kJointPositionSteps = 10;

// 制限 (下・上) を Jolt の決まり (下 <= 0 <= 上、`range` の内) に入れる。幅が 0 だと Jolt が困るので少し開ける。
std::pair<float, float> LimitRange(float lo, float hi, float range) {
    if (lo > hi) std::swap(lo, hi);
    lo = std::clamp(lo, -range, 0.f);
    hi = std::clamp(hi, 0.f, range);
    if (hi - lo < 1e-3f) {
        lo = std::max(lo - 1e-3f, -range);
        hi = std::min(hi + 1e-3f, range);
    }
    return {lo, hi};
}

// 速く回る物が姿勢を変えて当たるか調べる相手 (NEXT_DESIGN 12 章の段 2): 自分・はじめから触れている物・トリガー・
// 一緒にぶつからない物 (関節でつないだ)・すり抜けの形は除く。
class SpinOthers final : public JPH::BodyFilter {
public:
    SpinOthers(const JPH::Body& self, const Contacts& contacts) : self_(self.GetID()), group_(self.GetCollisionGroup()), contacts_(contacts) {}
    std::unordered_set<uint32_t> skip;
    bool ShouldCollide(const JPH::BodyID& id) const override { return id != self_ && !skip.contains(Key(id)); }
    bool ShouldCollideLocked(const JPH::Body& body) const override {
        if (body.IsSensor() || !body.GetCollisionGroup().CanCollide(group_)) return false;
        const Surface* s = contacts_.Of(body.GetID());
        return !s || !s->oneWay;
    }

private:
    JPH::BodyID self_;
    JPH::CollisionGroup group_;
    const Contacts& contacts_;
};

// 通り過ぎたトリガー (NEXT_DESIGN 12 章の穴 1): トリガーだけを見る。
// その物体だけ。
class OnlyBody final : public JPH::BodyFilter {
public:
    explicit OnlyBody(JPH::BodyID id) : id_(id) {}
    bool ShouldCollide(const JPH::BodyID& id) const override { return id == id_; }

private:
    JPH::BodyID id_;
};

class SensorsOnly final : public JPH::BodyFilter {
public:
    explicit SensorsOnly(JPH::BodyID self) : self_(self) {}
    bool ShouldCollide(const JPH::BodyID& id) const override { return id != self_; }
    bool ShouldCollideLocked(const JPH::Body& body) const override { return body.IsSensor(); }

private:
    JPH::BodyID self_;
};

}  // namespace

// ------------------------------------------------------------------------------------------------
// 急がない形 (StaticPiece::later) を裏で作る係 (大きな地形の遠い区画: docs/TERRAIN.md 段階 10 の残り)。形の中身 (make) と
// Jolt の形を作業スレッドで作る。物体を足すのは主のスレッド (SyncStatic が Take で受け取る)。頼んだ順に作る。
struct StaticJob {
    std::pair<int, uint64_t> key;
    uint64_t version = 0, scale = 0;
    Vec3 scaleValue{1, 1, 1};
    std::shared_ptr<const StaticGeometry> geometry;
    std::shared_ptr<const StaticMaker> make;
};
struct StaticMade {
    std::pair<int, uint64_t> key;
    uint64_t version = 0, scale = 0;
    std::shared_ptr<const StaticGeometry> geometry;
    JPH::RefConst<JPH::Shape> shape;  // null: 作れなかった (中身が空・形にできない)
};
class StaticBuilder {
public:
    using Shaper = JPH::RefConst<JPH::Shape> (*)(const StaticGeometry&, Vec3);
    explicit StaticBuilder(Shaper shaper) : shaper_(shaper) {}
    StaticBuilder(const StaticBuilder&) = delete;
    StaticBuilder& operator=(const StaticBuilder&) = delete;
    ~StaticBuilder() {
        for (std::jthread& t : threads_) t.request_stop();
        wake_.notify_all();
        threads_.clear();  // (作りかけを待ってから。物理のワールドより先に止まる)
    }
    void Add(StaticJob job) {
        {
            const std::lock_guard lock(mutex_);
            jobs_.push_back(std::move(job));
        }
        if (threads_.empty()) {  // (初めて頼まれたら作る。ゲームを止めないように少しだけ)
            const unsigned count = std::clamp(std::thread::hardware_concurrency() / 4u, 1u, 3u);
            for (unsigned i = 0; i < count; ++i) threads_.emplace_back([this](std::stop_token stop) { Run(stop); });
        }
        wake_.notify_one();
    }
    // できた物 (頼んだ順)。
    std::vector<StaticMade> Take() {
        const std::lock_guard lock(mutex_);
        return std::exchange(done_, {});
    }

private:
    void Run(std::stop_token stop) {
        while (!stop.stop_requested()) {
            StaticJob job;
            {
                std::unique_lock lock(mutex_);
                if (!wake_.wait(lock, stop, [&] { return !jobs_.empty(); })) return;
                job = std::move(jobs_.front());
                jobs_.pop_front();
            }
            StaticMade made{job.key, job.version, job.scale, job.geometry, nullptr};
            if (!made.geometry && job.make) made.geometry = std::make_shared<const StaticGeometry>(job.make->Make());
            if (made.geometry && !made.geometry->Empty()) made.shape = shaper_(*made.geometry, job.scaleValue);
            const std::lock_guard lock(mutex_);
            done_.push_back(std::move(made));
        }
    }
    Shaper shaper_;
    std::mutex mutex_;
    std::condition_variable_any wake_;
    std::deque<StaticJob> jobs_;
    std::vector<StaticMade> done_;
    std::vector<std::jthread> threads_;  // (最後: 先に止めて待つ)
};

struct PhysicsWorld::Impl {
    BroadPhaseLayers bpLayers;
    ObjectVsBroadPhase objectVsBp;
    ObjectPairs pairs;
    Contacts contacts;
    CharacterSurfaces characterSurfaces{contacts};
    JPH::PhysicsSystem system;
    const game_production::AssetAccess* assets = nullptr;
    Vec3 gravityNow{0, 0, 0};  // システムが持っている重力 (違っていれば Step で設定する)
    bool stepped = false;      // Step を 1 回でもした (gravityNow がシーンのもの)
    double stepMs = 0;         // 直近の Update にかかった時間

    struct BodyRec {
        JPH::BodyID id;
        uint64_t settings = 0;           // 何として作ったか (違うと: 作り直す)
        uint64_t shape = 0, numbers = 0;  // その形と数値 (違うと: その場で変える)
        Motion motion = Motion::Static;
        bool flat = false, trigger = false;
        int layer = 0;                // 物の「レイヤー」の番号 (CollisionLayerOf)
        float align = 0;              // 体の上を重力に合わせる速さ (度/秒。0: 合わせない。剛体の部品から)
        Vec3 wrotePosition{0, 0, 0};  // Transform に最後に書いた (または読んだ) 姿勢
        JPH::Quat wroteTurn = JPH::Quat::sIdentity();
        bool seen = false;
        // ヒットストップ (LocalTime.h): 止めている間だけキネマティックにし、そのときの速さを覚えて戻す。
        bool frozen = false;
        JPH::Vec3 keptLinear = JPH::Vec3::sZero(), keptAngular = JPH::Vec3::sZero();
    };
    struct CharRec {
        JPH::Ref<JPH::CharacterVirtual> ch;
        uint64_t settings = 0;
        Character values;
        Vec3 walk{0, 0, 0};    // Move: 欲しい水平方向の速さ
        float jump = 0;        // Jump: 次のステップに頼んだ (0: 無し)
        float launch = 0;      // Launch (ばね): 次のステップに地面に関係なく上へ
        std::optional<float> vertical;  // SetVerticalSpeed: 次のステップの縦の速さ (下向きも)
        bool flat = false;     // 2D (Transform 2D): 平面の中を動く
        int layer = 0;         // 物の「レイヤー」の番号
        Vec3 wrotePosition{0, 0, 0};
        bool seen = false;
        bool upPlaced = false;  // 重力の場で上を一度合わせた (作った最初の刻みは、回る速さに関係なくすぐ合わせる)
    };
    std::unordered_map<int, BodyRec> bodies;   // エンティティごと
    std::unordered_map<int, CharRec> chars;    // エンティティごと
    std::unordered_set<int> frozen;            // このステップでヒットストップ中の物 (剛体とキャラクター。Freeze が作る)

    // ヒットストップ (LocalTime.h。docs/NEXT_DESIGN.md 19-1): 物の速さが 0 の動く剛体はキネマティックにして速さを覚え、
    // 速さが戻ったら動く物に戻して速さも戻す。キャラクターは StepCharacters が動かさない。0 と 1 の間の速さは物理には効かない。
    void Freeze(const Scene& scene) {
        frozen.clear();
        const game_production::LocalTimeReader local(scene);
        JPH::BodyInterface& bi = system.GetBodyInterface();
        for (auto& [id, r] : bodies) {
            const bool stop = local.Any() && r.motion == Motion::Dynamic && local(id) <= 0.f;
            if (stop) frozen.insert(id);
            if (stop == r.frozen) continue;
            if (stop) {
                r.keptLinear = bi.GetLinearVelocity(r.id);
                r.keptAngular = bi.GetAngularVelocity(r.id);
                bi.SetMotionType(r.id, JPH::EMotionType::Kinematic, JPH::EActivation::DontActivate);
                bi.SetLinearAndAngularVelocity(r.id, JPH::Vec3::sZero(), JPH::Vec3::sZero());
            } else {
                bi.SetMotionType(r.id, JPH::EMotionType::Dynamic, JPH::EActivation::Activate);
                bi.SetLinearAndAngularVelocity(r.id, r.keptLinear, r.keptAngular);
            }
            r.frozen = stop;
        }
        if (!local.Any()) return;
        for (const auto& [id, c] : chars) {
            if (local(id) <= 0.f) frozen.insert(id);
        }
    }
    std::unordered_map<uint32_t, int> owner;   // 物体 (Key) -> エンティティ (キャラクターの内側の物体も)
    // ほかのプラグインの動かない形の材質の名前 (StaticGeometry::materialNames。物体 (Key) ごと。名前の無い物体は入れない)。
    std::unordered_map<uint32_t, std::vector<std::string>> materialNames;
    std::unordered_set<uint32_t> triggers;     // トリガーである物体
    struct MeshEntry {
        JPH::RefConst<JPH::Shape> shape;  // null: 読めない (1 度だけ知らせる)
    };
    std::unordered_map<std::string, MeshEntry> meshes;  // メッシュコライダーのモデル、アセット ID ごと
    // その場で作った形の当たり (MadeMesh::physics に入れる): 凸包・三角形・両面の三角形。
    struct MadeShapes {
        JPH::RefConst<JPH::Shape> shape[3];
        bool tried[3] = {};
    };
    game_x_3d::MadeMeshes* madeMeshes = nullptr;  // 今のシーンのその場で作った形 (SyncAll / SyncOne が決める。無い: null)
    std::unordered_set<int> told;                       // 知らせたエンティティ (1 つにつき 1 度)
    std::unordered_map<int, KinematicCarry> carries;    // SetKinematicCarry (無い: Friction)。エンティティごと
    std::unordered_map<int, float> dropTimers;          // DropThrough: すり抜けの形を通り抜ける残りの時間 (秒)。エンティティごと
    // ほかのプラグインの動かない形 (口 static_shapes): 持ち主・鍵ごとの物体。
    struct StaticRec {
        JPH::BodyID id;
        uint64_t version = 0, scale = 0;
        Vec3 position{0, 0, 0};
        JPH::Quat turn = JPH::Quat::sIdentity();
        bool seen = false;
        bool oneWay = false;    // 形のすり抜け (回したら受け止める側も回す)
        Vec2 oneWayUp{0, 1};
        int layer = 0;          // 持ち主の「レイヤー」の番号
    };
    std::map<std::pair<int, uint64_t>, StaticRec> statics;
    // 形を作れなかった区画 (同じ鍵): 版か大きさが変わるまで試し直さない (2026-12-04: statics に入らないので、
    // 固定ステップごとに作り直しを試み、そのたびに警告を出していた。全部が穴の区画も毎回高さを詰め直していた)。
    struct StaticFailed {
        uint64_t version = 0, scale = 0;
        bool seen = false;
    };
    std::map<std::pair<int, uint64_t>, StaticFailed> staticsFailed;
    // 裏に頼んだ急がない形 (StaticPiece::later): 待っている版。できた物がこの版と違えば捨てる。
    struct StaticQueued {
        uint64_t version = 0, scale = 0;
        bool asked = false, seen = false;
    };
    std::map<std::pair<int, uint64_t>, StaticQueued> staticsQueued;
    StaticBuilder staticBuilder{&StaticShapeOf};
    std::vector<std::unique_ptr<StaticShapeSource>> sources;
    bool sourcesMade = false;
    std::vector<StaticContact> reports;  // このステップの知らせ

    // 関節 (部品「関節」ごと: (エンティティ, その物の何番目の関節か))。
    struct JointRec {
        JPH::Ref<JPH::TwoBodyConstraint> c;   // 物体 1 = 相手 (世界: Body::sFixedToWorld)、物体 2 = この物
        JPH::BodyID self, other;              // other: 無効 = 世界
        int otherEntity = 0;                  // 0: 世界
        bool ballAsHinge = false;             // 2D の玉の関節 (平面ではヒンジと同じ)
        bool apart = false;                   // つないだ 2 つはぶつからない
        float startLength = 0;                // ばね: Play の始めの 2 つの点の距離
        uint64_t made = 0, live = 0;          // 作った時の値 (違うと: 作り直す) / その場で変える値
        bool seen = false;
    };
    std::map<std::pair<int, int>, JointRec> joints;
    std::set<std::pair<int, int>> jointsTold;  // 作らない理由を知らせた関節 (1 つにつき 1 度)
    std::vector<int> jointOwners;              // 直近の SyncAll で見つけた、部品「関節」を持つ物
    JPH::Ref<JointPairs> jointPairs;           // (Impl() で作る: Jolt の準備の後)
    bool toldJoints = false;                   // (初めて作ったことを 1 度だけコンソールに)

    // ほかのプラグインが物体に付けた拘束 (JoltAccess::Attach: 乗り物の VehicleConstraint)。物体を消す・作り直す前に外す。
    struct Attachment {
        int entity = 0;
        JPH::Ref<JPH::Constraint> c;
        JPH::PhysicsStepListener* listener = nullptr;
    };
    std::vector<Attachment> attached;
    // ほかのプラグインの片付け (JoltAccess::OnClose: ラグドールの体)。Jolt の世界を消す前に呼ぶ。
    std::vector<std::pair<uint64_t, std::function<void()>>> closers;
    uint64_t nextCloser = 1;
    void Detach(Attachment& a) {
        if (a.listener) system.RemoveStepListener(a.listener);
        system.RemoveConstraint(a.c);
    }
    void DetachOn(int entity) {
        for (Attachment& a : attached) {
            if (a.entity == entity) Detach(a);
        }
        std::erase_if(attached, [&](const Attachment& a) { return a.entity == entity; });
    }

    Impl() {
        JoltOnce();
        system.Init(65536, 0, 65536, 20480, bpLayers, objectVsBp, pairs);
        system.SetContactListener(&contacts);
        system.SetGravity(JPH::Vec3::sZero());  // `gravityNow` の通り (Step がゲームのものに設定する)
        jointPairs = new JointPairs();
    }
    ~Impl() {
        // (呼んだ先が Forget しても崩れないように、写してから呼ぶ)
        for (auto closing = std::exchange(closers, {}); auto& [key, release] : closing) {
            if (release) release();
        }
        for (Attachment& a : attached) Detach(a);
        attached.clear();
        for (auto& [k, j] : joints) system.RemoveConstraint(j.c);  // (関節は物体より先に: 物体を指している)
        joints.clear();
        JPH::BodyInterface& bi = system.GetBodyInterface();
        for (auto& [e, b] : bodies) {
            bi.RemoveBody(b.id);
            bi.DestroyBody(b.id);
        }
        chars.clear();  // (その内側の物体も一緒に消える)
        for (auto& [k, s] : statics) {
            bi.RemoveBody(s.id);
            bi.DestroyBody(s.id);
        }
    }

    void TellOnce(int entity, const std::string& text) {
        if (told.insert(entity).second) log::Warn("物理: {}", text);
    }

    // --- 当たる相手を選ぶ (CollisionLayers.h) ------------------------------------------------------
    std::vector<std::string> layerNames;   // ゲームの設定の「レイヤー」
    CollisionLayers layerPairs;            // 当たらない組
    bool toldLayers = false;               // 32 番からのレイヤーを知らせた
    std::unordered_set<uint32_t> foreign;  // ほかのプラグインの物体 (JoltAccess::Own: ラグドールの体)

    int LayerOf(const SceneEntity& e) const { return e.data.layer.empty() ? 0 : CollisionLayerOf(layerNames, e.data.layer); }
    int LayerOf(const Scene& scene, int entity) const {
        const SceneEntity* e = scene.Find(entity);
        return e ? LayerOf(*e) : 0;
    }

    void SetLayers(const std::vector<std::string>& names, const CollisionLayers& pairsNow) {
        auto same = [](const LayerPair& a, const LayerPair& b) { return a.a == b.a && a.b == b.b; };
        if (names == layerNames && std::equal(pairsNow.apart.begin(), pairsNow.apart.end(), layerPairs.apart.begin(), layerPairs.apart.end(), same)) return;
        layerNames = names;
        layerPairs = pairsNow;
        if (names.size() >= static_cast<size_t>(kMaxLayers) && !toldLayers) {
            toldLayers = true;
            log::Warn("物理: 当たる相手を選べるレイヤーは 31 個までです (32 番目の「{}」からは既定のレイヤーと同じに当たります)", names[kMaxLayers - 1]);
        }
        const CollisionTable table = MakeCollisionTable(layerNames, layerPairs);
        if (table == pairs.table) return;
        pairs.table = table;
        // 眠っている物は当たりを調べ直さない: 起こす (乗っていた床を通り抜けるようになった …)。
        JPH::BodyInterface& bi = system.GetBodyInterface();
        for (const auto& [key, entity] : owner) {
            const JPH::BodyID id(key);
            if (bi.IsAdded(id) && bi.GetMotionType(id) != JPH::EMotionType::Static) bi.ActivateBody(id);
        }
    }

    // 物体のレイヤーを差し替える (Play 中に rm::Entity::SetLayer・インスペクター)。乗っていた物・乗られていた物も起こす。
    void SetBodyLayer(JPH::BodyID id, int layer) {
        JPH::BodyInterface& bi = system.GetBodyInterface();
        bi.SetObjectLayer(id, Layer::Of(layer, Layer::Moving(bi.GetObjectLayer(id))));
        if (!bi.IsAdded(id)) return;
        JPH::AABox around = bi.GetTransformedShape(id).GetWorldSpaceBounds();
        around.ExpandBy(JPH::Vec3::sReplicate(0.05f));
        bi.ActivateBodiesInAABox(around, {}, {});
    }

    // --- 形 -------------------------------------------------------------------------------
    // エンティティのメッシュ (モデルか、ファイル無しの形: Shapes.h の MeshOf) の当たりの形。`hull`: それを包む凸の
    // 形 (凸包。動く物: Jolt の三角形のメッシュは動かない物だけ - 2026-11-26)。`twoSided`: 三角形を裏返したものも足す
    // (裏からも当たる。Jolt は三角形の裏を見ない: NEXT_DESIGN 12 章の穴 2)。作ったものは覚えておく。
    JPH::RefConst<JPH::Shape> MeshShapeOf(const SceneEntity& e, bool hull, bool twoSided) {
        const MeshSource src = MeshOf(e);
        // Play の中でその場で作った形 (斬ったかけら: ゲーム制作 × 3D の MadeMeshes.h)。当たりは形と一緒に持つ (形が捨てられると
        // 一緒に消える)。無くなっていれば、いつもの形やモデルで。
        if (game_x_3d::MadeMesh* m = src.present && src.made != 0 && madeMeshes ? madeMeshes->Find(src.made) : nullptr; m && m->mesh) {
            if (!m->physics) m->physics = std::make_shared<MadeShapes>();
            MadeShapes& shapes = *static_cast<MadeShapes*>(m->physics.get());
            const int slot = hull ? 0 : twoSided ? 2 : 1;
            if (!shapes.tried[slot]) {
                shapes.tried[slot] = true;
                shapes.shape[slot] = m->mesh->indices.size() >= 3 ? ShapeFromMesh(*m->mesh, hull, twoSided, std::format("斬ったかけら {}", src.made)) : nullptr;
            }
            return shapes.shape[slot];
        }
        if (!src.present || (!src.primitive && src.model.Empty())) return nullptr;
        if (src.primitive == space3d::Shape::Arch) {
            // アーチ: 動く物も動かない物も、かけらの寄せ集め (凸包にするとくぐれなくなる。2026-12-11)。
            auto [it, first] = meshes.try_emplace(std::format("アーチ {} {}", std::lround(src.arch.thickness * 100.f), src.arch.segments));
            if (first) it->second.shape = ArchShape(src.arch);
            return it->second.shape;
        }
        const std::string what = src.primitive ? std::format("形 {}", static_cast<int>(*src.primitive)) : src.model.guid;
        auto [it, first] = meshes.try_emplace(what + (hull ? " (凸包)" : twoSided ? " (両面)" : ""));
        if (!first) return it->second.shape;
        std::string err;
        std::optional<space3d::MeshData> mesh;
        if (src.primitive) {
            mesh = space3d::ShapeMesh(*src.primitive);
        } else {
            if (assets && assets->file) {
                if (const auto file = assets->file(src.model); !file.empty()) mesh = space3d::LoadMeshFile(file, &err);
            }
            if (!mesh && assets && assets->bytes) {
                if (const auto bytes = assets->bytes(src.model)) mesh = space3d::ReadBakedMesh(*bytes, &err);
            }
        }
        if (!mesh && !src.primitive && !assets) {
            // アセットをまだ読めない (最初の Step の前にスクリプトが力を加えた・動かした): 「無い」と覚えない。
            // 次に聞かれたときにもう一度読む (覚えてしまい、その Play の間ずっと形が無かった - 2026-12-04)。
            meshes.erase(it);
            return nullptr;
        }
        if (!mesh || mesh->indices.size() < 3) {
            log::Warn("物理: メッシュのコライダーのモデルを読めません ({}): {}", what, err.empty() ? std::string("モデルがありません") : err);
            return nullptr;
        }
        it->second.shape = ShapeFromMesh(*mesh, hull, twoSided, what);
        return it->second.shape;
    }

    // 形 `mesh` の当たり: `hull` は包む凸の形 (薄すぎる・平ら: 囲む箱)、ほかは三角形のまま (`twoSided`: 裏返しも)。
    // 作れない: null (知らせる)。
    static JPH::RefConst<JPH::Shape> ShapeFromMesh(const space3d::MeshData& meshData, bool hull, bool twoSided, const std::string& what) {
        const space3d::MeshData* mesh = &meshData;
        if (hull) {
            JPH::Array<JPH::Vec3> points;
            points.reserve(mesh->vertices.size());
            Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
            for (const auto& v : mesh->vertices) {
                points.push_back(JPH::Vec3(v.position.x, v.position.y, v.position.z));
                lo = {std::min(lo.x, v.position.x), std::min(lo.y, v.position.y), std::min(lo.z, v.position.z)};
                hi = {std::max(hi.x, v.position.x), std::max(hi.y, v.position.y), std::max(hi.z, v.position.z)};
            }
            const float extent = std::min({hi.x - lo.x, hi.y - lo.y, hi.z - lo.z});
            JPH::ConvexHullShapeSettings settings(points, std::min(JPH::cDefaultConvexRadius, std::max(extent, 0.f) * 0.25f));
            const JPH::ShapeSettings::ShapeResult made = settings.Create();
            // (つぶれた凸包 = 内側の半径がほぼ 0: すり抜け防止が使えない。厚さに下限のある箱にする: NEXT_DESIGN 12 章の穴 3)
            if (!made.HasError() && made.Get()->GetInnerRadius() >= kMinThickness) {
                return made.Get();
            }
            // 平ら (平面) などで凸の形にできない・薄すぎる: それを囲む箱で当てる (薄くても 0.02)。
            log::Info("物理: メッシュ ({}) を包む凸の形を作れないので、囲む箱で当てます: {}", what, made.HasError() ? made.GetError().c_str() : "薄すぎます");
            const Vec3 half{std::max((hi.x - lo.x) * 0.5f, 0.01f), std::max((hi.y - lo.y) * 0.5f, 0.01f), std::max((hi.z - lo.z) * 0.5f, 0.01f)};
            const Vec3 center{(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f};
            JPH::RefConst<JPH::Shape> box = new JPH::BoxShape(J(half), std::min({half.x, half.y, half.z, JPH::cDefaultConvexRadius}) * 0.5f);
            return new JPH::RotatedTranslatedShape(J(center), JPH::Quat::sIdentity(), box);
        }
        JPH::VertexList vertices;
        vertices.reserve(mesh->vertices.size());
        for (const auto& v : mesh->vertices) vertices.push_back(JPH::Float3(v.position.x, v.position.y, v.position.z));
        JPH::IndexedTriangleList triangles;
        for (size_t i = 0; i + 2 < mesh->indices.size(); i += 3) {
            triangles.push_back(JPH::IndexedTriangle(mesh->indices[i], mesh->indices[i + 1], mesh->indices[i + 2], 0));
            // 裏返した三角形 (Jolt の重なりの掃除は向きの違う三角形を同じと見ない: 残る)。
            if (twoSided) triangles.push_back(JPH::IndexedTriangle(mesh->indices[i], mesh->indices[i + 2], mesh->indices[i + 1], 0));
        }
        JPH::MeshShapeSettings settings(std::move(vertices), std::move(triangles));
        const JPH::ShapeSettings::ShapeResult made = settings.Create();
        if (made.HasError()) {
            log::Warn("物理: メッシュのコライダーを作れません ({}): {}", what, made.GetError().c_str());
            return nullptr;
        }
        return made.Get();
    }

    JPH::RefConst<JPH::Shape> ShapeOf(const ShapeDims& d, const SceneEntity& e, bool hull, bool twoSided) {
        JPH::RefConst<JPH::Shape> s;
        switch (d.kind) {
            case ShapeDims::Kind::Mesh: {
                JPH::RefConst<JPH::Shape> mesh = MeshShapeOf(e, hull, twoSided);
                if (!mesh) return nullptr;
                const Vec3 k = d.meshScale;
                s = std::fabs(k.x - 1) + std::fabs(k.y - 1) + std::fabs(k.z - 1) < 1e-5f ? mesh
                                                                                           : JPH::RefConst<JPH::Shape>(new JPH::ScaledShape(mesh, J(k)));
                break;
            }
            default:
                s = PlainShapeOf(d);
                if (!s) return nullptr;
                break;
        }
        if (d.offset.x != 0 || d.offset.y != 0 || d.offset.z != 0) s = new JPH::RotatedTranslatedShape(J(d.offset), JPH::Quat::sIdentity(), s);
        return s;
    }

    // --- 物体 --------------------------------------------------------------------------------
    void Remove(int entity) {
        const auto it = bodies.find(entity);
        if (it == bodies.end()) return;
        RemoveJointsOn(it->second.id);  // (関節は物体を指している: 物体より先に外す。次の SyncJoints が新しい物体で作り直す)
        DetachOn(entity);               // (ほかのプラグインの拘束も。付けた側が新しい物体で付け直す)
        JPH::BodyInterface& bi = system.GetBodyInterface();
        bi.RemoveBody(it->second.id);
        bi.DestroyBody(it->second.id);
        contacts.Forget(Key(it->second.id));
        contacts.slipping.erase(Key(it->second.id));
        contacts.surfaces.erase(Key(it->second.id));
        owner.erase(Key(it->second.id));
        triggers.erase(Key(it->second.id));
        bodies.erase(it);
    }

    void RemoveCharacter(int entity) {
        const auto it = chars.find(entity);
        if (it == chars.end()) return;
        const JPH::BodyID inner = it->second.ch->GetInnerBodyID();
        if (!inner.IsInvalid()) {
            contacts.Forget(Key(inner));
            owner.erase(Key(inner));
        }
        characterSurfaces.dims.erase(entity);
        chars.erase(it);
    }

    // すり抜け (片側からだけ当たる) のコライダーを持つ物の物体の Surface を、今の向きで作る / 直す / 消す。トリガーは無視。
    // 毎ステップ (物と一緒に回る: 動く物は前のステップの終わりの向き = 物体の向き)。
    void SyncOneWay(int entity, JPH::BodyID body, const EntityPlace& place, const Collider* c3, const Collider2D* c2, bool trigger) {
        const bool oneWay = !trigger && (c3 ? c3->oneWay : c2 && c2->oneWay);
        if (!oneWay) {
            if (!contacts.surfaces.empty()) contacts.surfaces.erase(Key(body));
            return;
        }
        const JointFrame frame = JointFrameOf(place);
        Surface& f = contacts.surfaces[Key(body)];
        f.oneWay = true;
        f.body = body;
        f.owner = entity;
        f.up = J(c3 ? OneWayUpWorld(frame, c3->oneWayUp) : OneWayUpWorld(frame, c2->oneWayUp));
    }

    // `e` の物体を、`place` に作る / 保つ / 動かす。`created`: 作った物体を数える (たくさん作ったら
    // ブロードフェーズを整える)。false: 物体が無い (コライダーが無い; まだ読めないメッシュ)。
    bool Sync(SceneEntity& e, const EntityPlace& place, float dt, int* created) {
        const int id = e.data.id;
        const Component* cc = e.FindComponent(reflect::TypeOf<Collider>().name);
        const Component* cc2 = e.FindComponent(reflect::TypeOf<Collider2D>().name);
        const bool flat = place.flat;
        const Collider* c3 = !flat && cc && cc->Known() ? static_cast<const Collider*>(cc->value.Get()) : nullptr;
        const Collider2D* c2 = flat && cc2 && cc2->Known() ? static_cast<const Collider2D*>(cc2->value.Get()) : nullptr;
        if (!c3 && !c2) {
            Remove(id);
            return false;
        }
        const Component* rbc = e.FindComponent(reflect::TypeOf<Rigidbody>().name);
        const Rigidbody* rb = rbc && rbc->Known() ? static_cast<const Rigidbody*>(rbc->value.Get()) : nullptr;
        const Pose pose = flat ? PoseOf(place.world2) : PoseOf(place.world3);
        const ShapeDims dims = c3 ? DimsOf(*c3, pose.scale) : DimsOf(*c2, pose.scale, &e);
        if (NoShape(dims)) {  // (図形に合わせるのに図形が無い・面積の無い多角形: 物体なし)
            Remove(id);
            return false;
        }
        const bool trigger = c3 ? c3->trigger : c2->trigger;
        const Motion motion = rb ? rb->motion : Motion::Static;
        const int layer = LayerOf(e);
        // メッシュのコライダー: 動かない物は三角形のまま、動く物 (キネマティックも) はそれを包む凸の形 (2026-11-26。
        // 前は動かない物として扱っていた)。
        const bool hull = dims.kind == ShapeDims::Kind::Mesh && motion != Motion::Static;
        // 両面で当たる: 三角形のまま当てる物 (動かない物のメッシュ) だけ。
        const bool twoSided = dims.kind == ShapeDims::Kind::Mesh && !hull && c3 && c3->doubleSided;
        // 物体を作り直す条件 (別の種類の物体) / そのまま変える部分 - 形と数値 (2026-11-19: 前は、どんな変更でも
        // 作り直していた: OnHit / OnTriggerEnter が終了なしにまた来て、動く物体が止まった)。
        Fingerprint fp;
        fp.Add(flat).Add(trigger).Add(static_cast<int>(motion));
        Fingerprint shapeFp;
        shapeFp.Add(static_cast<int>(dims.kind)).Add(dims.half).Add(dims.radius).Add(dims.halfHeight).Add(dims.offset).Add(dims.meshScale);
        shapeFp.Add(dims.ellipse);
        for (const Vec2& p : dims.polygon) shapeFp.Add(p.x).Add(p.y);
        if (dims.kind == ShapeDims::Kind::Mesh) {
            const MeshSource src = MeshOf(e);
            shapeFp.Add(src.model.guid).Add(src.primitive ? static_cast<int>(*src.primitive) : -1).Add(hull).Add(twoSided).Add(src.made);
            shapeFp.Add(src.arch.thickness).Add(src.arch.segments);
        }
        Fingerprint numbersFp;
        if (rb) numbersFp.Add(rb->mass).Add(rb->friction).Add(rb->bounciness).Add(rb->gravityScale).Add(rb->lockRotationX).Add(rb->lockRotationY).Add(rb->lockRotationZ);
        if (rb) numbersFp.Add(rb->maxAngularSpeed);
        // 平面では: X、Y と Z まわりの回転だけ。3D では: 固定していない回転。
        JPH::EAllowedDOFs dofs = flat ? (JPH::EAllowedDOFs::TranslationX | JPH::EAllowedDOFs::TranslationY | JPH::EAllowedDOFs::RotationZ)
                                      : JPH::EAllowedDOFs::All;
        if (rb && rb->lockRotationX) dofs = dofs & ~JPH::EAllowedDOFs::RotationX;
        if (rb && rb->lockRotationY) dofs = dofs & ~JPH::EAllowedDOFs::RotationY;
        if (rb && rb->lockRotationZ) dofs = dofs & ~JPH::EAllowedDOFs::RotationZ;
        JPH::BodyInterface& bi = system.GetBodyInterface();
        const JPH::RVec3 position = J(pose.position);
        const JPH::Quat turn = QuatOf(pose.turn);
        auto found = bodies.find(id);
        if (found != bodies.end() && found->second.settings != fp.h) {
            Remove(id);
            found = bodies.end();
        }
        if (found == bodies.end()) {
            JPH::RefConst<JPH::Shape> shape = ShapeOf(dims, e, hull, twoSided);
            if (!shape) return false;
            // 何も動かさないトリガーはキネマティックにする (動かないものも見える)。
            const JPH::EMotionType type = motion == Motion::Dynamic   ? JPH::EMotionType::Dynamic
                                          : motion == Motion::Kinematic || trigger ? JPH::EMotionType::Kinematic
                                                                                   : JPH::EMotionType::Static;
            JPH::BodyCreationSettings s(shape, position, turn, type, Layer::Of(layer, type != JPH::EMotionType::Static));
            s.mUserData = static_cast<JPH::uint64>(id);
            s.mIsSensor = trigger;
            s.mCollideKinematicVsNonDynamic = trigger;
            s.mFriction = rb ? rb->friction : 0.5f;
            s.mRestitution = rb ? rb->bounciness : 0.f;
            s.mGravityFactor = rb ? rb->gravityScale : 1.f;
            // 関節でつないだ物どうしを外す決まり (JointPairs)。サブグループはエンティティの番号。
            s.mCollisionGroup = JPH::CollisionGroup(jointPairs, kJointGroup, static_cast<JPH::CollisionGroup::SubGroupID>(id));
            if (type == JPH::EMotionType::Dynamic) {
                s.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
                s.mMassPropertiesOverride.mMass = std::max(rb->mass, 0.001f);
                s.mMaxAngularVelocity = MaxSpinOf(*rb);
                // 速いもの (弾) は壁を抜けない (LinearCast)。ただし形の内側の半径が 0 の物は Jolt がこれを扱えない (Debug では
                // Jolt の確認で止まっていた: 2026-11-26) ので、ふつうの動き (Discrete) にする。2026-12-10 から、円錐は先を丸め、
                // つぶれた凸包は箱にするので (NEXT_DESIGN 12 章の穴 3)、動く物でここに来る形はもう無い (念のため残す)。
                s.mMotionQuality = shape->GetInnerRadius() > 0.f ? JPH::EMotionQuality::LinearCast : JPH::EMotionQuality::Discrete;
            }
            if (type == JPH::EMotionType::Dynamic) s.mAllowedDOFs = dofs;
            const JPH::BodyID body = bi.CreateAndAddBody(s, type == JPH::EMotionType::Static ? JPH::EActivation::DontActivate : JPH::EActivation::Activate);
            if (body.IsInvalid()) {
                TellOnce(id, "物の数が多すぎて体を作れません (65536 まで)");
                return false;
            }
            BodyRec r;
            r.id = body;
            r.settings = fp.h;
            r.shape = shapeFp.h;
            r.numbers = numbersFp.h;
            r.motion = motion;
            r.flat = flat;
            r.trigger = trigger;
            r.layer = layer;
            r.wrotePosition = pose.position;
            r.wroteTurn = turn;
            owner[Key(body)] = id;
            if (trigger) triggers.insert(Key(body));
            found = bodies.emplace(id, r).first;
            if (created) ++*created;
        }
        BodyRec& r = found->second;
        r.seen = true;
        if (r.layer != layer) {
            SetBodyLayer(r.id, layer);
            r.layer = layer;
        }
        r.align = rb && rb->alignToGravity ? std::max(rb->alignSpeed, 1.f) : 0.f;
        // 形か数値が変わった (脈打つ大きさ、再生中に設定した摩擦): その場で変える - 触れているものと
        // 動き方はそのまま。
        if (r.shape != shapeFp.h) {
            JPH::RefConst<JPH::Shape> shape = ShapeOf(dims, e, hull, twoSided);
            if (!shape) {
                Remove(id);
                return false;
            }
            bi.SetShape(r.id, shape, true, r.motion == Motion::Static ? JPH::EActivation::DontActivate : JPH::EActivation::Activate);
            r.shape = shapeFp.h;
            r.numbers = ~numbersFp.h;  // (質量はいまは形のもの: 下でもう一度設定する)
        }
        if (r.numbers != numbersFp.h) {
            bi.SetFriction(r.id, rb ? rb->friction : 0.5f);
            bi.SetRestitution(r.id, rb ? rb->bounciness : 0.f);
            bi.SetGravityFactor(r.id, rb ? rb->gravityScale : 1.f);
            if (rb && bi.GetMotionType(r.id) == JPH::EMotionType::Dynamic) {
                JPH::BodyLockWrite lock(system.GetBodyLockInterface(), r.id);
                if (lock.Succeeded()) {
                    JPH::Body& body = lock.GetBody();
                    JPH::MassProperties mass = body.GetShape()->GetMassProperties();
                    mass.ScaleToMass(std::max(rb->mass, 0.001f));
                    body.GetMotionProperties()->SetMassProperties(dofs, mass);
                    body.GetMotionProperties()->SetMaxAngularVelocity(MaxSpinOf(*rb));
                }
            }
            r.numbers = numbersFp.h;
        }
        // Transform がいま言っている所: スクリプト (またはインスペクター) が動かした -> 物体をそこへ動かす。
        // (Transform は、角度を通る間の float のノイズの範囲で、書いたものをそのまま持つ)
        const bool moved = std::fabs(pose.position.x - r.wrotePosition.x) + std::fabs(pose.position.y - r.wrotePosition.y) +
                               std::fabs(pose.position.z - r.wrotePosition.z) > 1e-4f ||
                           std::fabs(turn.Dot(r.wroteTurn)) < 1 - 1e-5f;
        const bool kinematic = bi.GetMotionType(r.id) == JPH::EMotionType::Kinematic;
        // 動く床の運び方 (SetKinematicCarry。トリガーは何も運ばない: そのまま)。
        const auto carry = kinematic && !trigger ? carries.find(id) : carries.end();
        const KinematicCarry how = carry != carries.end() ? carry->second : KinematicCarry::Friction;
        if (how == KinematicCarry::Slip) {
            contacts.slipping.insert(Key(r.id));
        } else if (!contacts.slipping.empty()) {
            contacts.slipping.erase(Key(r.id));
        }
        if (kinematic && dt > 0 && how != KinematicCarry::Place) {
            bi.MoveKinematic(r.id, position, turn, dt);  // ステップの間に動かす (道をふさぐものを押す)
        } else if (moved) {
            bi.SetPositionAndRotation(r.id, position, turn, r.motion == Motion::Static ? JPH::EActivation::DontActivate : JPH::EActivation::Activate);
        }
        if (how == KinematicCarry::Place && dt > 0 &&
            (!bi.GetLinearVelocity(r.id).IsNearZero(0) || !bi.GetAngularVelocity(r.id).IsNearZero(0))) {
            bi.SetLinearAndAngularVelocity(r.id, JPH::Vec3::sZero(), JPH::Vec3::sZero());  // (前に MoveKinematic で持った速さ: 上の物を運ばないように)
        }
        r.wrotePosition = pose.position;
        r.wroteTurn = turn;
        SyncOneWay(id, r.id, place, c3, c2, trigger);
        return true;
    }

    void SyncCharacter(SceneEntity& e, const EntityPlace& place) {
        const int id = e.data.id;
        const Component* cc = e.FindComponent(reflect::TypeOf<Character>().name);
        if (!cc || !cc->Known()) {
            RemoveCharacter(id);
            return;
        }
        const Character& c = *static_cast<const Character*>(cc->value.Get());
        Fingerprint fp;
        fp.Add(c.radius).Add(c.height).Add(c.maxSlope).Add(c.stepHeight).Add(c.mass).Add(place.flat);
        const Pose pose = place.flat ? PoseOf(place.world2) : PoseOf(place.world3);
        auto found = chars.find(id);
        if (found != chars.end() && found->second.settings != fp.h) {
            RemoveCharacter(id);
            found = chars.end();
        }
        if (found == chars.end()) {
            const ShapeDims d = DimsOf(c);
            JPH::RefConst<JPH::Shape> capsule = new JPH::RotatedTranslatedShape(J(d.offset), JPH::Quat::sIdentity(), new JPH::CapsuleShape(d.halfHeight, d.radius));
            JPH::CharacterVirtualSettings s;
            s.mShape = capsule;
            s.mInnerBodyShape = capsule;  // 他のもの (弾、トリガー) が出会う物体
            s.mInnerBodyLayer = Layer::Of(LayerOf(e), true);
            s.mMaxSlopeAngle = JPH::DegreesToRadians(std::clamp(c.maxSlope, 0.f, 89.f));
            s.mMass = std::max(c.mass, 0.1f);
            s.mSupportingVolume = JPH::Plane(JPH::Vec3::sAxisY(), -d.radius);  // 下の球が立つ
            CharRec r;
            r.ch = new JPH::CharacterVirtual(&s, J(pose.position), JPH::Quat::sIdentity(), static_cast<JPH::uint64>(id), &system);
            r.settings = fp.h;
            r.flat = place.flat;
            r.layer = LayerOf(e);
            r.wrotePosition = pose.position;
            r.ch->SetListener(&characterSurfaces);
            const JPH::BodyID inner = r.ch->GetInnerBodyID();
            if (!inner.IsInvalid()) owner[Key(inner)] = id;
            characterSurfaces.dims[id] = d;
            found = chars.emplace(id, std::move(r)).first;
        }
        CharRec& r = found->second;
        r.values = c;
        r.seen = true;
        if (const int layer = LayerOf(e); r.layer != layer) {
            if (const JPH::BodyID inner = r.ch->GetInnerBodyID(); !inner.IsInvalid()) SetBodyLayer(inner, layer);
            r.layer = layer;
        }
        const Vec3 p = pose.position;
        if (std::fabs(p.x - r.wrotePosition.x) + std::fabs(p.y - r.wrotePosition.y) + std::fabs(p.z - r.wrotePosition.z) > 1e-4f) {
            r.ch->SetPosition(J(p));  // スクリプトがどこかに置いた
        }
    }

    // --- ほかのプラグインの動かない形 (口 static_shapes) -------------------------------------------------
    void RemoveStatic(std::map<std::pair<int, uint64_t>, StaticRec>::iterator it) {
        JPH::BodyInterface& bi = system.GetBodyInterface();
        bi.RemoveBody(it->second.id);
        bi.DestroyBody(it->second.id);
        contacts.Forget(Key(it->second.id));
        contacts.surfaces.erase(Key(it->second.id));
        owner.erase(Key(it->second.id));
        materialNames.erase(Key(it->second.id));
        statics.erase(it);
    }

    // 形の中身を、持ち主の大きさ `scale` を掛けた Jolt の形の寄せ集めに (形が 1 つ: そのまま。何も無い: null)。
    static JPH::RefConst<JPH::Shape> StaticShapeOf(const StaticGeometry& g, Vec3 scale) {
        std::vector<std::pair<JPH::Vec3, JPH::RefConst<JPH::Shape>>> parts;  // (場所, 形)
        for (const StaticBox2D& b : g.boxes2D) {
            const Vec2 lo{b.min.x * scale.x, b.min.y * scale.y}, hi{b.max.x * scale.x, b.max.y * scale.y};
            const Vec3 half{std::max(std::fabs(hi.x - lo.x) * 0.5f, 0.005f), std::max(std::fabs(hi.y - lo.y) * 0.5f, 0.005f), kPlaneHalfDepth};
            const float radius = std::min({half.x, half.y, half.z, JPH::cDefaultConvexRadius}) * 0.5f;
            parts.emplace_back(JPH::Vec3((lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, 0), new JPH::BoxShape(J(half), radius));
        }
        for (const std::vector<Vec2>& poly : g.polygons2D) {
            if (poly.size() < 3) continue;
            JPH::Array<JPH::Vec3> points;
            for (const Vec2& p : poly) {
                points.push_back(JPH::Vec3(p.x * scale.x, p.y * scale.y, -kPlaneHalfDepth));
                points.push_back(JPH::Vec3(p.x * scale.x, p.y * scale.y, kPlaneHalfDepth));
            }
            const JPH::ShapeSettings::ShapeResult made = JPH::ConvexHullShapeSettings(points, 0.01f).Create();
            if (made.HasError()) continue;  // (つぶれた形: 当てない)
            parts.emplace_back(JPH::Vec3::sZero(), made.Get());
        }
        for (const StaticHeightGrid& grid : g.heightGrids) {
            if (JPH::RefConst<JPH::Shape> s = HeightGridShape(grid, scale)) parts.emplace_back(JPH::Vec3::sZero(), s);
        }
        for (const StaticCapsule& c : g.capsules) {
            const float radius = std::max(c.radius * std::max(std::fabs(scale.x), std::fabs(scale.z)), 0.005f);
            const float half = std::max(c.halfHeight * std::fabs(scale.y), 0.f);
            JPH::RefConst<JPH::Shape> s = half > 1e-4f ? JPH::RefConst<JPH::Shape>(new JPH::CapsuleShape(half, radius)) : JPH::RefConst<JPH::Shape>(new JPH::SphereShape(radius));
            parts.emplace_back(JPH::Vec3(c.center.x * scale.x, c.center.y * scale.y, c.center.z * scale.z), s);
        }
        if (parts.empty()) return nullptr;
        if (parts.size() == 1) {  // (寄せ集めにしない: 高さの格子をそのまま物体の形に)
            if (parts[0].first.IsNearZero(0)) return parts[0].second;
            return new JPH::RotatedTranslatedShape(parts[0].first, JPH::Quat::sIdentity(), parts[0].second);
        }
        JPH::StaticCompoundShapeSettings compound;
        for (const auto& [at, s] : parts) compound.AddShape(at, JPH::Quat::sIdentity(), s);
        const JPH::ShapeSettings::ShapeResult made = compound.Create();
        if (made.HasError()) {
            log::Warn("物理: ほかのプラグインの動かない形を作れません: {}", made.GetError().c_str());
            return nullptr;
        }
        return made.Get();
    }

    // 持ち主の場所 (この刻み)。
    struct StaticPlace {
        Pose pose;
        uint64_t scale = 0;
        JPH::Quat turn = JPH::Quat::sIdentity();
        JointFrame frame;
        int layer = 0;  // 持ち主の「レイヤー」の番号
    };
    static bool SamePlace(const StaticPlace& a, const StaticPlace& b) {
        const Vec3 p = a.pose.position, q = b.pose.position;
        return p.x == q.x && p.y == q.y && p.z == q.z && a.scale == b.scale && a.turn == b.turn && a.layer == b.layer;
    }
    std::unordered_map<int, StaticPlace> ownerPlaces;  // 持ち主ごとの最後の場所 (裏でできた形を置く・動いたかを見る)

    // 口 static_shapes の形を尋ねて、持ち主・鍵ごとの物体を作る / 保つ / 動かす / 消す (SyncAll の後: 持ち主の場所が要る)。
    // 急がない形 (StaticPiece::later) は裏の係 (StaticBuilder) に頼み、できた物をこの刻みの終わりに足す。
    void SyncStatic(Scene& scene, const RuntimeRegistry* registry) {
        if (!sourcesMade && registry) {
            sourcesMade = true;
            for (const auto& c : registry->Contributions<StaticShapesInfo>(kStaticShapesPoint)) {
                if (c.item->create) {
                    if (auto made = c.item->create()) sources.push_back(std::move(made));
                }
            }
        }
        if (sources.empty() && statics.empty()) return;
        RM_PROFILE("ほかのプラグインの動かない形", profile::Category::Inherit);
        std::vector<StaticOwner> owners;
        for (const auto& src : sources) src->Collect(scene, assets, owners);
        std::unordered_set<int> present;  // この刻みに場所のある持ち主
        for (const StaticOwner& o : owners) {
            if (placesCache.contains(o.entity)) present.insert(o.entity);
        }
        for (auto it = ownerPlaces.begin(); it != ownerPlaces.end();) {  // (いなくなった持ち主: その物を全部外す)
            if (present.contains(it->first)) {
                ++it;
                continue;
            }
            DropOwner(it->first);
            it = ownerPlaces.erase(it);
        }
        for (const StaticOwner& o : owners) {
            const auto place = placesCache.find(o.entity);
            if (place == placesCache.end()) continue;  // (場所を持たない持ち主)
            Pose pose = place->second.flat ? PoseOf(place->second.world2) : PoseOf(place->second.world3);
            if (o.positionOnly) {  // (地形: 場所だけ。向きと大きさは使わない)
                pose.turn = space3d::Mat4{};
                pose.scale = {1, 1, 1};
            }
            StaticPlace at;
            at.pose = pose;
            at.scale = Fingerprint().Add(pose.scale).h;
            at.turn = QuatOf(pose.turn);
            at.layer = LayerOf(scene, o.entity);
            // すり抜けの受け止める側をワールドにする枠 (持ち主の向き。場所だけの持ち主は回さない)。
            at.frame = o.positionOnly ? JointFrame{pose.position} : JointFrameOf(place->second);
            const auto before = ownerPlaces.find(o.entity);
            const bool moved = before == ownerPlaces.end() || !SamePlace(before->second, at);
            ownerPlaces[o.entity] = at;
            if (o.changesOnly) {  // 載っていない物は前のまま。持ち主が動いたら全部を動かす
                if (moved) {
                    for (auto it = statics.lower_bound({o.entity, 0}); it != statics.end() && it->first.first == o.entity; ++it) MoveStatic(it->second, at);
                }
            } else {  // 全部が載っている: 載っていない物は消す
                for (auto it = statics.lower_bound({o.entity, 0}); it != statics.end() && it->first.first == o.entity; ++it) it->second.seen = false;
                for (auto it = staticsFailed.lower_bound({o.entity, 0}); it != staticsFailed.end() && it->first.first == o.entity; ++it) it->second.seen = false;
                for (auto it = staticsQueued.lower_bound({o.entity, 0}); it != staticsQueued.end() && it->first.first == o.entity; ++it) it->second.seen = false;
            }
            for (const StaticPiece& piece : o.pieces) SyncPiece(o.entity, piece, at);
            if (!o.changesOnly) SweepOwner(o.entity);
        }
        // 裏でできた形: まだ同じ版を待っていれば足す (前の版の物体は外す)。物体はまとめて足す (1 つずつ足すと、
        // 何千もの区画で広い所の木 - ブロードフェーズ - を毎回直して遅い)。
        std::vector<JPH::BodyID> batch;
        for (StaticMade& made : staticBuilder.Take()) {
            const auto q = staticsQueued.find(made.key);
            if (q == staticsQueued.end() || q->second.version != made.version || q->second.scale != made.scale) continue;
            staticsQueued.erase(q);
            const auto at = ownerPlaces.find(made.key.first);
            if (at == ownerPlaces.end()) continue;
            if (const auto old = statics.find(made.key); old != statics.end()) RemoveStatic(old);
            const auto it = AddStatic(made.key, made.version, at->second, made.geometry ? *made.geometry : StaticGeometry{}, made.shape, &batch);
            if (it == statics.end()) continue;
            it->second.seen = true;
            ++laterMade;
        }
        if (!batch.empty()) {
            JPH::BodyInterface& bi = system.GetBodyInterface();
            const int n = static_cast<int>(batch.size());
            const JPH::BodyInterface::AddState state = bi.AddBodiesPrepare(batch.data(), n);
            bi.AddBodiesFinalize(batch.data(), n, state, JPH::EActivation::DontActivate);
        }
        if (!toldStatics && !statics.empty()) log::Info("物理: ほかのプラグインの動かない形を {} 個作りました (タイルの区画・地形の区画など)", statics.size());
        toldStatics = toldStatics || !statics.empty();
        if (laterSince > 0 && staticsQueued.empty()) {  // (急がない形が全部できた: 何個・何秒かを 1 度)
            // 物体を少しずつ足したので、広い所の木 (ブロードフェーズ) を組み直す (しないと何万もの区画で毎刻みの当たりが遅い)。
            system.OptimizeBroadPhase();
            log::Info("物理: 後から作る動かない形を作り終えました ({} 個・{:.2f} 秒。大きな地形の遠い区画など)", laterMade, Seconds() - laterSince);
            laterSince = 0;
            laterMade = 0;
        }
    }

    // 持ち主 `entity` の形 1 つを、作る / 保つ / 裏に頼む / 動かす。
    void SyncPiece(int entity, const StaticPiece& piece, const StaticPlace& at) {
        if (piece.geometry ? piece.geometry->Empty() : !piece.make) return;
        const std::pair<int, uint64_t> key{entity, piece.key};
        auto it = statics.find(key);
        const bool current = it != statics.end() && it->second.version == piece.version && it->second.scale == at.scale;
        if (it != statics.end() && !current) {
            if (piece.later) {
                QueueStatic(key, piece, at);  // (できるまで前の版の物体を使う)
            } else {
                RemoveStatic(it);
                it = statics.end();
            }
        }
        if (it == statics.end()) {
            if (const auto failed = staticsFailed.find(key);
                failed != staticsFailed.end() && failed->second.version == piece.version && failed->second.scale == at.scale) {
                failed->second.seen = true;
                return;  // (前に作れなかったのと同じ中身)
            }
            if (piece.later) {
                QueueStatic(key, piece, at);
                return;
            }
            staticsQueued.erase(key);  // (急いでここで作る: 裏の物は捨てる)
            std::shared_ptr<const StaticGeometry> geometry = piece.geometry;
            if (!geometry) geometry = std::make_shared<const StaticGeometry>(piece.make->Make());
            JPH::RefConst<JPH::Shape> shape = geometry->Empty() ? nullptr : StaticShapeOf(*geometry, at.pose.scale);
            it = AddStatic(key, piece.version, at, *geometry, shape);
            if (it == statics.end()) return;
        } else if (const auto q = staticsQueued.find(key); current && q != staticsQueued.end()) {
            staticsQueued.erase(q);  // (前の版に戻った: 頼んだ物は要らない)
        }
        MoveStatic(it->second, at);
    }

    // 全部を載せた持ち主の、この刻みに載らなかった物を消す。
    void SweepOwner(int entity) {
        for (auto it = statics.lower_bound({entity, 0}); it != statics.end() && it->first.first == entity;) {
            auto next = std::next(it);
            if (!it->second.seen) RemoveStatic(it);
            it = next;
        }
        for (auto it = staticsFailed.lower_bound({entity, 0}); it != staticsFailed.end() && it->first.first == entity;) {
            it = it->second.seen ? std::next(it) : staticsFailed.erase(it);
        }
        for (auto it = staticsQueued.lower_bound({entity, 0}); it != staticsQueued.end() && it->first.first == entity;) {
            it = it->second.seen ? std::next(it) : staticsQueued.erase(it);
        }
    }

    // いなくなった持ち主の物を全部外す。
    void DropOwner(int entity) {
        for (auto it = statics.lower_bound({entity, 0}); it != statics.end() && it->first.first == entity;) {
            auto next = std::next(it);
            RemoveStatic(it);
            it = next;
        }
        staticsFailed.erase(staticsFailed.lower_bound({entity, 0}), staticsFailed.upper_bound({entity, ~0ull}));
        staticsQueued.erase(staticsQueued.lower_bound({entity, 0}), staticsQueued.upper_bound({entity, ~0ull}));
    }

    static double Seconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
    bool toldStatics = false;  // (初めて作ったことを 1 度だけコンソールに)
    size_t laterMade = 0;      // 裏で作って足した数 (作り終えたら知らせる)
    double laterSince = 0;     // 裏に頼み始めた時刻 (秒。0: 待っている物が無い)


    // 急がない形を裏に頼む (同じ版をもう頼んであれば何もしない)。
    void QueueStatic(const std::pair<int, uint64_t>& key, const StaticPiece& piece, const StaticPlace& at) {
        StaticQueued& q = staticsQueued[key];
        q.seen = true;
        if (q.asked && q.version == piece.version && q.scale == at.scale) return;
        q.asked = true;
        q.version = piece.version;
        q.scale = at.scale;
        if (laterSince <= 0) laterSince = Seconds();
        staticBuilder.Add(StaticJob{key, piece.version, at.scale, at.pose.scale, piece.geometry, piece.make});
    }

    // 形 `shape` (null: 作れなかった - 同じ版では試し直さない) の物体を作って足す。作れない: statics.end()。
    std::map<std::pair<int, uint64_t>, StaticRec>::iterator AddStatic(const std::pair<int, uint64_t>& key, uint64_t version, const StaticPlace& at,
                                                                      const StaticGeometry& g, const JPH::RefConst<JPH::Shape>& shape,
                                                                      std::vector<JPH::BodyID>* batch = nullptr) {
        if (!shape) {
            staticsFailed[key] = StaticFailed{version, at.scale, true};
            return statics.end();
        }
        JPH::BodyInterface& bi = system.GetBodyInterface();
        JPH::BodyCreationSettings s(shape, J(at.pose.position), at.turn, JPH::EMotionType::Static, Layer::Of(at.layer, false));
        s.mUserData = static_cast<JPH::uint64>(key.first);
        s.mFriction = g.friction;
        s.mRestitution = g.bounciness;
        s.mEnhancedInternalEdgeRemoval = true;  // (区画の境目・長方形の境目で引っかかりにくい)
        // (`batch`: 作るだけ。呼ぶ側が AddBodiesPrepare / Finalize でまとめて足す)
        JPH::BodyID body;
        if (batch) {
            if (JPH::Body* made = bi.CreateBody(s)) {
                body = made->GetID();
                batch->push_back(body);
            }
        } else {
            body = bi.CreateAndAddBody(s, JPH::EActivation::DontActivate);
        }
        if (body.IsInvalid()) {
            TellOnce(key.first, "物の数が多すぎて体を作れません (65536 まで)");
            return statics.end();
        }
        owner[Key(body)] = key.first;
        if (!g.materialNames.empty()) materialNames[Key(body)] = g.materialNames;
        StaticRec rec{body, version, at.scale, at.pose.position, at.turn, false};
        rec.oneWay = g.oneWay;
        rec.oneWayUp = g.oneWayUp;
        rec.layer = at.layer;
        const auto it = statics.emplace(key, rec).first;
        if (g.oneWay || g.report || g.surfaceVelocity.x != 0 || g.surfaceVelocity.y != 0) {
            Surface f;
            f.oneWay = g.oneWay;
            f.report = g.report;
            f.up = J(OneWayUpWorld(at.frame, g.oneWayUp));
            f.velocity = at.turn * JPH::Vec3(g.surfaceVelocity.x, g.surfaceVelocity.y, 0);
            f.body = body;
            f.owner = key.first;
            f.key = key.second;
            contacts.surfaces[Key(body)] = f;
        }
        return it;
    }

    // 持ち主が動いた (スクリプトが層を動かした): 物体も動かす。
    void MoveStatic(StaticRec& r, const StaticPlace& at) {
        r.seen = true;
        if (r.layer != at.layer) {
            SetBodyLayer(r.id, at.layer);
            r.layer = at.layer;
        }
        const Vec3 p = at.pose.position;
        const bool moved = std::fabs(p.x - r.position.x) + std::fabs(p.y - r.position.y) + std::fabs(p.z - r.position.z) > 1e-4f ||
                           std::fabs(at.turn.Dot(r.turn)) < 1 - 1e-5f;
        if (!moved) return;
        system.GetBodyInterface().SetPositionAndRotation(r.id, J(p), at.turn, JPH::EActivation::DontActivate);
        r.position = p;
        r.turn = at.turn;
        if (r.oneWay) {  // (回したら受け止める側も回る)
            if (const auto f = contacts.surfaces.find(Key(r.id)); f != contacts.surfaces.end()) f->second.up = J(OneWayUpWorld(at.frame, r.oneWayUp));
        }
    }

    // すべてのエンティティの位置 (親が先)、そして部品の通りに、すべての物体を作る / 保つ / 消す。
    void SyncAll(Scene& scene, float dt) {
        madeMeshes = game_x_3d::FindMadeMeshes(scene);
        for (auto& [e, b] : bodies) b.seen = false;
        for (auto& [e, c] : chars) c.seen = false;
        std::unordered_map<int, EntityPlace> places;
        int created = 0;
        jointOwners.clear();
        const std::string jointType = reflect::TypeOf<Joint>().name;
        for (const game_production::TreeEntry& t : scene.TreeOrder()) {
            SceneEntity* e = scene.Find(t.entity->data.id);
            if (!e) continue;
            const auto parent = places.find(e->data.parent);
            EntityPlace p;
            const bool placed = PlaceUnder(*e, parent != places.end() ? &parent->second : nullptr, p);
            places[e->data.id] = p;
            if (!placed || !t.activeInHierarchy) continue;  // 位置が無い / 切ってある: 物体は無い (下で外す)
            Sync(*e, p, dt, &created);
            SyncCharacter(*e, p);
            if (e->FindComponent(jointType)) jointOwners.push_back(e->data.id);
        }
        std::vector<int> gone;
        for (auto& [e, b] : bodies) {
            if (!b.seen) gone.push_back(e);
        }
        for (const int e : gone) Remove(e);
        gone.clear();
        for (auto& [e, c] : chars) {
            if (!c.seen) gone.push_back(e);
        }
        for (const int e : gone) RemoveCharacter(e);
        // ほかのプラグインの物体 (ラグドールの体): 持ち主のレイヤーに。
        for (const uint32_t key : foreign) {
            const auto o = owner.find(key);
            if (o == owner.end()) continue;
            const int layer = LayerOf(scene, o->second);
            if (Layer::Number(system.GetBodyInterface().GetObjectLayer(JPH::BodyID(key))) != layer) SetBodyLayer(JPH::BodyID(key), layer);
        }
        if (created >= 64) system.OptimizeBroadPhase();  // 一度にたくさん新しくなった: ブロードフェーズを整える
        placesCache = std::move(places);
    }
    std::unordered_map<int, EntityPlace> placesCache;  // 直近の SyncAll の分 (書き戻し用)

    // エンティティ 1 つのいる所 (その親の位置から、上から順に)。false: 無い・切ってある (それ自身か親が)・位置を持たない。
    static bool PlaceOf(const Scene& scene, int id, EntityPlace& p) {
        const SceneEntity* e = scene.Find(id);
        if (!e) return false;
        std::vector<const SceneEntity*> chain;
        for (const SceneEntity* x = e; x && chain.size() <= scene.Entities().size(); x = scene.Find(x->data.parent)) chain.push_back(x);
        std::reverse(chain.begin(), chain.end());
        bool placed = false;
        for (const SceneEntity* x : chain) {
            if (!x->data.active) return false;
            const EntityPlace up = p;
            placed = PlaceUnder(*x, x == chain.front() ? nullptr : &up, p);
        }
        return placed;
    }

    // エンティティ 1 つだけ (ステップが物体を作る前に、スクリプトが頼んだ時)。
    bool SyncOne(Scene& scene, int id) {
        if (bodies.contains(id) || chars.contains(id)) return true;
        madeMeshes = game_x_3d::FindMadeMeshes(scene);
        SceneEntity* e = scene.Find(id);
        EntityPlace p;
        if (!e || !PlaceOf(scene, id, p)) return false;
        placesCache[id] = p;
        SyncCharacter(*e, p);
        return Sync(*e, p, 0, nullptr) || chars.contains(id);
    }

    // --- 関節 (部品「関節」: Joint.h。docs/PHYSICS_JOINTS.md 3 章) ------------------------------------------
    static Joint* JointOf(Scene& scene, int entity, int nth) {
        SceneEntity* e = scene.Find(entity);
        Component* c = e && nth >= 0 ? e->FindComponent(reflect::TypeOf<Joint>().name, static_cast<size_t>(nth)) : nullptr;
        return c && c->Known() ? static_cast<Joint*>(c->value.Get()) : nullptr;
    }

    void Wake(const JointRec& r) {
        JPH::BodyInterface& bi = system.GetBodyInterface();
        for (const JPH::BodyID id : {r.self, r.other}) {
            if (!id.IsInvalid() && bi.IsAdded(id) && bi.GetMotionType(id) != JPH::EMotionType::Static) bi.ActivateBody(id);
        }
    }

    // 関節を物理から外す (物体は起こす: 支えが無くなった)。`joints` からは消さない。
    void Unjoin(JointRec& r) {
        system.RemoveConstraint(r.c);
        Wake(r);
        r.c = nullptr;
    }

    // 物体 `body` を指す関節を全部外す (物体を消す前)。
    void RemoveJointsOn(JPH::BodyID body) {
        bool any = false;
        for (auto it = joints.begin(); it != joints.end();) {
            if (it->second.self == body || it->second.other == body) {
                Unjoin(it->second);
                it = joints.erase(it);
                any = true;
            } else {
                ++it;
            }
        }
        if (any) RebuildApart();
    }

    // つないだ物どうしを外す組を、いまある関節から作り直す (ステップの外で)。
    void RebuildApart() {
        std::unordered_set<uint64_t> apart;
        for (const auto& [k, r] : joints) {
            if (r.apart && r.otherEntity != 0) apart.insert(JointPairs::PairOf(static_cast<uint32_t>(k.first), static_cast<uint32_t>(r.otherEntity)));
        }
        if (apart != jointPairs->apart) jointPairs->apart = std::move(apart);
    }

    // その場で変えられる値 (制限・ばね・モーター・ぶつかる) の指紋。
    static uint64_t LiveOf(const Joint& j) {
        Fingerprint fp;
        fp.Add(j.limit).Add(j.limitMin).Add(j.limitMax).Add(j.coneAngle).Add(j.length).Add(j.stiffness).Add(j.damping);
        fp.Add(static_cast<int>(j.motor)).Add(j.motorSpeed).Add(j.motorTarget).Add(j.motorStrength).Add(j.collideConnected);
        return fp.h;
    }

    // 制限・ばね・モーターを、作った Jolt の関節に入れる。
    static void ApplyLive(JointRec& r, const Joint& j) {
        constexpr float kPiF = std::numbers::pi_v<float>;
        r.apart = !j.collideConnected;
        switch (r.c->GetSubType()) {
            case JPH::EConstraintSubType::Hinge: {
                auto& h = static_cast<JPH::HingeConstraint&>(*r.c);
                // 2D の玉の関節: 円すいの角度が、両側に回れる角度。
                const bool limited = r.ballAsHinge ? j.coneAngle > 0 : j.limit;
                const auto [lo, hi] = !limited      ? std::pair{-kPiF, kPiF}
                                      : r.ballAsHinge ? LimitRange(-j.coneAngle * kDeg, j.coneAngle * kDeg, kPiF)
                                                      : LimitRange(j.limitMin * kDeg, j.limitMax * kDeg, kPiF);
                h.SetLimits(lo, hi);
                h.GetMotorSettings().SetTorqueLimit(std::max(j.motorStrength, 0.f));
                if (r.ballAsHinge || j.motor == JointMotor::None) {
                    h.SetMotorState(JPH::EMotorState::Off);
                } else if (j.motor == JointMotor::Speed) {
                    h.SetMotorState(JPH::EMotorState::Velocity);
                    h.SetTargetAngularVelocity(j.motorSpeed * kDeg);
                } else {
                    h.SetMotorState(JPH::EMotorState::Position);
                    h.SetTargetAngle(std::clamp(j.motorTarget, -180.f, 180.f) * kDeg);
                }
                break;
            }
            case JPH::EConstraintSubType::Slider: {
                auto& s = static_cast<JPH::SliderConstraint&>(*r.c);
                const auto [lo, hi] = j.limit ? LimitRange(j.limitMin, j.limitMax, FLT_MAX) : std::pair{-FLT_MAX, FLT_MAX};
                s.SetLimits(lo, hi);
                s.GetMotorSettings().SetForceLimit(std::max(j.motorStrength, 0.f));
                if (j.motor == JointMotor::None) {
                    s.SetMotorState(JPH::EMotorState::Off);
                } else if (j.motor == JointMotor::Speed) {
                    s.SetMotorState(JPH::EMotorState::Velocity);
                    s.SetTargetVelocity(j.motorSpeed);
                } else {
                    s.SetMotorState(JPH::EMotorState::Position);
                    s.SetTargetPosition(j.motorTarget);
                }
                break;
            }
            case JPH::EConstraintSubType::Distance: {
                auto& d = static_cast<JPH::DistanceConstraint&>(*r.c);
                const float length = j.length > 0 ? j.length : r.startLength;
                d.SetDistance(length, length);
                // 硬さ 0: 伸び縮みしない (棒)。Jolt のばねは「1 秒に揺れる回数」と「減衰の比」(1: すぐ止まる)。
                d.SetLimitsSpringSettings(JPH::SpringSettings(JPH::ESpringMode::FrequencyAndDamping, std::max(j.stiffness, 0.f), std::clamp(j.damping, 0.f, 1.f)));
                break;
            }
            case JPH::EConstraintSubType::Cone:
                static_cast<JPH::ConeConstraint&>(*r.c).SetHalfConeAngle(std::clamp(j.coneAngle, 0.f, 180.f) * kDeg);
                break;
            default: break;
        }
    }

    // 作らない理由をコンソールに (関節 1 つにつき 1 度)。
    void TellJoint(const SceneEntity& e, int nth, const char* why) {
        if (jointsTold.insert({e.data.id, nth}).second) log::Warn("物理: 「{}」の関節 (番号 {}) を作りません: {}", e.data.name, nth, why);
    }

    // 部品「関節」1 つの Jolt の関節を作る / 保つ / 作り直す。
    void SyncJoint(Scene& scene, SceneEntity& e, int nth, Joint& j) {
        const int id = e.data.id;
        const auto self = bodies.find(id);
        if (self == bodies.end()) return TellJoint(e, nth, "この物に剛体 (とコライダー) がありません");
        const int otherId = j.other.id <= static_cast<uint64_t>(std::numeric_limits<int>::max()) ? static_cast<int>(j.other.id) : -1;
        if (otherId == id) return TellJoint(e, nth, "つなぐ相手が自分です");
        const BodyRec* other = nullptr;
        if (!j.other.Empty()) {
            if (otherId < 0 || !scene.Find(otherId)) return TellJoint(e, nth, "つなぐ相手が見つかりません");
            const auto o = bodies.find(otherId);
            if (o == bodies.end()) return TellJoint(e, nth, "つなぐ相手に剛体 (とコライダー) がありません (切ってある物も)");
            other = &o->second;
        }
        if (self->second.motion != Motion::Dynamic && (!other || other->motion != Motion::Dynamic)) {
            return TellJoint(e, nth, "どちらも動く物ではありません (剛体の動き方が「動く」の物が 1 つは要ります)");
        }
        const bool flat = self->second.flat || (other && other->flat);
        const std::pair<int, int> key{id, nth};
        Fingerprint made;
        made.Add(static_cast<int>(j.kind)).Add(otherId).Add(j.anchor).Add(j.axis).Add(j.otherAnchor).Add(j.coneAngle > 0).Add(flat);
        made.Add(static_cast<int>(Key(self->second.id))).Add(other ? static_cast<int>(Key(other->id)) : 0);
        auto found = joints.find(key);
        if (found != joints.end() && found->second.made != made.h) {
            Unjoin(found->second);
            joints.erase(found);
            found = joints.end();
        }
        if (found == joints.end()) {
            JointRec r;
            if (!MakeJoint(j, id, self->second, otherId, other, flat, r)) return TellJoint(e, nth, "物理の関節を作れません");
            r.made = made.h;
            found = joints.emplace(key, std::move(r)).first;
            jointsTold.erase(key);
        }
        JointRec& r = found->second;
        r.seen = true;
        if (const uint64_t live = LiveOf(j); r.live != live) {
            ApplyLive(r, j);
            r.live = live;
            Wake(r);
        }
    }

    // Jolt の関節を作って物理に入れる (点と軸は Play の始めの = いまの 2 つの位置で、ワールドにして渡す)。
    bool MakeJoint(const Joint& j, int id, const BodyRec& self, int otherId, const BodyRec* other, bool flat, JointRec& out) {
        const auto selfPlace = placesCache.find(id);
        if (selfPlace == placesCache.end()) return false;
        const JointFrame frame = JointFrameOf(selfPlace->second);
        Vec3 point = ToWorldPoint(frame, j.anchor);
        Vec3 axis = ToWorldDirection(frame, j.axis).value_or(Vec3{0, 1, 0});
        JointKind kind = j.kind;
        if (flat) {  // 平面の中だけ: ヒンジ (と玉の関節) の軸は奥行き、スライダーの軸は X-Y の面に。
            point.z = 0;
            if (kind == JointKind::Ball) {
                kind = JointKind::Hinge;
                out.ballAsHinge = true;
            }
            if (kind == JointKind::Hinge) axis = {0, 0, 1};
            if (kind == JointKind::Slider) axis = JointNormalized({axis.x, axis.y, 0}).value_or(Vec3{1, 0, 0});
        }
        const JPH::RVec3 p = J(point);
        const JPH::Vec3 a = J(axis);
        const JPH::Vec3 normal = a.GetNormalizedPerpendicular();
        JPH::Ref<JPH::TwoBodyConstraintSettings> settings;
        switch (kind) {
            case JointKind::Fixed: {
                auto* s = new JPH::FixedConstraintSettings();  // (軸は両方ワールドの X・Y: いまの向きの違いを保つ)
                s->mPoint1 = s->mPoint2 = p;
                settings = s;
                break;
            }
            case JointKind::Hinge: {
                auto* s = new JPH::HingeConstraintSettings();
                s->mPoint1 = s->mPoint2 = p;
                s->mHingeAxis1 = s->mHingeAxis2 = a;
                s->mNormalAxis1 = s->mNormalAxis2 = normal;
                s->mMotorSettings = JPH::MotorSettings(kMotorHz, kMotorDamping);
                settings = s;
                break;
            }
            case JointKind::Spring: {
                // 相手の点: 相手から見た位置 (相手が世界なら、ワールドの位置)。
                Vec3 to = j.otherAnchor;
                if (other) {
                    const auto otherPlace = placesCache.find(otherId);
                    if (otherPlace == placesCache.end()) return false;
                    to = ToWorldPoint(JointFrameOf(otherPlace->second), j.otherAnchor);
                }
                if (flat) to.z = 0;
                auto* s = new JPH::DistanceConstraintSettings();
                s->mPoint1 = J(to);  // (物体 1 = 相手)
                s->mPoint2 = p;
                const Vec3 d = JointSub(point, to);
                out.startLength = std::sqrt(JointDot(d, d));
                s->mMinDistance = s->mMaxDistance = out.startLength;
                settings = s;
                break;
            }
            case JointKind::Ball: {
                if (j.coneAngle > 0) {
                    auto* s = new JPH::ConeConstraintSettings();
                    s->mPoint1 = s->mPoint2 = p;
                    s->mTwistAxis1 = s->mTwistAxis2 = a;
                    s->mHalfConeAngle = std::clamp(j.coneAngle, 0.f, 180.f) * kDeg;
                    settings = s;
                } else {
                    auto* s = new JPH::PointConstraintSettings();
                    s->mPoint1 = s->mPoint2 = p;
                    settings = s;
                }
                break;
            }
            case JointKind::Slider: {
                auto* s = new JPH::SliderConstraintSettings();
                s->mPoint1 = s->mPoint2 = p;
                s->mSliderAxis1 = s->mSliderAxis2 = a;
                s->mNormalAxis1 = s->mNormalAxis2 = normal;
                s->mMotorSettings = JPH::MotorSettings(kMotorHz, kMotorDamping);
                settings = s;
                break;
            }
        }
        if (!settings) return false;
        // 解く回数を増やす (その関節の島だけ)。既定 (速さ 10・位置 2) だと、重心が点から遠い物 (振り子) は制限で止まりきらず、
        // 制限を数度越えて跳ね返り続けた (回るのだけを止める力と、点を保つ力が交互に打ち消し合う)。
        settings->mNumVelocityStepsOverride = kJointVelocitySteps;
        settings->mNumPositionStepsOverride = kJointPositionSteps;
        const JPH::BodyLockInterfaceNoLock& locks = system.GetBodyLockInterfaceNoLock();  // (ステップの外: 誰も触っていない)
        JPH::Body* b1 = other ? locks.TryGetBody(other->id) : &JPH::Body::sFixedToWorld;
        JPH::Body* b2 = locks.TryGetBody(self.id);
        if (!b1 || !b2) return false;
        out.c = settings->Create(*b1, *b2);
        if (!out.c) return false;
        out.self = self.id;
        out.other = other ? other->id : JPH::BodyID();
        out.otherEntity = other ? otherId : 0;
        system.AddConstraint(out.c);
        return true;
    }

    // すべての部品「関節」の通りに、Jolt の関節を作る / 保つ / 消す (SyncAll の後: 物体と場所が要る)。
    void SyncJoints(Scene& scene) {
        if (jointOwners.empty() && joints.empty()) return;
        for (auto& [k, r] : joints) r.seen = false;
        const std::string jointType = reflect::TypeOf<Joint>().name;
        for (const int id : jointOwners) {
            SceneEntity* e = scene.Find(id);
            if (!e) continue;
            int nth = 0;
            for (Component& c : e->components) {
                if (c.type != jointType) continue;
                const int n = nth++;
                if (!c.Known()) continue;
                Joint& j = *static_cast<Joint*>(c.value.Get());
                if (!j.broken) SyncJoint(scene, *e, n, j);
            }
        }
        for (auto it = joints.begin(); it != joints.end();) {  // (部品・物が無くなった。切った)
            if (it->second.seen) {
                ++it;
                continue;
            }
            Unjoin(it->second);
            it = joints.erase(it);
        }
        RebuildApart();
        if (!toldJoints && !joints.empty()) log::Info("物理: 関節を {} 個作りました", joints.size());
        toldJoints = toldJoints || !joints.empty();
    }

    // 壊れる力を超えた関節を外し (部品の broken)、スクリプトに知らせる (Update の後)。
    void BreakJoints(Scene& scene, float dt, std::vector<game_production::SystemEvent>* events) {
        if (joints.empty() || dt <= 0) return;
        std::vector<std::pair<int, int>> broke;
        for (const auto& [k, r] : joints) {
            const Joint* j = JointOf(scene, k.first, k.second);
            if (j && j->breakForce > 0 && JointImpulse(*r.c) / dt > j->breakForce) broke.push_back(k);
        }
        for (const auto& k : broke) {
            const auto it = joints.find(k);
            const int other = it->second.otherEntity;
            Unjoin(it->second);
            joints.erase(it);
            if (Joint* j = JointOf(scene, k.first, k.second)) j->broken = true;
            const SceneEntity* e = scene.Find(k.first);
            log::Info("物理: 「{}」の関節 (番号 {}) が外れました (壊れる力を超えました)", e ? e->data.name : std::string(), k.second);
            if (events) {
                events->push_back({k.first, kJointBreakEvent, static_cast<double>(k.second), "self", other});
                if (other != 0) events->push_back({other, kJointBreakEvent, static_cast<double>(k.second), "other", k.first});
            }
        }
        if (!broke.empty()) RebuildApart();
    }

    // --- Transform への書き戻し ----------------------------------------------------------------
    void WriteBack(Scene& scene) {
        const std::string t3 = reflect::TypeOf<space3d::Transform>().name, t2 = reflect::TypeOf<space2d::Transform2D>().name;
        const JPH::BodyInterface& bi = system.GetBodyInterface();
        for (auto& [id, r] : bodies) {
            if (r.motion != Motion::Dynamic || !bi.IsActive(r.id)) continue;  // 眠っている: 元の所のまま
            const auto place = placesCache.find(id);
            SceneEntity* e = scene.Find(id);
            if (place == placesCache.end() || !e) continue;
            JPH::RVec3 position;
            JPH::Quat turn;
            bi.GetPositionAndRotation(r.id, position, turn);
            WritePose(*e, place->second, R(position), turn, t3, t2);
            r.wrotePosition = R(position);
            r.wroteTurn = turn;
        }
        for (auto& [id, r] : chars) {
            const auto place = placesCache.find(id);
            SceneEntity* e = scene.Find(id);
            if (place == placesCache.end() || !e) continue;
            const Vec3 p = R(r.ch->GetPosition());
            const Pose now = r.flat ? PoseOf(place->second.world2) : PoseOf(place->second.world3);
            JPH::Quat turn = QuatOf(now.turn);
            const JPH::Vec3 up = r.ch->GetUp();
            if (!FieldsFor(r.flat).empty() || up.GetY() < 0.999999f) {
                // 重力の場 (docs/GRAVITY.md 3-c): 体の Y を物理の上へ、一番小さい回転で (スクリプトが決めた前の向きは残る。
                // 2D は Z のまわりだけ: 上も体の Y も平面の中。左右に裏返した物 (大きさ X が負) は姿勢の Y が逆さ)。
                const JPH::Vec3 bodyUp = turn.RotateAxisY() * (r.flat && now.scale.y < 0 ? -1.f : 1.f);
                if (r.flat) {
                    const float delta = std::atan2(bodyUp.GetX() * up.GetY() - bodyUp.GetY() * up.GetX(), bodyUp.GetX() * up.GetX() + bodyUp.GetY() * up.GetY());
                    if (std::fabs(delta) > 1e-6f) turn = (JPH::Quat::sRotation(JPH::Vec3::sAxisZ(), delta) * turn).Normalized();
                } else if (bodyUp.Dot(up) < 0.999999f) {
                    turn = (JPH::Quat::sFromTo(bodyUp, up) * turn).Normalized();
                }
            }
            WritePose(*e, place->second, p, turn, t3, t2);
            r.wrotePosition = p;
        }
    }

    static void WritePose(SceneEntity& e, const EntityPlace& place, Vec3 position, JPH::QuatArg turn, const std::string& t3, const std::string& t2) {
        if (!place.flat) {
            Component* c = e.FindComponent(t3);
            if (!c || !c->Known()) return;
            auto& t = *static_cast<space3d::Transform*>(c->value.Get());
            const Pose was = PoseOf(place.world3);
            space3d::Mat4 world = TurnOf(turn);
            for (int k = 0; k < 3; ++k) {
                const float s = k == 0 ? was.scale.x : k == 1 ? was.scale.y : was.scale.z;
                for (int r = 0; r < 3; ++r) world.m[k][r] *= s;
            }
            world.m[3][0] = position.x, world.m[3][1] = position.y, world.m[3][2] = position.z;
            const space3d::WorldPlacement hint = space3d::Decompose(place.world3, t.rotation);
            const space3d::WorldPlacement want = space3d::Decompose(world, hint.rotation);
            t = space3d::FromWorld(t, place.parent3, want);
        } else {
            Component* c = e.FindComponent(t2);
            if (!c || !c->Known()) return;
            auto& t = *static_cast<space2d::Transform2D*>(c->value.Get());
            const Pose was = PoseOf(place.world2);
            const float angle = AngleOf({position, TurnOf(turn), was.scale});
            const space2d::Mat3 world = space2d::Translation({position.x, position.y}) * space2d::Rotation(angle) * space2d::Scaling({was.scale.x, was.scale.y});
            const space2d::WorldPlacement2D hint = space2d::Decompose(place.world2, t.rotation);
            space2d::WorldPlacement2D want = space2d::Decompose(world, hint.rotation);
            want.order = place.parentOrder + t.order;
            t = space2d::FromWorld(t, place.parent2, place.parentOrder, want);
        }
    }

    // --- 重力の場 (docs/GRAVITY.md) ----------------------------------------------------------------------------
    // 場が 1 つでもあるシーンは、Jolt の世界の重力を 0 にして、起きている動く剛体に毎刻み「質量 × 重力の倍率 × その場所の重力」
    // の力を掛ける (場の無いシーンは今までどおり Jolt の重力)。場が変わった (入り切り・動いた・値) ときは全部を起こす。
    std::vector<GravitySource> fields;   // 直近の CollectFields の 3D の場 (形「面」は SurfaceOf で Jolt に聞く)
    std::vector<GravitySource> fields2;  // ... の 2D の場 (2D の物だけに効く)
    uint64_t fieldsPrint = 0;           // 場の値と置き場所の指紋 (変わったら起こす)
    bool fieldsCollected = false;
    Vec3 joltGravity{0, 0, 0};          // Jolt の世界に設定した重力

    const std::vector<GravitySource>& FieldsFor(bool flat) const { return flat ? fields2 : fields; }
    bool HasFields() const { return !fields.empty() || !fields2.empty(); }

    void CollectFields(const Scene& scene) {
        fields.clear(), fields2.clear();
        for (GravitySource& f : GravitySourcesOf(scene)) (f.flat ? fields2 : fields).push_back(std::move(f));
        fieldsCollected = true;
        Fingerprint fp;
        for (auto* list : {&fields, &fields2}) {
        for (GravitySource& f : *list) {
            fp.Add(f.entity).Add(f.position).Add(f.x).Add(f.y).Add(f.scale).Add(static_cast<int>(f.field.work)).Add(static_cast<int>(f.field.shape));
            fp.Add(f.field.direction).Add(static_cast<int>(f.field.outwardFrom)).Add(static_cast<int>(f.field.reach)).Add(f.field.radius).Add(f.field.size);
            fp.Add(f.field.height).Add(f.field.strength).Add(static_cast<int>(f.field.falloff)).Add(f.field.edgeRatio).Add(f.field.priority);
            fp.Add(static_cast<int>(f.field.blend)).Add(f.field.edgeBlend);
            if (f.field.shape == GravityShape::Surface) {
                const int e = f.entity;
                f.surface = [this, e](Vec3 at) { return SurfaceOf(e, at); };
            }
        }
        }
        if (fp.h != fieldsPrint) {
            fieldsPrint = fp.h;
            WakeDynamic();
        }
    }

    void WakeDynamic() {
        JPH::BodyInterface& bi = system.GetBodyInterface();
        for (const auto& [e, b] : bodies) {
            if (b.motion == Motion::Dynamic) bi.ActivateBody(b.id);
        }
    }

    // 形「面」: その物のコライダーの形の、点 `at` から一番近い面 (Jolt の CollideShape: 小さな球を、離れていても見つかる距離で)。
    std::optional<SurfaceHit> SurfaceOf(int entity, Vec3 at) const {
        const auto it = bodies.find(entity);
        if (it == bodies.end()) return std::nullopt;
        const JPH::BodyLockInterfaceNoLock& locks = system.GetBodyLockInterfaceNoLock();  // (ステップの外)
        const JPH::Body* body = locks.TryGetBody(it->second.id);
        if (!body) return std::nullopt;
        constexpr float kProbe = 0.001f;
        JPH::SphereShape probe(kProbe);
        probe.SetEmbedded();
        const JPH::AABox box = body->GetWorldSpaceBounds();
        JPH::CollideShapeSettings settings;
        settings.mMaxSeparationDistance = std::sqrt(box.GetSqDistanceTo(J(at))) + (box.mMax - box.mMin).Length() + 0.01f;
        JPH::ClosestHitCollisionCollector<JPH::CollideShapeCollector> hit;
        body->GetTransformedShape().CollideShape(&probe, JPH::Vec3::sReplicate(1.0f), JPH::RMat44::sTranslation(JPH::RVec3(at.x, at.y, at.z)), settings,
                                                 JPH::RVec3::sZero(), hit);
        if (!hit.HadHit()) return std::nullopt;
        SurfaceHit out;
        out.point = RPoint(hit.mHit.mContactPointOn2);
        out.distance = kProbe - hit.mHit.mPenetrationDepth;  // (離れている: 深さは負)
        out.normal = R((-hit.mHit.mPenetrationAxis).NormalizedOr(JPH::Vec3::sAxisY()));  // (軸は点から形の中へ: 逆が外)
        return out;
    }

    // `at` の重力 (場の外: シーンの重力 `sceneGravity`)。`flat`: 2D の物 (2D の場だけを見る)。
    GravitySample GravityHere(Vec3 at, Vec3 sceneGravity, bool flat = false) const { return physics::GravityAt(FieldsFor(flat), at, sceneGravity); }

    // 場のあるシーン: 起きている動く剛体に重力の力を掛ける (Update の前)。2D の物は 2D の場、3D の物は 3D の場。
    // ほかのプラグインの体 (ラグドール) も Jolt の世界の物なので同じに掛ける。乗り物の拘束には、その場所の重力を教える。
    void ApplyFieldGravity(Vec3 sceneGravity) {
        JPH::BodyIDVector active;
        system.GetActiveBodies(JPH::EBodyType::RigidBody, active);
        std::unordered_set<uint32_t> flat;
        for (const auto& [e, b] : bodies) {
            if (b.flat) flat.insert(Key(b.id));
        }
        const JPH::BodyLockInterfaceNoLock& locks = system.GetBodyLockInterfaceNoLock();  // (ステップの外)
        for (const JPH::BodyID id : active) {
            JPH::Body* body = locks.TryGetBody(id);
            if (!body || !body->IsDynamic()) continue;
            const JPH::MotionProperties* mp = body->GetMotionProperties();
            if (mp->GetInverseMass() <= 0) continue;
            const Vec3 g = GravityHere(RPoint(body->GetCenterOfMassPosition()), sceneGravity, flat.contains(Key(id))).gravity;
            body->AddForce(J(g) * (mp->GetGravityFactor() / mp->GetInverseMass()));
        }
        for (Attachment& a : attached) {
            if (a.c->GetSubType() != JPH::EConstraintSubType::Vehicle) continue;
            auto& v = static_cast<JPH::VehicleConstraint&>(*a.c);
            v.OverrideGravity(J(GravityHere(RPoint(v.GetVehicleBody()->GetCenterOfMassPosition()), sceneGravity).gravity));
        }
    }

    // 剛体の「体の上を重力に合わせる」(docs/GRAVITY.md 3-b): 体の Y を、その場所の重力の反対へ回る速さで回す。上のまわりの回転
    // (こまの回り) はそのまま、ほかの回りを決める。2D の物は Z のまわりに回る。場の無いシーンでも (起き上がりこぼし)。
    void AlignBodies(Vec3 sceneGravity, float dt) {
        const JPH::BodyLockInterfaceNoLock& locks = system.GetBodyLockInterfaceNoLock();  // (ステップの外)
        for (const auto& [id, b] : bodies) {
            if (!(b.align > 0) || b.motion != Motion::Dynamic) continue;
            JPH::Body* body = locks.TryGetBody(b.id);
            if (!body || !body->IsActive()) continue;
            const Vec3 g = GravityHere(RPoint(body->GetCenterOfMassPosition()), sceneGravity, b.flat).gravity;
            const JPH::Vec3 want = (-J(g) * body->GetMotionProperties()->GetGravityFactor()).NormalizedOr(JPH::Vec3::sZero());
            if (want.IsNearZero()) continue;
            const JPH::Vec3 up = body->GetRotation().RotateAxisY();
            const JPH::Vec3 w = body->GetAngularVelocity();
            const float angle = std::acos(std::clamp(up.Dot(want), -1.f, 1.f));
            JPH::Vec3 axis = up.Cross(want);
            if (axis.LengthSq() < 1e-12f) axis = angle > 1.f ? up.GetNormalizedPerpendicular() : JPH::Vec3::sZero();
            const float rate = std::min(angle / std::max(dt, 1e-6f), JPH::DegreesToRadians(b.align));
            const JPH::Vec3 turn = axis.IsNearZero() ? JPH::Vec3::sZero() : axis.Normalized() * rate;
            body->SetAngularVelocityClamped(up * w.Dot(up) + turn);
        }
    }

    // Jolt の世界の重力: 場のあるシーンは 0 (ApplyFieldGravity が掛ける)、無いシーンはシーンの重力。変わったら動く物を起こす。
    void SetJoltGravity(Vec3 g) {
        if (g == joltGravity) return;
        joltGravity = g;
        system.SetGravity(J(g));
        WakeDynamic();
        if (!HasFields()) {
            for (Attachment& a : attached) {
                if (a.c->GetSubType() == JPH::EConstraintSubType::Vehicle) static_cast<JPH::VehicleConstraint&>(*a.c).ResetGravityOverride();
            }
        }
    }

    // --- キャラクターが歩く ----------------------------------------------------------------------------
    struct DimsHalf {
        float height = 0.9f;  // 足から体の真ん中まで
    };
    DimsHalf HalfOf(int id) const {
        const auto d = characterSurfaces.dims.find(id);
        return d != characterSurfaces.dims.end() ? DimsHalf{d->second.offset.y} : DimsHalf{};
    }

    // キャラクターの上を重力の反対へ (docs/GRAVITY.md 3-c): 重力の場のあるシーンだけ。回る速さは部品の「上を重力に合わせる速さ」
    // (作った最初の刻みは、すぐ)。体の形 (カプセル) も一緒に回す。場の無いシーンで上が +Y でなければ (場を全部切った) +Y へ戻す。
    // 2D のキャラクターは 2D の場を見て、上は平面の中だけ (Z のまわりに回る)。
    void TurnUp(CharRec& r, JPH::Vec3Arg g, float dt) {
        JPH::CharacterVirtual& ch = *r.ch;
        const JPH::Vec3 now = ch.GetUp();
        const bool none = FieldsFor(r.flat).empty();
        JPH::Vec3 away = -g;
        if (r.flat) away.SetZ(0);
        JPH::Vec3 want = none ? JPH::Vec3::sAxisY() : away.NormalizedOr(now);
        if (none && now.Dot(want) > 0.999999f) return;  // (場の無いシーン: 今までどおり)
        JPH::Vec3 next = want;
        const float speed = r.values.upTurnSpeed;
        if (r.upPlaced && speed > 0) {
            const float angle = std::acos(std::clamp(now.Dot(want), -1.f, 1.f)), step = JPH::DegreesToRadians(speed) * dt;
            if (angle > step) {
                JPH::Vec3 axis = now.Cross(want);
                if (axis.LengthSq() < 1e-12f) axis = r.flat ? JPH::Vec3::sAxisZ() : now.GetNormalizedPerpendicular();  // (ちょうど反対向き)
                next = (JPH::Quat::sRotation(axis.Normalized(), step) * now).Normalized();
            }
        }
        r.upPlaced = !none;
        ch.SetUp(next);
        ch.SetRotation(JPH::Quat::sFromTo(JPH::Vec3::sAxisY(), next));
    }

    void StepCharacters(float dt, Vec3 gravity) {
        JoltOnce();
        for (auto& [id, r] : chars) {
            if (frozen.contains(id)) continue;  // (ヒットストップ: 動かさない。頼まれた跳ぶ・歩くは止め終わった後のステップへ)
            JPH::CharacterVirtual& ch = *r.ch;
            const DimsHalf half = HalfOf(id);
            const Vec3 here = FieldsFor(r.flat).empty() ? gravity : GravityHere(RPoint(ch.GetPosition() + ch.GetUp() * half.height), gravity, r.flat).gravity;
            const JPH::Vec3 g = J(here) * r.values.gravityScale;
            TurnUp(r, g, dt);
            const JPH::Vec3 up = ch.GetUp();
            ch.UpdateGroundVelocity();
            const bool ground = ch.GetGroundState() == JPH::CharacterVirtual::EGroundState::OnGround;
            const JPH::Vec3 v = ch.GetLinearVelocity();
            // Jolt のやり方: 地面にいて、離れる向きに動いていない -> 地面の速さ; 空中 -> 自分の落下。縦 = 上の向き
            // (重力の場では重力の反対。無いシーンは +Y のまま)。
            JPH::Vec3 vertical = ground && (v - ch.GetGroundVelocity()).Dot(up) < 0.1f ? ch.GetGroundVelocity() : up * v.Dot(up);
            vertical += g * dt;
            if (r.jump > 0 && ground) vertical += up * r.jump;
            r.jump = 0;
            if (r.launch > 0) vertical = up * r.launch;
            r.launch = 0;
            if (r.vertical) vertical = up * *r.vertical;
            r.vertical.reset();
            // 横は歩きと、立っている物の動き (動く床・ベルトコンベアー): 上に垂直な面の中。2D は奥行き (Z) は動かず、歩きの x は
            // 上の右 (上が +Y なら +X: 今までどおり。丸い星の上では面に沿う向き)。
            JPH::Vec3 carry = ground ? ch.GetGroundVelocity() : JPH::Vec3::sZero();
            if (r.flat) carry.SetZ(0);
            const JPH::Vec3 along = (r.flat ? JPH::Vec3(up.GetY(), -up.GetX(), 0) * r.walk.x : J(r.walk)) + carry;
            JPH::Vec3 walk = along - up * along.Dot(up);
            if (r.flat) walk.SetZ(0);
            ch.SetLinearVelocity(walk + up * vertical.Dot(up));
            JPH::CharacterVirtual::ExtendedUpdateSettings s;
            s.mWalkStairsStepUp = up * std::max(r.values.stepHeight, 0.f);
            s.mStickToFloorStepDown = up * -0.5f;
            const JPH::DefaultBroadPhaseLayerFilter bpFilter(objectVsBp, Layer::Of(r.layer, true));
            const JPH::DefaultObjectLayerFilter layerFilter(pairs, Layer::Of(r.layer, true));
            const NotOwnBodies bodyFilter(owner, id);
            ch.ExtendedUpdate(dt, g, s, bpFilter, layerFilter, bodyFilter, JPH::ShapeFilter(), *JoltOnce().temp);
            // 天井に当たった: 上向きの速さを止める (次のステップで張り付かないように)。
            if (characterSurfaces.hitHead.erase(id) && ch.GetLinearVelocity().Dot(up) > 0) {
                const JPH::Vec3 now = ch.GetLinearVelocity();
                ch.SetLinearVelocity(now - up * now.Dot(up));
            }
            if (r.flat) {  // 平面の中に戻す
                const JPH::RVec3 p = ch.GetPosition();
                if (std::fabs(p.GetZ()) > 1e-6) ch.SetPosition(JPH::RVec3(p.GetX(), p.GetY(), 0));
            }
        }
    }

    // --- 速い物が薄い壁を抜けない (docs/NEXT_DESIGN.md 12 章) ------------------------------------------------
    int spinAtRisk = 0;      // 直近のステップで、回って抜けそうだった物の数
    float spinWorst = 0;     // そのうち一番の「先の動き ÷ 厚さ」
    int collisionSteps = 1;  // 直近のステップの当たりの細かさ (Jolt の collision steps)

    // 動く物 (Jolt のレイヤー `layer`) と当たる物すべて (動かない物も)。
    void CollideAll(JPH::ObjectLayer layer, const JPH::Shape& shape, JPH::RMat44Arg at, const JPH::CollideShapeSettings& settings, JPH::CollideShapeCollector& out,
                    const JPH::BodyFilter& filter) const {
        const JPH::DefaultBroadPhaseLayerFilter bp(objectVsBp, layer);
        const JPH::DefaultObjectLayerFilter layers(pairs, layer);
        system.GetNarrowPhaseQuery().CollideShape(&shape, JPH::Vec3::sReplicate(1.0f), at, settings, JPH::RVec3::sZero(), out, bp, layers, filter);
    }

    // 段 2: 速く回る物 `body` の、この刻みの間の姿勢を `n` 個調べる。はじめから触れていない物に当たる最初の姿勢の、1 つ手前まで
    // 回れる割合を返す (1: どこにも当たらない、または回さずに動いても当たる = 平行移動のせい: すり抜け防止の仕事)。
    float SpinRoom(const JPH::Body& body, int n, float dt) const {
        const JPH::Shape& shape = *body.GetShape();
        const JPH::RMat44 start = body.GetCenterOfMassTransform();
        const JPH::Quat q0 = body.GetRotation();
        const JPH::Vec3 w = body.GetAngularVelocity(), v = body.GetLinearVelocity();
        const float speed = w.Length();
        if (speed <= 0) return 1;
        const JPH::Vec3 axis = w / speed;
        SpinOthers filter(body, contacts);
        JPH::CollideShapeSettings settings;
        {
            // はじめから触れている・すぐそばの物 (転がる車輪の地面など) は除く: 回って新しく当たる物だけを見る。
            settings.mMaxSeparationDistance = 0.02f;
            JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> near;
            CollideAll(body.GetObjectLayer(), shape, start, settings, near, filter);
            for (const JPH::CollideShapeResult& h : near.mHits) filter.skip.insert(Key(h.mBodyID2));
            settings.mMaxSeparationDistance = 0;
        }
        for (int k = 1; k <= n; ++k) {
            const float t = static_cast<float>(k) / static_cast<float>(n);
            const JPH::RVec3 p = start.GetTranslation() + v * (dt * t);
            const JPH::Quat q = (JPH::Quat::sRotation(axis, speed * dt * t) * q0).Normalized();
            JPH::AnyHitCollisionCollector<JPH::CollideShapeCollector> hit;
            CollideAll(body.GetObjectLayer(), shape, JPH::RMat44::sRotationTranslation(q, p), settings, hit, filter);
            if (!hit.HadHit()) continue;
            JPH::AnyHitCollisionCollector<JPH::CollideShapeCollector> moved;
            CollideAll(body.GetObjectLayer(), shape, JPH::RMat44::sRotationTranslation(q0, p), settings, moved, filter);
            return moved.HadHit() ? 1.f : static_cast<float>(k - 1) / static_cast<float>(n);
        }
        return 1;
    }

    // Update の前: 回って抜けそうな物を数え (段 1 の平行移動は Jolt の LinearCast)、段 2 で回る速さを落とし、段 3 の
    // 当たりの細かさを決める。`maxSteps`: 物理の設定「当たりの細かさの上限」。
    void GuardFastMotion(float dt, int maxSteps) {
        spinAtRisk = 0;
        spinWorst = 0;
        collisionSteps = 1;
        JPH::BodyIDVector active;
        system.GetActiveBodies(JPH::EBodyType::RigidBody, active);
        if (active.empty()) return;
        std::sort(active.begin(), active.end());  // (Jolt のスレッドに関係なく同じ順に)
        JPH::BodyInterface& bi = system.GetBodyInterfaceNoLock();  // (ステップの外: 誰も触っていない)
        const JPH::BodyLockInterfaceNoLock& locks = system.GetBodyLockInterfaceNoLock();
        int checked = 0;
        for (const JPH::BodyID id : active) {
            const JPH::Body* body = locks.TryGetBody(id);
            if (!body || !body->IsDynamic() || body->IsSensor()) continue;
            const JPH::Vec3 w = body->GetAngularVelocity();
            const float speed = w.Length();
            if (speed < 1e-3f) continue;
            const JPH::Shape& shape = *body->GetShape();
            const JPH::AABox bounds = shape.GetLocalBounds();  // (重心のまわり)
            const float reach = JPH::Vec3::sMax(bounds.mMin.Abs(), bounds.mMax.Abs()).Length();
            const float thickness = std::max(shape.GetInnerRadius(), kMinThickness);
            const float lead = SpinLead(speed, reach, dt);
            const int n = SpinSubsteps(lead, thickness);
            if (n == 0) continue;
            ++spinAtRisk;
            spinWorst = std::max(spinWorst, lead / thickness);
            if (checked++ >= kMaxSpinBodies) continue;  // (多すぎる: 残りは段 3 に任せる)
            if (const float keep = SpinRoom(*body, n, dt); keep < 1) bi.SetAngularVelocity(id, w * keep);
        }
        collisionSteps = CollisionSteps(spinAtRisk, spinWorst, maxSteps);
    }

    // 穴 1 (トリガー): Update の前の、動く物の重心の所。Update の後に、動いた道で通り過ぎたトリガーを探す。
    struct SweepStart {
        JPH::BodyID id;
        JPH::RMat44 at;
    };
    std::vector<SweepStart> sweeps;

    void NoteSweeps() {
        sweeps.clear();
        if (triggers.empty()) return;
        JPH::BodyIDVector active;
        system.GetActiveBodies(JPH::EBodyType::RigidBody, active);
        const JPH::BodyLockInterfaceNoLock& locks = system.GetBodyLockInterfaceNoLock();
        for (const JPH::BodyID id : active) {
            const JPH::Body* body = locks.TryGetBody(id);
            if (body && body->IsDynamic() && !body->IsSensor()) sweeps.push_back({id, body->GetCenterOfMassTransform()});
        }
    }

    // 速く動いた物 (1 刻みで形の厚さの 3/4 より多く: Jolt のすり抜け防止と同じ決まり) が、動いた道の途中で通り過ぎた
    // トリガー (始めにも終わりにも触れていない物)。エンティティの組 (小さい方が先)。
    // Jolt はトリガーを刻みの初めの位置で調べる: 終わりに重なっている物は、Jolt が次の刻みで「入った」を出すので数えない。
    std::vector<std::pair<int, int>> SweptTriggers() {
        std::vector<std::pair<int, int>> out;
        const JPH::BodyLockInterfaceNoLock& locks = system.GetBodyLockInterfaceNoLock();
        for (const SweepStart& st : sweeps) {
            const JPH::Body* body = locks.TryGetBody(st.id);
            if (!body) continue;
            const JPH::Vec3 moved = JPH::Vec3(body->GetCenterOfMassPosition() - st.at.GetTranslation());
            const float thickness = std::max(body->GetShape()->GetInnerRadius(), kMinThickness);
            if (moved.Length() <= thickness * 0.75f) continue;
            const JPH::RShapeCast cast(body->GetShape(), JPH::Vec3::sReplicate(1.0f), st.at, moved);
            JPH::ShapeCastSettings settings;
            settings.mBackFaceModeTriangles = JPH::EBackFaceMode::CollideWithBackFaces;
            JPH::AllHitCollisionCollector<JPH::CastShapeCollector> hits;
            const SensorsOnly filter(st.id);
            const JPH::DefaultObjectLayerFilter layers(pairs, body->GetObjectLayer());
            system.GetNarrowPhaseQuery().CastShape(cast, settings, JPH::RVec3::sZero(), hits, {}, layers, filter);
            const auto self = owner.find(Key(st.id));
            if (self == owner.end()) continue;
            for (const JPH::ShapeCastResult& h : hits.mHits) {
                const auto other = owner.find(Key(h.mBodyID2));
                if (other == owner.end() || other->second == self->second || h.mFraction <= 0 || contacts.Knows(Key(st.id), Key(h.mBodyID2))) continue;
                JPH::AnyHitCollisionCollector<JPH::CollideShapeCollector> still;
                system.GetNarrowPhaseQuery().CollideShape(body->GetShape(), JPH::Vec3::sReplicate(1.0f), body->GetCenterOfMassTransform(), JPH::CollideShapeSettings(),
                                                          JPH::RVec3::sZero(), still, {}, {}, OnlyBody(h.mBodyID2));
                if (still.HadHit()) continue;
                out.push_back({std::min(self->second, other->second), std::max(self->second, other->second)});
            }
        }
        std::sort(out.begin(), out.end());
        out.erase(std::unique(out.begin(), out.end()), out.end());
        return out;
    }

    // --- 触れたもの -------------------------------------------------------------------------------
    // `swept`: 1 刻みの間に通り過ぎたトリガーの組 (入って出た: OnTriggerEnter のあと OnTriggerExit)。
    void Tell(std::vector<HookCall>* hooks, const std::vector<std::pair<int, int>>& swept = {}) {
        std::vector<std::pair<uint32_t, uint32_t>> began, ended;
        contacts.Take(began, ended);
        if (!hooks) return;
        struct Event {
            int kind, a, b;
        };
        std::vector<Event> events;
        auto add = [&](const std::pair<uint32_t, uint32_t>& p, bool begin) {
            const auto ea = owner.find(p.first), eb = owner.find(p.second);
            if (ea == owner.end() || eb == owner.end() || ea->second == eb->second) return;
            const bool trigger = triggers.contains(p.first) || triggers.contains(p.second);
            const int kind = trigger ? (begin ? RM_HOOK_TRIGGER_ENTER : RM_HOOK_TRIGGER_EXIT) : (begin ? RM_HOOK_HIT : RM_HOOK_COLLISION_EXIT);
            events.push_back({kind, std::min(ea->second, eb->second), std::max(ea->second, eb->second)});
        };
        for (const auto& p : ended) add(p, false);
        for (const auto& p : began) add(p, true);
        // Jolt のスレッドが何をしても同じ順番にする: 終了が先、そのあとエンティティ順。
        std::sort(events.begin(), events.end(), [](const Event& x, const Event& y) {
            auto ending = [](int kind) { return kind == RM_HOOK_TRIGGER_EXIT || kind == RM_HOOK_COLLISION_EXIT ? 0 : 1; };
            const int kx = ending(x.kind), ky = ending(y.kind);
            if (kx != ky) return kx < ky;
            if (x.a != y.a) return x.a < y.a;
            if (x.b != y.b) return x.b < y.b;
            return x.kind < y.kind;
        });
        events.erase(std::unique(events.begin(), events.end(), [](const Event& x, const Event& y) { return x.kind == y.kind && x.a == y.a && x.b == y.b; }),
                     events.end());
        for (const Event& ev : events) {
            hooks->push_back({ev.a, ev.kind, ev.b});
            hooks->push_back({ev.b, ev.kind, ev.a});
        }
        for (const int kind : {RM_HOOK_TRIGGER_ENTER, RM_HOOK_TRIGGER_EXIT}) {
            for (const auto& [a, b] : swept) {
                hooks->push_back({a, kind, b});
                hooks->push_back({b, kind, a});
            }
        }
    }
};

// ------------------------------------------------------------------------------------------------
PhysicsWorld::PhysicsWorld() : impl_(std::make_unique<Impl>()) {}
PhysicsWorld::~PhysicsWorld() = default;

void PhysicsWorld::Step(Scene& scene, float dt, Vec3 gravity, std::vector<HookCall>* hooks, const game_production::AssetAccess* assets,
                        const RuntimeRegistry* registry, std::vector<game_production::SystemEvent>* events) {
    Impl& w = *impl_;
    if (assets) w.assets = assets;
    w.SyncAll(scene, dt);
    w.SyncStatic(scene, registry);
    w.SyncJoints(scene);
    if (dt <= 0) return;
    w.Freeze(scene);
    w.stepped = true;
    // 重力: シーンの重力と、重力の場 (docs/GRAVITY.md)。変わったら止まっている物体は、それを感じるよう起きる。
    w.gravityNow = gravity;
    w.CollectFields(scene);
    w.SetJoltGravity(w.HasFields() ? Vec3{0, 0, 0} : gravity);
    // 下に降りている物 (DropThrough) を当たりの確かめに渡す。
    w.contacts.dropping.clear();
    for (const auto& [e, left] : w.dropTimers) w.contacts.dropping.insert(e);
    // すり抜けの形は毎ステップ調べ直す (Jolt が前の当たりを覚えて使い回さないように。動く物も)。
    for (const auto& [k, f] : w.contacts.surfaces) {
        if (f.oneWay) w.system.GetBodyInterface().InvalidateContactCache(f.body);
    }
    w.StepCharacters(dt, gravity);
    if (w.HasFields()) w.ApplyFieldGravity(gravity);
    w.AlignBodies(gravity, dt);
    // 速い物が薄い壁を抜けない (NEXT_DESIGN 12 章): 速く回る物 (段 2・3) と、通り過ぎるトリガー (穴 1) の支度。
    const PhysicsSettings* settings = scene.Setting<PhysicsSettings>();
    w.GuardFastMotion(dt, settings ? settings->maxCollisionSteps : PhysicsSettings{}.maxCollisionSteps);
    w.NoteSweeps();
    Jolt& j = JoltOnce();
    const auto t0 = std::chrono::steady_clock::now();
    {
        RM_PROFILE("Jolt の計算", profile::Category::Inherit);
        w.system.Update(dt, w.collisionSteps, j.temp, j.jobs);
    }
    w.stepMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    for (auto& [e, left] : w.dropTimers) left -= dt;
    std::erase_if(w.dropTimers, [](const auto& kv) { return kv.second <= 1e-6f; });
    w.BreakJoints(scene, dt, events);
    w.WriteBack(scene);
    {
        const JPH::BodyInterface& bi = w.system.GetBodyInterfaceNoLock();  // (ステップの外)
        w.contacts.Settle([&](uint32_t key) { return bi.IsActive(JPH::BodyID(key)); });
    }
    w.Tell(hooks, w.SweptTriggers());
    std::vector<uint32_t> others;
    w.contacts.TakeReports(w.reports, others);
    for (size_t i = 0; i < w.reports.size(); ++i) {
        const auto o = w.owner.find(others[i]);
        w.reports[i].other = o != w.owner.end() ? o->second : 0;
    }
    std::erase_if(w.reports, [](const StaticContact& c) { return c.other == 0; });
    w.contacts.TakeCharacterReports(w.reports);
    std::sort(w.reports.begin(), w.reports.end(), [](const StaticContact& a, const StaticContact& b) {  // (いつも同じ順に)
        return std::tie(a.owner, a.key, a.other) < std::tie(b.owner, b.key, b.other);
    });
}

void PhysicsWorld::SetLayers(const std::vector<std::string>& names, const CollisionLayers& layers) { impl_->SetLayers(names, layers); }

uint32_t PhysicsWorld::LayersHitBy(const Scene& scene, int entity) const {
    return impl_->pairs.table.hits[static_cast<size_t>(impl_->LayerOf(scene, entity))];
}

const std::vector<StaticContact>& PhysicsWorld::StaticContacts() const { return impl_->reports; }

bool PhysicsWorld::Launch(Scene& scene, int entity, Vec3 velocity) {
    Impl& w = *impl_;
    if (!w.SyncOne(scene, entity)) return false;
    if (const auto c = w.chars.find(entity); c != w.chars.end()) {
        c->second.launch = std::max(velocity.y, 0.f);
        return true;
    }
    const auto it = w.bodies.find(entity);
    if (it == w.bodies.end() || it->second.motion != Motion::Dynamic) return false;
    JPH::BodyInterface& bi = w.system.GetBodyInterface();
    bi.ActivateBody(it->second.id);
    bi.SetLinearVelocity(it->second.id, J(velocity));
    return true;
}

bool PhysicsWorld::DropThrough(Scene& scene, int entity) {
    Impl& w = *impl_;
    if (!w.SyncOne(scene, entity)) return false;
    w.dropTimers[entity] = kDropThroughSeconds;
    // 止まって眠っている剛体は起こす (眠っていると当たりを調べ直さない)。
    if (const auto it = w.bodies.find(entity); it != w.bodies.end() && it->second.motion == Motion::Dynamic) {
        w.system.GetBodyInterface().ActivateBody(it->second.id);
    }
    return true;
}

bool PhysicsWorld::DroppingThrough(int entity) const { return impl_->dropTimers.contains(entity); }

void PhysicsWorld::SetKinematicCarry(int entity, KinematicCarry how) {
    if (how == KinematicCarry::Friction) {
        impl_->carries.erase(entity);
    } else {
        impl_->carries[entity] = how;
    }
}

namespace {

// 動く床の上の物を探す: 動く剛体 (トリガーでない) だけ。床そのものは除く。
class DynamicOthers final : public JPH::BodyFilter {
public:
    explicit DynamicOthers(JPH::BodyID self) : self_(self) {}
    bool ShouldCollide(const JPH::BodyID& id) const override { return id != self_; }
    bool ShouldCollideLocked(const JPH::Body& body) const override { return body.IsDynamic() && !body.IsSensor(); }

private:
    JPH::BodyID self_;
};

// 枠の向き (軸を直交にした回転。z は x × y: 鏡に写した枠でも回転になる)。つぶれた枠: 回さない。
JPH::Quat TurnOfFrame(const WorldFrame& f) {
    const JPH::Vec3 x = J(f.x).NormalizedOr(JPH::Vec3::sZero());
    JPH::Vec3 y = J(f.y);
    y = (y - x * y.Dot(x)).NormalizedOr(JPH::Vec3::sZero());
    if (x.IsNearZero() || y.IsNearZero()) return JPH::Quat::sIdentity();
    const JPH::Vec3 z = x.Cross(y);
    const JPH::Mat44 m(JPH::Vec4(x, 0), JPH::Vec4(y, 0), JPH::Vec4(z, 0), JPH::Vec4(0, 0, 0, 1));
    return m.GetQuaternion().Normalized();
}

}  // namespace

std::vector<int> PhysicsWorld::RidersOn(const Scene& scene, int entity, Vec3 up) const {
    const Impl& w = *impl_;
    std::vector<int> out;
    const auto it = w.bodies.find(entity);
    if (it == w.bodies.end() || it->second.trigger) return out;
    const JPH::BodyID platform = it->second.id;
    // 子孫 (親と一緒に動く) か。
    auto under = [&](int id) {
        size_t guard = 0;
        for (const SceneEntity* x = scene.Find(id); x && guard++ <= scene.Entities().size(); x = scene.Find(x->data.parent)) {
            if (x->data.parent == entity) return true;
        }
        return false;
    };
    // その物体の上に立っているキャラクター。
    for (const auto& [id, c] : w.chars) {
        if (c.ch->GetGroundBodyID() == platform && c.ch->GetGroundState() == JPH::CharacterVirtual::EGroundState::OnGround && !under(id)) out.push_back(id);
    }
    // 物体に触れている動く剛体 (その物体の形を、いまの所で当てて調べる。少し離れていてもよい)。
    JPH::RefConst<JPH::Shape> shape;
    JPH::RMat44 at;
    JPH::ObjectLayer layer = 0;
    {
        const JPH::BodyLockRead lock(w.system.GetBodyLockInterface(), platform);
        if (!lock.Succeeded()) return out;
        shape = lock.GetBody().GetShape();
        at = lock.GetBody().GetCenterOfMassTransform();
        layer = lock.GetBody().GetObjectLayer();
    }
    JPH::CollideShapeSettings settings;
    settings.mMaxSeparationDistance = 0.05f;
    JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> hits;
    const DynamicOthers filter(platform);
    w.system.GetNarrowPhaseQuery().CollideShape(shape, JPH::Vec3::sReplicate(1.0f), at, settings, at.GetTranslation(), hits, {},
                                                JPH::DefaultObjectLayerFilter(w.pairs, layer), filter);
    const JPH::Vec3 n = J(up).NormalizedOr(JPH::Vec3::sAxisY());
    for (const JPH::CollideShapeResult& h : hits.mHits) {
        // 押し出される向き (床から相手へ) が上 45 度以内: 上に乗っている。
        if (h.mPenetrationAxis.NormalizedOr(JPH::Vec3::sZero()).Dot(n) < 0.7071f) continue;
        const auto o = w.owner.find(Key(h.mBodyID2));
        if (o == w.owner.end() || o->second == entity || w.chars.contains(o->second) || under(o->second)) continue;
        out.push_back(o->second);
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

bool PhysicsWorld::Carry(Scene& scene, int entity, const WorldFrame& from, const WorldFrame& to) {
    Impl& w = *impl_;
    SceneEntity* e = scene.Find(entity);
    EntityPlace place;
    if (!e || !Impl::PlaceOf(scene, entity, place)) return false;
    const Pose pose = place.flat ? PoseOf(place.world2) : PoseOf(place.world3);
    JPH::Quat d = (TurnOfFrame(to) * TurnOfFrame(from).Conjugated()).Normalized();
    const JPH::Vec3 position = J(to.origin) + d * (J(pose.position) - J(from.origin));
    const Component* cc = e->FindComponent(reflect::TypeOf<Character>().name);
    if (w.chars.contains(entity) || (cc && cc->Known())) {
        // キャラクターは立ったまま: 上 (+Y) のまわりの分だけ回す (2D は回さない)。
        if (place.flat) {
            d = JPH::Quat::sIdentity();
        } else {
            const JPH::Vec3 x = d * JPH::Vec3::sAxisX();
            const JPH::Vec3 flat(x.GetX(), 0, x.GetZ());
            d = flat.LengthSq() > 1e-8f ? JPH::Quat::sRotation(JPH::Vec3::sAxisY(), std::atan2(-flat.GetZ(), flat.GetX())) : JPH::Quat::sIdentity();
        }
    }
    const std::string t3 = reflect::TypeOf<space3d::Transform>().name, t2 = reflect::TypeOf<space2d::Transform2D>().name;
    Impl::WritePose(*e, place, R(position), (d * QuatOf(pose.turn)).Normalized(), t3, t2);
    return true;
}

bool PhysicsWorld::AddForce(Scene& scene, int entity, Vec3 force, bool impulse) {
    Impl& w = *impl_;
    if (!w.SyncOne(scene, entity)) return false;
    const auto it = w.bodies.find(entity);
    if (it == w.bodies.end() || it->second.motion != Motion::Dynamic) return false;
    JPH::BodyInterface& bi = w.system.GetBodyInterface();
    if (impulse) {
        bi.AddImpulse(it->second.id, J(force));
    } else {
        bi.AddForce(it->second.id, J(force));
    }
    return true;
}

std::optional<Vec3> PhysicsWorld::Velocity(Scene& scene, int entity) {
    Impl& w = *impl_;
    if (!w.SyncOne(scene, entity)) return std::nullopt;
    if (const auto c = w.chars.find(entity); c != w.chars.end()) return R(c->second.ch->GetLinearVelocity());
    const auto it = w.bodies.find(entity);
    if (it == w.bodies.end()) return std::nullopt;
    return R(w.system.GetBodyInterface().GetLinearVelocity(it->second.id));
}

bool PhysicsWorld::SetVelocity(Scene& scene, int entity, Vec3 velocity) {
    Impl& w = *impl_;
    if (!w.SyncOne(scene, entity)) return false;
    if (const auto c = w.chars.find(entity); c != w.chars.end()) {
        c->second.walk = velocity;  // キャラクター: その歩き (落下はキャラクター自身のもの)
        return true;
    }
    const auto it = w.bodies.find(entity);
    if (it == w.bodies.end() || it->second.motion == Motion::Static) return false;
    w.system.GetBodyInterface().SetLinearVelocity(it->second.id, J(velocity));
    return true;
}

namespace {

// レイはトリガーと、除くエンティティ (自分のキャラクターの体) の物体を飛ばす。
class RayFilter final : public JPH::BodyFilter {
public:
    RayFilter(const std::unordered_map<uint32_t, int>& owner, int ignore) : owner_(owner), ignore_(ignore) {}
    bool ShouldCollide(const JPH::BodyID& id) const override {
        if (ignore_ == 0) return true;
        const auto o = owner_.find(Key(id));
        return o == owner_.end() || o->second != ignore_;
    }
    bool ShouldCollideLocked(const JPH::Body& body) const override { return !body.IsSensor(); }

private:
    const std::unordered_map<uint32_t, int>& owner_;
    int ignore_;
};

}  // namespace

std::optional<PhysicsWorld::RayHit> PhysicsWorld::Raycast(Vec3 origin, Vec3 direction, float maxDistance, int ignoreEntity, uint32_t layers) const {
    const Impl& w = *impl_;
    const Vec3 d = space3d::Normalize(direction);
    if (space3d::Length(d) == 0 || !(maxDistance > 0)) return std::nullopt;
    const float reach = std::min(maxDistance, 1e6f);
    const JPH::RRayCast ray(J(origin), J(d) * reach);
    JPH::RayCastResult hit;
    const RayFilter filter(w.owner, ignoreEntity);
    if (!w.system.GetNarrowPhaseQuery().CastRay(ray, hit, {}, MaskFilter(layers), filter)) return std::nullopt;
    RayHit out;
    const JPH::RVec3 point = ray.GetPointOnRay(hit.mFraction);
    out.point = R(point);
    out.distance = hit.mFraction * reach;
    const JPH::BodyLockRead lock(w.system.GetBodyLockInterface(), hit.mBodyID);
    if (lock.Succeeded()) {
        const JPH::Body& body = lock.GetBody();
        out.normal = R(body.GetWorldSpaceSurfaceNormal(hit.mSubShapeID2, point));
        out.entity = static_cast<int>(body.GetUserData());
        out.material = GridMaterialIndex(body.GetShape()->GetMaterial(hit.mSubShapeID2));
    }
    if (const auto o = w.owner.find(Key(hit.mBodyID)); o != w.owner.end()) out.entity = o->second;
    out.materialName = MaterialNameOf(w.materialNames, Key(hit.mBodyID), out.material);
    return out;
}

std::optional<PhysicsWorld::RayHit> PhysicsWorld::SphereCast(Vec3 origin, Vec3 direction, float radius, float maxDistance, int ignoreEntity,
                                                             uint32_t layers) const {
    const Impl& w = *impl_;
    const Vec3 d = space3d::Normalize(direction);
    if (space3d::Length(d) == 0 || !(maxDistance > 0) || !(radius > 0)) return std::nullopt;
    JoltOnce();
    const float reach = std::min(maxDistance, 1e6f);
    const JPH::SphereShape sphere(radius);
    sphere.SetEmbedded();  // (スタックの上の形: 参照を数えない)
    const JPH::RShapeCast cast = JPH::RShapeCast::sFromWorldTransform(&sphere, JPH::Vec3::sReplicate(1.0f), JPH::RMat44::sTranslation(J(origin)), J(d) * reach);
    JPH::ShapeCastSettings settings;
    settings.mBackFaceModeTriangles = JPH::EBackFaceMode::IgnoreBackFaces;
    settings.mBackFaceModeConvex = JPH::EBackFaceMode::IgnoreBackFaces;
    JPH::ClosestHitCollisionCollector<JPH::CastShapeCollector> hit;
    const RayFilter filter(w.owner, ignoreEntity);
    w.system.GetNarrowPhaseQuery().CastShape(cast, settings, JPH::RVec3::sZero(), hit, {}, MaskFilter(layers), filter);
    if (!hit.HadHit()) return std::nullopt;
    const JPH::ShapeCastResult& h = hit.mHit;
    RayHit out;
    out.distance = std::max(h.mFraction, 0.f) * reach;
    out.point = R(h.mContactPointOn2);
    const JPH::Vec3 axis = h.mPenetrationAxis;
    out.normal = axis.LengthSq() > 1e-12f ? R(-axis.Normalized()) : Vec3{-d.x, -d.y, -d.z};
    const JPH::BodyLockRead lock(w.system.GetBodyLockInterface(), h.mBodyID2);
    if (lock.Succeeded()) {
        out.entity = static_cast<int>(lock.GetBody().GetUserData());
        out.material = GridMaterialIndex(lock.GetBody().GetShape()->GetMaterial(h.mSubShapeID2));
    }
    if (const auto o = w.owner.find(Key(h.mBodyID2)); o != w.owner.end()) out.entity = o->second;
    out.materialName = MaterialNameOf(w.materialNames, Key(h.mBodyID2), out.material);
    return out;
}

namespace {

// 球に重なる物: トリガーは `triggers` のときだけ。除くエンティティの物体は飛ばす。
class OverlapFilter final : public JPH::BodyFilter {
public:
    OverlapFilter(const std::unordered_map<uint32_t, int>& owner, int ignore, bool triggers) : owner_(owner), ignore_(ignore), triggers_(triggers) {}
    bool ShouldCollide(const JPH::BodyID& id) const override {
        if (ignore_ == 0) return true;
        const auto o = owner_.find(Key(id));
        return o == owner_.end() || o->second != ignore_;
    }
    bool ShouldCollideLocked(const JPH::Body& body) const override { return triggers_ || !body.IsSensor(); }

private:
    const std::unordered_map<uint32_t, int>& owner_;
    int ignore_;
    bool triggers_;
};

}  // namespace

std::vector<int> PhysicsWorld::OverlapSphere(Vec3 center, float radius, int ignoreEntity, bool triggers, uint32_t layers) const {
    const Impl& w = *impl_;
    std::vector<int> out;
    if (!(radius > 0) || !std::isfinite(radius)) return out;
    JoltOnce();
    const JPH::SphereShape sphere(radius);
    sphere.SetEmbedded();  // (スタックの上の形: 参照を数えない)
    JPH::CollideShapeSettings settings;
    JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> hits;
    const OverlapFilter filter(w.owner, ignoreEntity, triggers);
    w.system.GetNarrowPhaseQuery().CollideShape(&sphere, JPH::Vec3::sReplicate(1.0f), JPH::RMat44::sTranslation(J(center)), settings, JPH::RVec3::sZero(),
                                                hits, {}, MaskFilter(layers), filter);
    for (const JPH::CollideShapeResult& h : hits.mHits) {
        if (const auto o = w.owner.find(Key(h.mBodyID2)); o != w.owner.end()) {
            out.push_back(o->second);
            continue;
        }
        const JPH::BodyLockRead lock(w.system.GetBodyLockInterface(), h.mBodyID2);
        if (lock.Succeeded() && lock.GetBody().GetUserData() != 0) out.push_back(static_cast<int>(lock.GetBody().GetUserData()));
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

bool PhysicsWorld::AddTorque(Scene& scene, int entity, Vec3 torque, bool impulse) {
    Impl& w = *impl_;
    if (!w.SyncOne(scene, entity)) return false;
    const auto it = w.bodies.find(entity);
    if (it == w.bodies.end() || it->second.motion != Motion::Dynamic) return false;
    JPH::BodyInterface& bi = w.system.GetBodyInterface();
    if (impulse) {
        bi.ActivateBody(it->second.id);
        bi.AddAngularImpulse(it->second.id, J(torque));
    } else {
        bi.AddTorque(it->second.id, J(torque));
    }
    return true;
}

bool PhysicsWorld::AddForceAtPoint(Scene& scene, int entity, Vec3 force, Vec3 point, bool impulse) {
    Impl& w = *impl_;
    if (!w.SyncOne(scene, entity)) return false;
    const auto it = w.bodies.find(entity);
    if (it == w.bodies.end() || it->second.motion != Motion::Dynamic) return false;
    JPH::BodyInterface& bi = w.system.GetBodyInterface();
    if (impulse) {
        bi.ActivateBody(it->second.id);
        bi.AddImpulse(it->second.id, J(force), J(point));
    } else {
        bi.AddForce(it->second.id, J(force), J(point));
    }
    return true;
}

std::optional<Vec3> PhysicsWorld::AngularVelocity(Scene& scene, int entity) {
    Impl& w = *impl_;
    if (!w.SyncOne(scene, entity)) return std::nullopt;
    const auto it = w.bodies.find(entity);
    if (it == w.bodies.end()) return std::nullopt;
    const Vec3 v = R(w.system.GetBodyInterface().GetAngularVelocity(it->second.id));
    return Vec3{v.x / kDeg, v.y / kDeg, v.z / kDeg};
}

bool PhysicsWorld::SetAngularVelocity(Scene& scene, int entity, Vec3 degreesPerSecond) {
    Impl& w = *impl_;
    if (!w.SyncOne(scene, entity)) return false;
    const auto it = w.bodies.find(entity);
    if (it == w.bodies.end() || it->second.motion == Motion::Static) return false;
    JPH::BodyInterface& bi = w.system.GetBodyInterface();
    if (bi.GetMotionType(it->second.id) == JPH::EMotionType::Static) return false;  // (動かないトリガー)
    bi.ActivateBody(it->second.id);
    bi.SetAngularVelocity(it->second.id, J(degreesPerSecond) * kDeg);
    return true;
}

std::optional<bool> PhysicsWorld::Sleeping(int entity) const {
    const Impl& w = *impl_;
    const auto it = w.bodies.find(entity);
    if (it == w.bodies.end() || it->second.motion == Motion::Static) return std::nullopt;
    return !w.system.GetBodyInterface().IsActive(it->second.id);
}

bool PhysicsWorld::WakeUp(Scene& scene, int entity) {
    Impl& w = *impl_;
    if (!w.SyncOne(scene, entity)) return false;
    if (w.chars.contains(entity)) return true;  // (キャラクターは眠らない)
    const auto it = w.bodies.find(entity);
    if (it == w.bodies.end() || it->second.motion == Motion::Static) return false;
    w.system.GetBodyInterface().ActivateBody(it->second.id);
    return true;
}

PhysicsWorld::MoveResult PhysicsWorld::MoveTo(Scene& scene, int entity, Vec3 position) {
    Impl& w = *impl_;
    MoveResult out;
    SceneEntity* e = scene.Find(entity);
    EntityPlace place;
    if (!e || !Impl::PlaceOf(scene, entity, place)) return out;
    w.SyncOne(scene, entity);
    const Pose pose = place.flat ? PoseOf(place.world2) : PoseOf(place.world3);
    const Vec3 from = pose.position;
    Vec3 to = position;
    if (place.flat) to.z = from.z;  // (2D: 平面の中だけ)
    const Vec3 reach{to.x - from.x, to.y - from.y, to.z - from.z};
    const float length = space3d::Length(reach);
    // 投げる形とその向き: キャラクターの体か、物体の形 (トリガーは止まらないので投げない)。
    JPH::RefConst<JPH::Shape> shape;
    JPH::Quat turn = QuatOf(pose.turn);
    const auto ch = w.chars.find(entity);
    const auto body = w.bodies.find(entity);
    if (ch != w.chars.end()) {
        shape = ch->second.ch->GetShape();
        turn = ch->second.ch->GetRotation();
    } else if (body != w.bodies.end() && !body->second.trigger) {
        const JPH::BodyLockRead lock(w.system.GetBodyLockInterface(), body->second.id);
        if (lock.Succeeded()) {
            shape = lock.GetBody().GetShape();
            turn = lock.GetBody().GetRotation();
        }
    }
    Vec3 stop = to;
    if (shape && length > 1e-6f) {
        const JPH::Vec3 dir = J(reach) / length;
        const JPH::RShapeCast cast = JPH::RShapeCast::sFromWorldTransform(shape, JPH::Vec3::sReplicate(1.0f), JPH::RMat44::sRotationTranslation(turn, J(from)), J(reach));
        JPH::ShapeCastSettings settings;
        settings.mBackFaceModeTriangles = JPH::EBackFaceMode::CollideWithBackFaces;  // (片面の板の裏からも止まる)
        JPH::AllHitCollisionCollector<JPH::CastShapeCollector> hits;
        const RayFilter filter(w.owner, entity);
        // (その物が当たる相手の手前でだけ止まる。動かない物を動かすときも、動く物として調べる)
        const MaskFilter layers(LayersHitBy(scene, entity));
        w.system.GetNarrowPhaseQuery().CastShape(cast, settings, JPH::RVec3::sZero(), hits, {}, layers, filter);
        const JPH::ShapeCastResult* best = nullptr;
        for (const JPH::ShapeCastResult& h : hits.mHits) {
            const JPH::Vec3 axis = h.mPenetrationAxis.NormalizedOr(JPH::Vec3::sZero());
            // はじめから触れていて、離れる・沿う向きに動く (床の上を横に) なら止めない。
            if (h.mFraction <= 1e-6f && axis.Dot(dir) <= 1e-3f) continue;
            // すり抜けの形は、受け止める側から入るときだけ止める。
            if (const Surface* f = w.contacts.Of(h.mBodyID2); f && f->oneWay && dir.Dot(f->up) >= 0) continue;
            if (!best || h.mFraction < best->mFraction) best = &h;
        }
        if (best) {
            const float moved = std::max(0.f, best->mFraction * length - kMoveToSkin);
            stop = {from.x + reach.x / length * moved, from.y + reach.y / length * moved, from.z + reach.z / length * moved};
            RayHit hit;
            hit.distance = moved;
            hit.point = R(best->mContactPointOn2);
            const JPH::Vec3 axis = best->mPenetrationAxis;
            hit.normal = axis.LengthSq() > 1e-12f ? R(-axis.Normalized()) : R(-dir);
            const auto o = w.owner.find(Key(best->mBodyID2));
            if (o != w.owner.end()) {
                hit.entity = o->second;
            } else {
                const JPH::BodyLockRead lock(w.system.GetBodyLockInterface(), best->mBodyID2);
                if (lock.Succeeded()) hit.entity = static_cast<int>(lock.GetBody().GetUserData());
            }
            out.hit = hit;
        }
    }
    // 置く: Transform と、すぐ物体にも (同じフレームのレイが新しい所を見る)。キネマティックは次のステップで Transform へ
    // 動かす (MoveKinematic: 道の物を押す)。
    const std::string t3 = reflect::TypeOf<space3d::Transform>().name, t2 = reflect::TypeOf<space2d::Transform2D>().name;
    Impl::WritePose(*e, place, stop, QuatOf(pose.turn), t3, t2);
    if (ch != w.chars.end()) {
        ch->second.ch->SetPosition(J(stop));
        ch->second.wrotePosition = stop;
    } else if (body != w.bodies.end()) {
        JPH::BodyInterface& bi = w.system.GetBodyInterface();
        if (bi.GetMotionType(body->second.id) != JPH::EMotionType::Kinematic) {
            bi.SetPosition(body->second.id, J(stop), body->second.motion == Motion::Static ? JPH::EActivation::DontActivate : JPH::EActivation::Activate);
            body->second.wrotePosition = stop;
        }
    }
    out.moved = true;
    out.position = stop;
    return out;
}

bool PhysicsWorld::Move(Scene& scene, int entity, Vec3 velocity) {
    Impl& w = *impl_;
    w.SyncOne(scene, entity);
    const auto c = w.chars.find(entity);
    if (c == w.chars.end()) return false;
    c->second.walk = velocity;
    return true;
}

bool PhysicsWorld::Jump(Scene& scene, int entity, float speed) {
    Impl& w = *impl_;
    w.SyncOne(scene, entity);
    const auto c = w.chars.find(entity);
    if (c == w.chars.end()) return false;
    c->second.jump = std::max(speed, 0.f);
    return true;
}

bool PhysicsWorld::Grounded(int entity) const {
    const auto c = impl_->chars.find(entity);
    return c != impl_->chars.end() && c->second.ch->GetGroundState() == JPH::CharacterVirtual::EGroundState::OnGround;
}

std::optional<Vec3> PhysicsWorld::GroundNormal(int entity) const {
    const auto c = impl_->chars.find(entity);
    if (c == impl_->chars.end() || !c->second.ch->IsSupported()) return std::nullopt;
    return R(c->second.ch->GetGroundNormal());
}

std::optional<Vec3> PhysicsWorld::GroundVelocity(int entity) const {
    const auto c = impl_->chars.find(entity);
    if (c == impl_->chars.end() || !c->second.ch->IsSupported()) return std::nullopt;
    return R(c->second.ch->GetGroundVelocity());
}

std::optional<Vec3> PhysicsWorld::CharacterGravity(Scene& scene, int entity) {
    Impl& w = *impl_;
    w.SyncOne(scene, entity);
    const auto c = w.chars.find(entity);
    if (c == w.chars.end()) return std::nullopt;
    const Vec3 g = GravityAt(scene, RPoint(c->second.ch->GetPosition()), c->second.flat).gravity;
    const float s = c->second.values.gravityScale;
    return Vec3{g.x * s, g.y * s, g.z * s};
}

GravitySample PhysicsWorld::GravityAt(Scene& scene, Vec3 position, bool flat) {
    Impl& w = *impl_;
    const PhysicsSettings* settings = scene.Setting<PhysicsSettings>();
    const Vec3 sceneGravity = w.stepped ? w.gravityNow : settings ? settings->gravity : PhysicsSettings{}.gravity;
    if (!w.fieldsCollected) w.CollectFields(scene);  // (まだステップしていない・入り切りした: 今のシーンから)
    return w.GravityHere(position, sceneGravity, flat);
}

bool PhysicsWorld::SetGravityFieldEnabled(Scene& scene, int entity, bool enabled) {
    SceneEntity* e = scene.Find(entity);
    game_production::Component* c = e ? e->FindComponent(reflect::TypeOf<GravityField>().name) : nullptr;
    if (!c || !c->Known()) return false;
    static_cast<GravityField*>(c->value.Get())->enabled = enabled;  // (Play のコピーのシーン: ■ で元に戻る。次のステップから効く)
    impl_->fieldsCollected = false;
    return true;
}

std::optional<bool> PhysicsWorld::GravityFieldEnabled(const Scene& scene, int entity) {
    const SceneEntity* e = scene.Find(entity);
    const game_production::Component* c = e ? e->FindComponent(reflect::TypeOf<GravityField>().name) : nullptr;
    if (!c || !c->Known()) return std::nullopt;
    return static_cast<const GravityField*>(c->value.Get())->enabled;
}

std::optional<Vec3> PhysicsWorld::CharacterUp(int entity) const {
    const auto c = impl_->chars.find(entity);
    if (c == impl_->chars.end()) return std::nullopt;
    return R(c->second.ch->GetUp());
}

std::optional<Vec2> PhysicsWorld::CharacterSize(Scene& scene, int entity) {
    Impl& w = *impl_;
    w.SyncOne(scene, entity);
    const auto c = w.chars.find(entity);
    if (c == w.chars.end()) return std::nullopt;
    const ShapeDims d = DimsOf(c->second.values);  // (体を作ったときと同じ下限)
    return Vec2{d.radius, (d.halfHeight + d.radius) * 2};
}

bool PhysicsWorld::SetVerticalSpeed(Scene& scene, int entity, float speed) {
    Impl& w = *impl_;
    w.SyncOne(scene, entity);
    const auto c = w.chars.find(entity);
    if (c == w.chars.end() || !std::isfinite(speed)) return false;
    c->second.vertical = speed;
    return true;
}

size_t PhysicsWorld::Bodies() const { return impl_->bodies.size(); }

// --- 関節 ---------------------------------------------------------------------------------------
size_t PhysicsWorld::Joints() const { return impl_->joints.size(); }

bool PhysicsWorld::JointActive(int entity, int nth) const { return impl_->joints.contains({entity, nth}); }

bool PhysicsWorld::BreakJoint(Scene& scene, int entity, int nth) {
    Impl& w = *impl_;
    Joint* j = Impl::JointOf(scene, entity, nth);
    if (!j || j->broken) return false;
    j->broken = true;
    if (const auto it = w.joints.find({entity, nth}); it != w.joints.end()) {
        w.Unjoin(it->second);
        w.joints.erase(it);
        w.RebuildApart();
    }
    return true;
}

std::optional<bool> PhysicsWorld::JointBroken(const Scene& scene, int entity, int nth) {
    const SceneEntity* e = scene.Find(entity);
    const Component* c = e && nth >= 0 ? e->FindComponent(reflect::TypeOf<Joint>().name, static_cast<size_t>(nth)) : nullptr;
    if (!c || !c->Known()) return std::nullopt;
    return static_cast<const Joint*>(c->value.Get())->broken;
}

bool PhysicsWorld::SetJointMotor(Scene& scene, int entity, int nth, JointMotor how, float value) {
    Impl& w = *impl_;
    Joint* j = Impl::JointOf(scene, entity, nth);
    if (!j) return false;
    j->motor = how;
    if (how == JointMotor::Speed) j->motorSpeed = value;
    if (how == JointMotor::Target) j->motorTarget = value;
    if (const auto it = w.joints.find({entity, nth}); it != w.joints.end()) {  // (すぐ効かせる: 次のステップを待たない)
        Impl::ApplyLive(it->second, *j);
        it->second.live = Impl::LiveOf(*j);
        w.Wake(it->second);
    }
    return true;
}

std::optional<float> PhysicsWorld::JointAngle(int entity, int nth) const {
    const auto it = impl_->joints.find({entity, nth});
    if (it == impl_->joints.end() || it->second.c->GetSubType() != JPH::EConstraintSubType::Hinge) return std::nullopt;
    return static_cast<const JPH::HingeConstraint&>(*it->second.c).GetCurrentAngle() / kDeg;
}

std::optional<float> PhysicsWorld::JointPosition(int entity, int nth) const {
    const auto it = impl_->joints.find({entity, nth});
    if (it == impl_->joints.end() || it->second.c->GetSubType() != JPH::EConstraintSubType::Slider) return std::nullopt;
    return static_cast<const JPH::SliderConstraint&>(*it->second.c).GetCurrentPosition();
}
size_t PhysicsWorld::Characters() const { return impl_->chars.size(); }
size_t PhysicsWorld::StaticPieces() const { return impl_->statics.size(); }
size_t PhysicsWorld::ActiveBodies() const { return impl_->system.GetNumActiveBodies(JPH::EBodyType::RigidBody); }
size_t PhysicsWorld::TouchingPairs() const { return impl_->contacts.Touching(); }
double PhysicsWorld::LastStepMs() const { return impl_->stepMs; }
int PhysicsWorld::SpinsAtRisk() const { return impl_->spinAtRisk; }
int PhysicsWorld::CollisionStepsUsed() const { return impl_->collisionSteps; }

float ShapeVolume(const ShapeDims& d) {
    JoltOnce();
    const JPH::RefConst<JPH::Shape> s = PlainShapeOf(d);
    return s ? s->GetVolume() : 0.f;
}

float ArchVolume(float thickness, int segments) {
    JoltOnce();
    const JPH::RefConst<JPH::Shape> s = ArchShape({thickness, segments});
    return s ? s->GetVolume() : 0.f;
}

// --- JoltAccess (JoltAccess.h: 乗り物) ---------------------------------------------------------------------
JPH::PhysicsSystem& JoltAccess::System(PhysicsWorld& world) { return world.impl_->system; }

JPH::BodyID JoltAccess::DynamicBody(PhysicsWorld& world, Scene& scene, int entity) {
    PhysicsWorld::Impl& w = *world.impl_;
    if (!w.SyncOne(scene, entity)) return {};
    const auto it = w.bodies.find(entity);
    if (it == w.bodies.end() || it->second.motion != Motion::Dynamic || it->second.flat || it->second.trigger) return {};
    return it->second.id;
}

JPH::ObjectLayer JoltAccess::MovingLayer(const PhysicsWorld& world, const Scene& scene, int entity) {
    return Layer::Of(world.impl_->LayerOf(scene, entity), true);
}

void JoltAccess::Attach(PhysicsWorld& world, int entity, const JPH::Ref<JPH::Constraint>& c, JPH::PhysicsStepListener* listener) {
    PhysicsWorld::Impl& w = *world.impl_;
    if (!c || Attached(world, c.GetPtr())) return;
    w.system.AddConstraint(c);
    if (listener) w.system.AddStepListener(listener);
    w.attached.push_back({entity, c, listener});
}

void JoltAccess::Detach(PhysicsWorld& world, const JPH::Constraint* c) {
    PhysicsWorld::Impl& w = *world.impl_;
    for (PhysicsWorld::Impl::Attachment& a : w.attached) {
        if (a.c.GetPtr() == c) w.Detach(a);
    }
    std::erase_if(w.attached, [&](const PhysicsWorld::Impl::Attachment& a) { return a.c.GetPtr() == c; });
}

bool JoltAccess::Attached(const PhysicsWorld& world, const JPH::Constraint* c) {
    for (const PhysicsWorld::Impl::Attachment& a : world.impl_->attached) {
        if (a.c.GetPtr() == c) return true;
    }
    return false;
}

void JoltAccess::Own(PhysicsWorld& world, int entity, JPH::BodyID body) {
    if (body.IsInvalid() || entity == 0) return;
    world.impl_->owner[Key(body)] = entity;
    world.impl_->foreign.insert(Key(body));
}

void JoltAccess::Disown(PhysicsWorld& world, JPH::BodyID body) {
    if (body.IsInvalid()) return;
    PhysicsWorld::Impl& w = *world.impl_;
    w.contacts.Forget(Key(body));
    w.owner.erase(Key(body));
    w.foreign.erase(Key(body));
}

uint64_t JoltAccess::OnClose(PhysicsWorld& world, std::function<void()> release) {
    PhysicsWorld::Impl& w = *world.impl_;
    const uint64_t key = w.nextCloser++;
    w.closers.emplace_back(key, std::move(release));
    return key;
}

void JoltAccess::Forget(PhysicsWorld& world, uint64_t key) {
    std::erase_if(world.impl_->closers, [&](const auto& c) { return c.first == key; });
}

PhysicsWorld* FindWorldOf(Scene& scene) { return static_cast<PhysicsWorld*>(scene.PlayStatesOf().Slot("rm_engine.physics.world").get()); }

PhysicsWorld& WorldOf(Scene& scene) { return scene.PlayState<PhysicsWorld>("rm_engine.physics.world"); }

void RunPhysics(game_production::SystemContext& ctx) {
    const PhysicsSettings* settings = ctx.scene.Setting<PhysicsSettings>();
    if (ctx.settings) {
        static const CollisionLayers kAll;
        const CollisionLayers* layers = ctx.settings->parts.Get<CollisionLayers>();
        WorldOf(ctx.scene).SetLayers(ctx.settings->layers, layers ? *layers : kAll);
    }
    WorldOf(ctx.scene).Step(ctx.scene, ctx.dt, settings ? settings->gravity : PhysicsSettings{}.gravity, ctx.hooks, ctx.assets, ctx.registry, ctx.events);
}

}  // namespace rm::physics
