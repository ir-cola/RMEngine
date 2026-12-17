#pragma once
// 物理 - 口 `rm_engine.physics.static_shapes`: エンティティの部品でない、ほかのプラグインが作る動かない形
// (タイルマップの区画の当たり・地形の区画の高さの格子。後で木のカプセル: docs/TERRAIN.md 3 章・5-5)。
// 物理はタイルも地形も知らない: 持ち主 (エンティティ)・鍵 (区画など)・版・形だけを受け取る。
//
//   // つなぎの runtime/Register.cpp で:
//   static const physics::StaticShapesInfo kShapes{&CreateMySource};
//   registry.Contribute(physics::kStaticShapesPoint, kShapes);
//
// 固定の刻みごとに (システム「物理」の Step の始め)、物理はワールドごとに 1 つ作った StaticShapeSource に
// 今の形を尋ねる。持ち主・鍵ごとに動かない物体 1 つ (形は寄せ集め: StaticCompoundShape) を作り、
// 版が変わったときだけ作り直す。答えに無くなった物は消す。物体は持ち主の場所と向き (Transform 2D / 3D の
// ワールド) に置き、形は持ち主の大きさを掛けて作る (StaticOwner::positionOnly: 場所だけ。地形)。当たった相手
// (OnHit の other・光線) は持ち主。形が 1 つだけの物体は寄せ集めにしない (高さの格子をそのまま物体の形に)。
// 物体はつなぎ目の引っかかりを減らす (Jolt の mEnhancedInternalEdgeRemoval)。すり抜け床 (oneWay)・表面の速さ
// (コンベアー)・触れた知らせ (report) もここで (形 = 物体 1 つごと)。急がない形 (StaticPiece::later) は裏のスレッドで作り、
// できた刻みに足す (大きな地形で Play の始めに全部の区画の形を作って止まらないように)。

#include "base/Math.h"
#include "core/RuntimeRegistry.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Systems.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace rm::physics {

inline constexpr char kStaticShapesPoint[] = "rm_engine.physics.static_shapes";

// 平面 (2D) の長方形: 持ち主の平面の中 (単位)。厚さは 2D の物体と同じ (Shapes.h の kPlaneHalfDepth)。
struct StaticBox2D {
    Vec2 min, max;
};

// 高さの格子 (3D。地形の区画): 正方形の `samples` x `samples` 点。点 (i, j) は持ち主の中の
// offset + (i x cell, heights[j x samples + i], j x cell) (i が +X、j が +Z)。マス (i, j) は点 (i, j) と
// (i + 1, j + 1) を結ぶ対角線で 2 つの三角形に分ける (Jolt の HeightFieldShape の分け方)。穴の点を角に持つ
// 三角形は無い。Jolt は高さを縮めて持つ (ずれは `maxError` m 以下になるように細かさを選ぶ)。
struct StaticHeightGrid {
    int samples = 0;             // 1 辺の点の数 (2 以上)
    float cell = 1.f;            // 点と点の間 (m)
    Vec3 offset{0, 0, 0};        // 点 (0, 0) の場所 (持ち主の中)
    std::vector<float> heights;  // samples x samples。行が j (j の小さい行から)
    std::vector<uint8_t> holes;  // 同じ並びの穴 (0 以外: 穴)。空: 穴なし
    // マスごとの材質の番号 ((samples - 1) x (samples - 1)、0〜255)。空: 全部 0。光線の当たり (PhysicsWorld::RayHit::material) で分かる。
    std::vector<uint8_t> materials;
    float maxError = 0.01f;      // 高さを縮めたときのずれの上限 (m)
};

// 立ったカプセル (3D。後で木の幹): 真ん中・円柱の部分の半分の高さ・半径 (持ち主の中)。
struct StaticCapsule {
    Vec3 center{0, 0, 0};
    float halfHeight = 0.5f, radius = 0.5f;
};

// 形の中身。種類ごとの並び (2D の箱と凸の多角形・3D の高さの格子とカプセル)。
struct StaticGeometry {
    std::vector<StaticBox2D> boxes2D;
    std::vector<std::vector<Vec2>> polygons2D;  // 凸 (3 点以上)
    std::vector<StaticHeightGrid> heightGrids;
    std::vector<StaticCapsule> capsules;
    float friction = 0.5f;
    float bounciness = 0.f;
    bool oneWay = false;           // `oneWayUp` の側からだけ当たる (すり抜け床)
    Vec2 oneWayUp{0, 1};           // 受け止める側 (持ち主の平面の中。持ち主と一緒に回る。長さは何でもよい。docs/ONE_WAY.md)
    Vec2 surfaceVelocity{0, 0};    // 表面の速さ (持ち主の平面の中。ベルトコンベアー)
    bool report = false;           // 触れ始めを PhysicsWorld::StaticContacts で知らせる (仕掛け)
    // 材質の番号 (高さの格子の `materials`) -> 名前 (地形: 層の名前)。光線の当たり (PhysicsWorld::RayHit::materialName) で
    // 分かる (地面の種類: 足音・砂ぼこり)。空・番号が並びの外: 名前は空。
    std::vector<std::string> materialNames;
    bool Empty() const { return boxes2D.empty() && polygons2D.empty() && heightGrids.empty() && capsules.empty(); }
};

// `report` の形に、このステップで触れ始めた物 (仕掛けを働かせる側が読む)。
struct StaticContact {
    int owner = 0;          // 形の持ち主
    uint64_t key = 0;       // 持ち主の中の鍵
    int other = 0;          // 触れたエンティティ
    Vec3 point{0, 0, 0};    // 形の側の当たった点 (ワールド)
    Vec3 normal{0, 1, 0};   // 形から相手へ (ワールド)
    Vec3 otherCenter{0, 0, 0};
    float speed = 0;        // 近づいていた速さ (m/s)
};

// 形の中身を、物理が要るときに作る物 (StaticPiece::make)。どのスレッドから呼ばれてもよい (変えない写しだけを読むこと)。
class StaticMaker {
public:
    virtual ~StaticMaker() = default;
    virtual StaticGeometry Make() const = 0;
};

// 持ち主の中の 1 つ (区画)。`version` が前と同じなら、物理は `geometry` / `make` を見ずに前の物体を使う。
struct StaticPiece {
    uint64_t key = 0;
    uint64_t version = 0;
    std::shared_ptr<const StaticGeometry> geometry;  // (作った側が覚えておけば、毎回作らずに渡せる)
    // `geometry` が null のときの作り方 (物理が物体を作るときだけ呼ぶ: 大きな地形の区画を、使うまで作らない)。
    std::shared_ptr<const StaticMaker> make;
    // 急がない (大きな地形の遠い区画: docs/TERRAIN.md 段階 10 の残り): 物理は形を裏のスレッドで作り、できた刻みに足す
    // (頼んだ順。それまでその形は無い。前の版の物体があれば、新しい形ができるまでそれを使う)。false: その刻みの中で作る。
    bool later = false;
};

struct StaticOwner {
    int entity = 0;  // この場所 (ワールドの行列) に置く。当たった相手もこれ
    // 持ち主の場所だけを使う (向きと大きさは使わない: 地形は軸にそろえて置く。docs/TERRAIN.md 4-1)。
    bool positionOnly = false;
    // true: pieces は前の刻みから変わった物 (と急ぐようになった物) だけ。載っていない物は前のまま (消さない)。物の集まりが
    // 変わる (区画の数が変わった) ときと初めては false で全部を出す。何万もの区画を毎刻み見直さないため (大きな地形)。
    // positionOnly の持ち主だけが使う (大きさが変わっても、載っていない物は作り直さない)。
    bool changesOnly = false;
    std::vector<StaticPiece> pieces;
};

class StaticShapeSource {
public:
    virtual ~StaticShapeSource() = default;
    // 今ある動かない形を `out` に足す。有効でない物は出さない。毎回同じ形なら同じ版を返すこと。
    virtual void Collect(const game_production::Scene& scene, const game_production::AssetAccess* assets, std::vector<StaticOwner>& out) = 0;
};

struct StaticShapesInfo {
    std::unique_ptr<StaticShapeSource> (*create)() = nullptr;  // 物理のワールド (Play のコピー) ごとに 1 つ
};

}  // namespace rm::physics
