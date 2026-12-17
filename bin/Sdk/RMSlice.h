// RMSlice.h - スクリプトから物を斬る (プラグイン ゲーム制作 × 形の加工 が提供する。設計 docs/SLICE.md)。
//
// 斬れるのは部品「斬れる」の付いた、メッシュ (3D モデル・箱などの形) のある物。斬ると 2 つの物になる:
// 元の物が裏のかけら、新しい物が表のかけら (刃の normal の側)。切り口にはふたが付く (閉じた形のとき)。
//
//   #include "RMSlice.h"
//   rm::Slice::Blade b = rm::Slice::Blade::Plane(point, normal);   // point を通り normal を表にする平らな刃
//   rm::Slice::Pieces p = rm::Slice::Cut(log, b);                   // p.front (新しい物)・p.back (log 自身)。斬れない: p.ok = false
//   b.shape = rm::Slice::Shape::Wave; b.height = 0.1f; b.waves = 3; // 波の切り口 (くの字: Bent・弧: Arc)
//   int n = rm::Slice::CutAll(b);                                   // 刃の範囲 (b.width・b.depth。0: どこまでも) の物すべて
//   rm::Slice::CutWith(bladeEntity);                                // 部品「刃」を付けた物の面で
//   int k = rm::Slice::Cuts(piece);                                 // 何回斬ってできたかけらか
//
//   void OnEvent(rm::Entity self, const rm::Event& e) { if (e.Is("Sliced")) { rm::Entity other = e.entity; ... } }
//
// - かけらは部品「斬れる」の「斬れる回数」まで、また斬れる。剛体の重さは体積で分ける
// - 骨で動く物は斬れない。かけらの形は保存しない (Play を止めると元に戻る)
// プラグインがない (または部品「斬れる」の無い物) と何も起きず、false / 0 を返す。
#pragma once

#include "RM.h"
#include "RMSliceAbi.h"

#include <cmath>
#include <vector>

namespace rm {
namespace Slice {

namespace detail {
inline const RmSliceApi* Get() { return Part<RmSliceApi>(RM_PART_SLICE, RM_PART_SLICE_VERSION); }
}  // namespace detail

enum class Shape { Straight = 0, Bent = 1, Wave = 2, Arc = 3 };

struct Blade {
    Vec3 origin;                 // 刃の線が通る所 (ワールド)
    Vec3 across{1, 0, 0};        // 線の向き
    Vec3 normal{0, 1, 0};        // 表の向き (across に直交でなくてよい)
    Shape shape = Shape::Straight;
    float length = 1;            // くの字・波・弧を作る幅 (m)
    float bendAngle = 45;        // くの字: 度
    float bendAt = 0.5f;         // くの字: 0..1
    float height = 0.1f;         // 波: 山から谷まで・弧: 膨らみ (m)
    int waves = 2;
    int segments = 12;
    float width = 0;             // 斬る範囲 (線の向き。0: どこまでも)
    float depth = 0;             // 斬る範囲 (伸ばす向き。0: どこまでも)

    // `point` を通り `normal` を表にする平らな刃 (線の向きは normal に直交するどれか)。
    static Blade Plane(Vec3 point, Vec3 normal) {
        Blade b;
        b.origin = point;
        b.normal = normal;
        const Vec3 other = std::fabs(normal.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0};
        b.across = {other.y * normal.z - other.z * normal.y, other.z * normal.x - other.x * normal.z, other.x * normal.y - other.y * normal.x};
        return b;
    }
};

struct Pieces {
    bool ok = false;
    Entity front;  // 表のかけら (新しい物)
    Entity back;   // 裏のかけら (斬った物自身)
};

namespace detail {
inline RmSliceBlade Raw(const Blade& b) {
    RmSliceBlade r{};
    r.origin[0] = b.origin.x, r.origin[1] = b.origin.y, r.origin[2] = b.origin.z;
    r.across[0] = b.across.x, r.across[1] = b.across.y, r.across[2] = b.across.z;
    r.normal[0] = b.normal.x, r.normal[1] = b.normal.y, r.normal[2] = b.normal.z;
    r.shape = static_cast<int32_t>(b.shape);
    r.length = b.length;
    r.bendAngle = b.bendAngle;
    r.bendAt = b.bendAt;
    r.height = b.height;
    r.waves = b.waves;
    r.segments = b.segments;
    r.width = b.width;
    r.depth = b.depth;
    return r;
}
inline std::vector<Pieces> List(const uint64_t* raw, int count) {
    std::vector<Pieces> out;
    for (int i = 0; i < count; ++i) out.push_back({true, Entity(raw[i * 2]), Entity(raw[i * 2 + 1])});
    return out;
}
}  // namespace detail

inline Pieces Cut(Entity target, const Blade& blade) {
    Pieces p;
    const RmSliceApi* t = detail::Get();
    const RmSliceBlade raw = detail::Raw(blade);
    uint64_t front = 0, back = 0;
    if (!t || t->cut(Api()->ctx, target.id, &raw, &front, &back) == 0) return p;
    return {true, Entity(front), Entity(back)};
}
// 刃の範囲の物すべて。`out` (null 可): 斬れた物ごとの 2 つ (多くても 64)。
inline int CutAll(const Blade& blade, std::vector<Pieces>* out = nullptr) {
    const RmSliceApi* t = detail::Get();
    if (!t) return 0;
    const RmSliceBlade raw = detail::Raw(blade);
    uint64_t pieces[128] = {};
    const int n = t->cutAll(Api()->ctx, &raw, pieces, 128);
    if (out) *out = detail::List(pieces, n < 64 ? n : 64);
    return n;
}
inline int CutWith(Entity bladeEntity, std::vector<Pieces>* out = nullptr) {
    const RmSliceApi* t = detail::Get();
    if (!t) return 0;
    uint64_t pieces[128] = {};
    const int n = t->cutWith(Api()->ctx, bladeEntity.id, pieces, 128);
    if (out) *out = detail::List(pieces, n < 64 ? n : 64);
    return n;
}
inline int Cuts(Entity piece) {
    const RmSliceApi* t = detail::Get();
    return t ? t->cuts(Api()->ctx, piece.id) : -1;
}

}  // namespace Slice
}  // namespace rm
