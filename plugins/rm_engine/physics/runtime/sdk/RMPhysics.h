// RMPhysics.h - スクリプト用の物理 (プラグイン 物理 が提供する。中身は Jolt Physics)。
//
// エンティティに コライダー (か コライダー (2D)) を付け、動かしたいなら インスペクターで 剛体 も付ける。
// そのうえで:
//
//   #include "RMPhysics.h"
//   rm::Physics::AddImpulse(self, {0, 5, 0});          // 上へ蹴る (N·s)。すぐ効く
//   rm::Physics::AddForce(self, {10, 0, 0});           // 押す (N)。次の固定ステップの間かかる
//   rm::Vec3 v = rm::Physics::Velocity(self);          // m/s
//   rm::Physics::SetVelocity(bullet, {0, 0, -20});     // rm::Spawn で作ったばかりの弾。すぐ体を持つ
//   rm::Physics::RayHit hit;
//   if (rm::Physics::Raycast(from, {0, -1, 0}, 10.0f, &hit)) { hit.entity, hit.point, hit.normal, hit.distance }
//
// フック (スクリプトに書く。フレームの固定ステップのあとに呼ばれる):
//   void OnHit(rm::Entity self, rm::Entity other);           // 触れ始めた (離れるまでは 1 回)
//   void OnCollisionExit(rm::Entity self, rm::Entity other); // 離れた (OnHit の対)
//   void OnTriggerEnter(rm::Entity self, rm::Entity other);  // トリガー 付きの コライダー: 入ってきた ...
//   void OnTriggerExit(rm::Entity self, rm::Entity other);   // ... 出ていった (速い弾が 1 刻みで通り過ぎても両方来る)
// 固定の刻みごと、物理が進む直前に (1 フレームに 0 回以上。dt = 刻みの秒数。力を毎刻み同じだけかけるならここで):
//   void OnFixedUpdate(rm::Entity self, float dt);
//
// キャラクター (キャラクター 部品: 坂や段を歩き、地面に立つ):
//   rm::Character::Move(self, {x, 0, z});      // 歩く速さ (m/s)。変えるまで続く (重力は別)
//   rm::Character::Jump(self, 5.0f);           // 秒速 5 m で上へ。地面にいるとき
//   bool onGround = rm::Character::Grounded(self);
//   rm::Character::Launch(self, 5.0f);         // 地面にいなくても跳ぶ (空中ジャンプ)。版 2
//   rm::Physics::SphereCast(from, dir, 0.2f, 4.0f, self, &hit);  // 球を飛ばす (自分は除く)。版 2
//
// 関節 (部品「関節」。n: その物の何番目の関節か、0 から)。版 3:
//   rm::Joint::Break(door, 0);                     // 外す (OnJointBreak は送らない)
//   bool gone = rm::Joint::Broken(door, 0);        // 外れたか (壊れる力を超えた / Break)
//   rm::Joint::SetMotorSpeed(wheel, 0, 180.0f);    // モーターを速さで: ヒンジは度/秒、スライダーは長さ/秒
//   rm::Joint::SetMotorTarget(lift, 0, 2.0f);      // モーターを目標へ: ヒンジは度、スライダーは長さ (Play の始めが 0)
//   float deg = rm::Joint::Angle(door, 0);         // ヒンジの今の角度 (度。Play の始めが 0)
//   float pos = rm::Joint::Position(lift, 0);      // スライダーの今の位置 (Play の始めが 0)
// 壊れる力を超えて外れた関節は、スクリプトの OnEvent に "OnJointBreak" で知らせる (関節を持つ物と相手の両方に):
//   void OnEvent(rm::Entity self, const rm::Event& e) {
//       if (e.Is("OnJointBreak")) { e.number: 関節の番号、e.entity: 相手 (世界なら無効)、e.text: "self" (自分の関節) / "other" (相手の関節) }
//   }
//
// すり抜け (コライダーの「片側からだけ当たる」・すり抜け床のタイル) を下に降りる。版 4:
//   if (downPressed && jumpPressed) rm::Physics::DropThrough(self);  // 0.3 秒、すり抜けの形を通り抜ける
//
// 回る・重なり・眠る・重力・壁の手前で止まる移動。版 5 (角度は度。回転の速さは度/秒、ワールドの軸のまわり):
//   rm::Physics::AddTorque(self, {0, 50, 0});                 // ひねる (N·m)。次の固定ステップの間
//   rm::Physics::AddAngularImpulse(self, {0, 5, 0});          // すぐ回す (N·m·s)
//   rm::Physics::AddForceAtPoint(self, {0, 0, 10}, edge);     // 重心からずれた所を押す (回りもする)
//   rm::Physics::SetAngularVelocity(top, {0, 720, 0});         // こまを 1 秒に 2 回転
//   if (rm::Physics::IsSleeping(box)) rm::Physics::WakeUp(box);
//   for (rm::Entity e : rm::Physics::OverlapSphere(center, 3.0f, self)) { ... }  // 爆風の届く物 (トリガーは除く)
//   rm::Physics::SetGravity({0, -1.6f, 0});                   // 月の重力 (Play の間。シーンの「重力」)
//   if (rm::Physics::MoveTo(self, target, &hit)) { ... }      // 位置を書く代わりに: 壁の手前で止まる (true: 止まった)
// キャラクターの大きさと縦の速さ。版 6:
//   rm::Vec2 size = rm::Character::Size(self);         // x = 半径、y = 足から頭までの高さ (キャラクターでない: 0, 0)
//   rm::Character::SetVerticalSpeed(self, -2.0f);      // 次のステップの縦の速さ (下向きも。壁で滑り落ちる など)
// 重力の場 (部品「重力の場」: 星のまわりを歩く・筒の内側・天井を歩く部屋)。版 7:
//   rm::Physics::GravityHere g = rm::Physics::GravityAt(position);  // その場所の重力 (g.gravity m/s²・g.from どの形の場か・g.field)
//   rm::Vec3 up = rm::Character::Up(self);                // キャラクターの上 (重力の反対へ回る)
//   rm::Physics::SetGravityFieldEnabled(gate, false);     // 重力の場を切る (重力の向きを変えるスイッチ)
// 当たった所の地面の種類 (材質)。版 8 (古いエンジンでは material = -1・materialName は空のまま):
//   if (rm::Physics::Raycast(feet, {0, -1, 0}, 2.0f, &hit)) {
//       hit.materialName;  // 地形: そのマスの一番濃い層の名前 ("草地" など。足音・砂ぼこり)。ほかの物: 空 (後で「物の性質」)
//       hit.material;      // 地形: その層の場所 (0〜)。材質の無い物: -1
//   }
// 2D の重力の場 (2D の物に付けた部品「重力の場」は 2D の物だけに効く)。版 9:
//   rm::Physics::GravityHere2D g = rm::Physics::GravityAt2D(position);  // 2D の物のその場所の重力
// 当たるレイヤーを選ぶ (物の「レイヤー」。物どうしが当たるかは、ゲームの設定の「当たる組み合わせ」)。版 10:
//   const auto walls = rm::Physics::Mask("Ground", "Wall");       // この 2 つのレイヤーだけ (""  は既定のレイヤー)
//   if (rm::Physics::Raycast(from, dir, 50.0f, walls, &hit)) { ... }
//   rm::Physics::SphereCast(from, dir, 0.2f, 4.0f, self, rm::Physics::MaskExcept("Glass"), &hit);  // ガラス以外 (カメラ)
//   for (rm::Entity e : rm::Physics::OverlapSphere(center, 3.0f, self, rm::Physics::Mask("Enemy"))) { ... }
//   rm::Physics::MaskOf(self)                                      // 自分が当たる相手 (通り抜ける物は見ない)
//   self.SetLayer("Ghost");                                        // Play 中に変えてよい (次の固定ステップから)
//
// 2D でも同じ呼び出しが z = 0 で使える (2D の物体は平面に留まる): AddImpulse(self, {0, 5, 0})。
// プラグイン 物理 がない (または体のないエンティティ) と何も起きず、取得は 0 を返す。
#pragma once

#include "RM.h"
#include "RMPhysicsAbi.h"

#include <algorithm>
#include <string>
#include <vector>

namespace rm {

namespace Physics {
namespace detail {
inline const RmPhysicsApi* Api() { return Part<RmPhysicsApi>(RM_PART_PHYSICS, RM_PART_PHYSICS_VERSION); }
inline const RmPhysicsApi2* Api2() { return Part<RmPhysicsApi2>(RM_PART_PHYSICS, RM_PART_PHYSICS_VERSION2); }
inline const RmPhysicsApi3* Api3() { return Part<RmPhysicsApi3>(RM_PART_PHYSICS, RM_PART_PHYSICS_VERSION3); }
inline const RmPhysicsApi4* Api4() { return Part<RmPhysicsApi4>(RM_PART_PHYSICS, RM_PART_PHYSICS_VERSION4); }
inline const RmPhysicsApi5* Api5() { return Part<RmPhysicsApi5>(RM_PART_PHYSICS, RM_PART_PHYSICS_VERSION5); }
inline const RmPhysicsApi6* Api6() { return Part<RmPhysicsApi6>(RM_PART_PHYSICS, RM_PART_PHYSICS_VERSION6); }
inline const RmPhysicsApi7* Api7() { return Part<RmPhysicsApi7>(RM_PART_PHYSICS, RM_PART_PHYSICS_VERSION7); }
inline const RmPhysicsApi8* Api8() { return Part<RmPhysicsApi8>(RM_PART_PHYSICS, RM_PART_PHYSICS_VERSION8); }
inline const RmPhysicsApi9* Api9() { return Part<RmPhysicsApi9>(RM_PART_PHYSICS, RM_PART_PHYSICS_VERSION9); }
inline const RmPhysicsApi10* Api10() { return Part<RmPhysicsApi10>(RM_PART_PHYSICS, RM_PART_PHYSICS_VERSION10); }
}  // namespace detail

// 当たるレイヤーの印 (Mask / MaskExcept / MaskOf で作る)。
struct LayerMask {
    explicit constexpr LayerMask(uint32_t b) : bits(b) {}
    uint32_t bits;
};
// その名前のレイヤーだけ ("": 既定)。一覧に無い名前は使わない (コンソールに 1 度知らせる)。
template <class... Names>
LayerMask Mask(const Names&... names) {
    const RmPhysicsApi10* a = detail::Api10();
    uint32_t bits = 0;
    if (a) ((bits |= a->layerMask(rm::Api()->ctx, std::string(names).c_str())), ...);
    return LayerMask(bits);
}
// その名前のレイヤー以外の全部。
template <class... Names>
LayerMask MaskExcept(const Names&... names) {
    return LayerMask(~Mask(names...).bits);
}
// `e` のレイヤーが当たる相手 (ゲームの設定の「当たる組み合わせ」)。
inline LayerMask MaskOf(Entity e) {
    const RmPhysicsApi10* a = detail::Api10();
    return LayerMask(a ? a->layersHitBy(rm::Api()->ctx, e.id) : ~0u);
}

struct RayHit {
    Entity entity;
    Vec3 point{0, 0, 0}, normal{0, 0, 0};
    float distance = 0;
    // 当たった所の材質 (Raycast / RaycastIgnoring だけ。版 8): 地形はそのマスの一番濃い層の場所 (0〜) と名前。無い: -1 と空。
    int material = -1;
    std::string materialName;
};
namespace detail {
inline void ReadHit(const RmRayHit& h, RayHit* hit) {
    hit->entity = Entity(h.entity);
    hit->point = {h.point[0], h.point[1], h.point[2]};
    hit->normal = {h.normal[0], h.normal[1], h.normal[2]};
    hit->distance = h.distance;
}
// 材質の名前まで読むレイ。cast(RmRayHit*, int32_t* material, char* name, uint32_t capacity, uint32_t* nameLength)。
template <class Cast>
bool ReadRay(const Cast& cast, RayHit* hit) {
    RmRayHit h{};
    int32_t material = -1;
    char small[64];
    uint32_t length = 0;
    if (!cast(&h, &material, small, static_cast<uint32_t>(sizeof(small)), &length)) return false;
    if (!hit) return true;
    ReadHit(h, hit);
    hit->material = material;
    if (length < sizeof(small)) {
        hit->materialName.assign(small, length);
    } else {  // (長い名前: もう一度)
        std::string big(static_cast<size_t>(length) + 1, '\0');
        cast(&h, &material, big.data(), static_cast<uint32_t>(big.size()), &length);
        big.resize(std::min<size_t>(length, big.size() - 1));
        hit->materialName = std::move(big);
    }
    return true;
}
// 材質つきのレイ (版 8)。null: 版 8 の無いエンジン (呼ぶ側が前の版で)。
inline const RmPhysicsApi8* RayWithMaterial(RayHit* hit) { return hit ? Api8() : nullptr; }
inline bool RaycastMaterial(const RmPhysicsApi8* a, const float o[3], const float d[3], float maxDistance, uint64_t ignore, RayHit* hit) {
    return ReadRay(
        [&](RmRayHit* h, int32_t* material, char* name, uint32_t capacity, uint32_t* length) {
            return a->raycastMaterial(rm::Api()->ctx, o, d, maxDistance, ignore, h, material, name, capacity, length) != 0;
        },
        hit);
}
// 重なる物を全部読む。ask(uint64_t* out, int max) は見つけた数を返す。
template <class Ask>
std::vector<Entity> ReadOverlap(const Ask& ask) {
    std::vector<uint64_t> found(64);
    int n = ask(found.data(), 64);
    if (n > 64) {  // (多い: 全部入る大きさでもう一度)
        found.resize(static_cast<size_t>(n));
        n = ask(found.data(), n);
    }
    std::vector<Entity> out;
    for (int i = 0; i < n && i < static_cast<int>(found.size()); ++i) out.push_back(Entity(found[static_cast<size_t>(i)]));
    return out;
}
}  // namespace detail

inline bool AddForce(Entity e, Vec3 force) {
    const float f[3] = {force.x, force.y, force.z};
    const RmPhysicsApi* a = detail::Api();
    return a && a->addForce(rm::Api()->ctx, e.id, f, 0) != 0;
}
inline bool AddImpulse(Entity e, Vec3 impulse) {
    const float f[3] = {impulse.x, impulse.y, impulse.z};
    const RmPhysicsApi* a = detail::Api();
    return a && a->addForce(rm::Api()->ctx, e.id, f, 1) != 0;
}
inline Vec3 Velocity(Entity e) {
    float v[3] = {0, 0, 0};
    const RmPhysicsApi* a = detail::Api();
    if (a) a->getVelocity(rm::Api()->ctx, e.id, v);
    return {v[0], v[1], v[2]};
}
inline bool SetVelocity(Entity e, Vec3 velocity) {
    const float v[3] = {velocity.x, velocity.y, velocity.z};
    const RmPhysicsApi* a = detail::Api();
    return a && a->setVelocity(rm::Api()->ctx, e.id, v) != 0;
}
// 光線に沿った最初のもの (トリガーは除く)。`maxDistance` までの距離で調べる。`hit` に当たった所の材質 (地面の種類) も。
inline bool Raycast(Vec3 origin, Vec3 direction, float maxDistance, RayHit* hit = nullptr) {
    const float o[3] = {origin.x, origin.y, origin.z}, d[3] = {direction.x, direction.y, direction.z};
    if (const RmPhysicsApi8* m = detail::RayWithMaterial(hit)) return detail::RaycastMaterial(m, o, d, maxDistance, 0, hit);
    RmRayHit h{};
    const RmPhysicsApi* a = detail::Api();
    if (!a || !a->raycast(rm::Api()->ctx, o, d, maxDistance, &h)) return false;
    if (hit) {
        hit->entity = Entity(h.entity);
        hit->point = {h.point[0], h.point[1], h.point[2]};
        hit->normal = {h.normal[0], h.normal[1], h.normal[2]};
        hit->distance = h.distance;
    }
    return true;
}
// Raycast と同じ。ただし `ignore` の体 (自分のキャラクター) には当たらない。
inline bool RaycastIgnoring(Vec3 origin, Vec3 direction, float maxDistance, Entity ignore, RayHit* hit = nullptr) {
    const float o[3] = {origin.x, origin.y, origin.z}, d[3] = {direction.x, direction.y, direction.z};
    if (const RmPhysicsApi8* m = detail::RayWithMaterial(hit)) return detail::RaycastMaterial(m, o, d, maxDistance, ignore.id, hit);
    RmRayHit h{};
    const RmPhysicsApi2* a = detail::Api2();
    if (!a || !a->raycastIgnoring(rm::Api()->ctx, o, d, maxDistance, ignore.id, &h)) return false;
    if (hit) detail::ReadHit(h, hit);
    return true;
}
// 半径 `radius` の球を `direction` へ動かして最初に当たるもの (トリガーと `ignore` の体は除く)。distance は球の
// 中心が動けた距離 (始めから重なっていれば 0)。カメラを壁の手前に引くときなど。
inline bool SphereCast(Vec3 origin, Vec3 direction, float radius, float maxDistance, Entity ignore = {}, RayHit* hit = nullptr) {
    const float o[3] = {origin.x, origin.y, origin.z}, d[3] = {direction.x, direction.y, direction.z};
    RmRayHit h{};
    const RmPhysicsApi2* a = detail::Api2();
    if (!a || !a->sphereCast(rm::Api()->ctx, o, d, radius, maxDistance, ignore.id, &h)) return false;
    if (hit) detail::ReadHit(h, hit);
    return true;
}
// 当たるレイヤーを選ぶ形 (版 10): Raycast / RaycastIgnoring / SphereCast と同じで、`layers` のレイヤーの物にだけ当たる。
inline bool RaycastIgnoring(Vec3 origin, Vec3 direction, float maxDistance, Entity ignore, LayerMask layers, RayHit* hit = nullptr) {
    const float o[3] = {origin.x, origin.y, origin.z}, d[3] = {direction.x, direction.y, direction.z};
    const RmPhysicsApi10* a = detail::Api10();
    if (!a) return false;
    return detail::ReadRay(
        [&](RmRayHit* h, int32_t* material, char* name, uint32_t capacity, uint32_t* length) {
            return a->raycastLayers(rm::Api()->ctx, o, d, maxDistance, ignore.id, layers.bits, h, material, name, capacity, length) != 0;
        },
        hit);
}
inline bool Raycast(Vec3 origin, Vec3 direction, float maxDistance, LayerMask layers, RayHit* hit = nullptr) {
    return RaycastIgnoring(origin, direction, maxDistance, Entity{}, layers, hit);
}
inline bool SphereCast(Vec3 origin, Vec3 direction, float radius, float maxDistance, Entity ignore, LayerMask layers, RayHit* hit = nullptr) {
    const float o[3] = {origin.x, origin.y, origin.z}, d[3] = {direction.x, direction.y, direction.z};
    RmRayHit h{};
    const RmPhysicsApi10* a = detail::Api10();
    if (!a || !a->sphereCastLayers(rm::Api()->ctx, o, d, radius, maxDistance, ignore.id, layers.bits, &h)) return false;
    if (hit) detail::ReadHit(h, hit);
    return true;
}
// 下に降りる: その物 (キャラクターか剛体) は 0.3 秒、すり抜けの形 (「片側からだけ当たる」のコライダー・すり抜け床の
// タイル) を通り抜ける。すり抜け床の上で「下 + ジャンプ」のときなどに。false: 体もキャラクターも無い。
inline bool DropThrough(Entity e) {
    const RmPhysicsApi4* a = detail::Api4();
    return a && a->dropThrough(rm::Api()->ctx, e.id) != 0;
}

// --- 版 5 ---
// ひねる力 (トルク、N·m。ワールドの軸のまわり)。次の固定ステップの間かかる。動く剛体だけ。
inline bool AddTorque(Entity e, Vec3 torque) {
    const float t[3] = {torque.x, torque.y, torque.z};
    const RmPhysicsApi5* a = detail::Api5();
    return a && a->addTorque(rm::Api()->ctx, e.id, t, 0) != 0;
}
// すぐ回す (角の力積、N·m·s)。
inline bool AddAngularImpulse(Entity e, Vec3 impulse) {
    const float t[3] = {impulse.x, impulse.y, impulse.z};
    const RmPhysicsApi5* a = detail::Api5();
    return a && a->addTorque(rm::Api()->ctx, e.id, t, 1) != 0;
}
// ワールドの点 `point` を押す (N。次の固定ステップの間)。重心からずれていれば回りもする。
inline bool AddForceAtPoint(Entity e, Vec3 force, Vec3 point) {
    const float f[3] = {force.x, force.y, force.z}, p[3] = {point.x, point.y, point.z};
    const RmPhysicsApi5* a = detail::Api5();
    return a && a->addForceAtPoint(rm::Api()->ctx, e.id, f, p, 0) != 0;
}
// ワールドの点 `point` を蹴る (N·s。すぐ効く)。
inline bool AddImpulseAtPoint(Entity e, Vec3 impulse, Vec3 point) {
    const float f[3] = {impulse.x, impulse.y, impulse.z}, p[3] = {point.x, point.y, point.z};
    const RmPhysicsApi5* a = detail::Api5();
    return a && a->addForceAtPoint(rm::Api()->ctx, e.id, f, p, 1) != 0;
}
// 回転の速さ (度/秒、ワールドの軸のまわり)。剛体が無い (キャラクターも) と 0, 0, 0。
inline Vec3 AngularVelocity(Entity e) {
    float v[3] = {0, 0, 0};
    const RmPhysicsApi5* a = detail::Api5();
    if (a) a->getAngularVelocity(rm::Api()->ctx, e.id, v);
    return {v[0], v[1], v[2]};
}
// 回転の速さを決める (度/秒)。剛体の「回る速さの上限」で切られる。動かない物は false。
inline bool SetAngularVelocity(Entity e, Vec3 degreesPerSecond) {
    const float v[3] = {degreesPerSecond.x, degreesPerSecond.y, degreesPerSecond.z};
    const RmPhysicsApi5* a = detail::Api5();
    return a && a->setAngularVelocity(rm::Api()->ctx, e.id, v) != 0;
}
// 眠っている (止まって、物理が動かしていない) か。動かない物・キャラクターは false。
inline bool IsSleeping(Entity e) {
    const RmPhysicsApi5* a = detail::Api5();
    return a && a->isSleeping(rm::Api()->ctx, e.id) != 0;
}
// 起こす (止まっている物に、ゆっくり動く床を感じさせるときなど)。
inline bool WakeUp(Entity e) {
    const RmPhysicsApi5* a = detail::Api5();
    return a && a->wakeUp(rm::Api()->ctx, e.id) != 0;
}
// シーンの「重力」(m/s²)。物理が無いときは (0, -9.81, 0)。
inline Vec3 Gravity() {
    float v[3] = {0, -9.81f, 0};
    const RmPhysicsApi5* a = detail::Api5();
    if (a) a->getGravity(rm::Api()->ctx, v);
    return {v[0], v[1], v[2]};
}
// シーンの「重力」を変える (Play の間だけ。■ で元に戻る)。次の固定ステップから効く。
inline bool SetGravity(Vec3 gravity) {
    const float g[3] = {gravity.x, gravity.y, gravity.z};
    const RmPhysicsApi5* a = detail::Api5();
    return a && a->setGravity(rm::Api()->ctx, g) != 0;
}
// 中心 `center`・半径 `radius` の球に重なる物 (エンティティの番号の順)。`ignore` は除く (自分など)。
// `includeTriggers`: トリガーも入れる (既定は除く: Raycast と同じ)。
inline std::vector<Entity> OverlapSphere(Vec3 center, float radius, Entity ignore = {}, bool includeTriggers = false) {
    const RmPhysicsApi5* a = detail::Api5();
    if (!a) return {};
    const float c[3] = {center.x, center.y, center.z};
    return detail::ReadOverlap(
        [&](uint64_t* out, int max) { return a->overlapSphere(rm::Api()->ctx, c, radius, ignore.id, includeTriggers ? 1 : 0, out, max); });
}
// 同じ (版 10)。`layers` のレイヤーの物だけ。
inline std::vector<Entity> OverlapSphere(Vec3 center, float radius, Entity ignore, LayerMask layers, bool includeTriggers = false) {
    const RmPhysicsApi10* a = detail::Api10();
    if (!a) return {};
    const float c[3] = {center.x, center.y, center.z};
    return detail::ReadOverlap([&](uint64_t* out, int max) {
        return a->overlapSphereLayers(rm::Api()->ctx, c, radius, ignore.id, includeTriggers ? 1 : 0, layers.bits, out, max);
    });
}
// 位置を書く (Transform) と瞬間移動 (途中の壁を抜ける)。これは今の所からその形を投げて `position` へ動かし、途中に固い物
// (トリガーと自分は除く) があれば、その手前で止まる。向きと速さは変えない。true: 途中で当たって止まった (hit に止めた物。
// distance は動けた距離)。false: `position` まで行けた (か、そんな物が無い)。キャラクターを歩かせるなら Character::Move。
inline bool MoveTo(Entity e, Vec3 position, RayHit* hit = nullptr) {
    const float p[3] = {position.x, position.y, position.z};
    RmRayHit h{};
    const RmPhysicsApi5* a = detail::Api5();
    if (!a || a->moveTo(rm::Api()->ctx, e.id, p, &h) != 2) return false;
    if (hit) detail::ReadHit(h, hit);
    return true;
}

// --- 重力の場 (版 7) ---
// どの形の場から来た重力か (Scene: 場の外 = シーンの重力)。
enum class GravityFrom { Scene = 0, Direction = 1, Point = 2, Line = 3, Surface = 4, Outward = 5 };
struct GravityHere {
    Vec3 gravity{0, -9.81f, 0};  // m/s² (重力の倍率を掛ける前)
    GravityFrom from = GravityFrom::Scene;
    Entity field;                // その場の物 (シーン: 無効)
    // 物の上を考える形 (点・線・面・外へ): 簡易カメラはこの間、追う物の上の向きに合わせて回る。
    bool Curved() const { return from != GravityFrom::Scene && from != GravityFrom::Direction; }
};
// `position` の重力 (重力の場の範囲の中ならその場の重力、外ならシーンの重力)。物理が古いとシーンの重力。
inline GravityHere GravityAt(Vec3 position) {
    GravityHere here;
    const float p[3] = {position.x, position.y, position.z};
    float g[3] = {0, -9.81f, 0};
    uint64_t field = 0;
    if (const RmPhysicsApi7* a = detail::Api7()) {
        here.from = static_cast<GravityFrom>(a->gravityAt(rm::Api()->ctx, p, g, &field));
    } else if (const RmPhysicsApi5* a5 = detail::Api5()) {
        a5->getGravity(rm::Api()->ctx, g);
    }
    here.gravity = {g[0], g[1], g[2]};
    here.field = Entity(field);
    return here;
}
// 2D の物の `position` の重力 (2D の物に付けた重力の場だけを見る。外: シーンの重力の x・y)。
struct GravityHere2D {
    Vec2 gravity{0, -9.81f};
    GravityFrom from = GravityFrom::Scene;
    Entity field;
    bool Curved() const { return from != GravityFrom::Scene && from != GravityFrom::Direction; }
};
inline GravityHere2D GravityAt2D(Vec2 position) {
    GravityHere2D here;
    const float p[2] = {position.x, position.y};
    float g[2] = {0, -9.81f};
    uint64_t field = 0;
    if (const RmPhysicsApi9* a = detail::Api9()) {
        here.from = static_cast<GravityFrom>(a->gravityAt2D(rm::Api()->ctx, p, g, &field));
    } else if (const RmPhysicsApi5* a5 = detail::Api5()) {
        float g3[3] = {0, -9.81f, 0};
        a5->getGravity(rm::Api()->ctx, g3);
        g[0] = g3[0], g[1] = g3[1];
    }
    here.gravity = {g[0], g[1]};
    here.field = Entity(field);
    return here;
}
// 部品「重力の場」を入れる・切る (次のステップから。Play の間だけ)。false: その物に重力の場が無い。
inline bool SetGravityFieldEnabled(Entity e, bool enabled) {
    const RmPhysicsApi7* a = detail::Api7();
    return a && a->setGravityFieldEnabled(rm::Api()->ctx, e.id, enabled ? 1 : 0) != 0;
}
inline bool GravityFieldEnabled(Entity e) {
    const RmPhysicsApi7* a = detail::Api7();
    return a && a->gravityFieldEnabled(rm::Api()->ctx, e.id) != 0;
}
}  // namespace Physics

namespace Character {
inline bool Move(Entity e, Vec3 velocity) {
    const float v[3] = {velocity.x, velocity.y, velocity.z};
    const RmPhysicsApi* a = Physics::detail::Api();
    return a && a->characterMove(rm::Api()->ctx, e.id, v) != 0;
}
inline bool Jump(Entity e, float speed) {
    const RmPhysicsApi* a = Physics::detail::Api();
    return a && a->characterJump(rm::Api()->ctx, e.id, speed) != 0;
}
inline bool Grounded(Entity e) {
    const RmPhysicsApi* a = Physics::detail::Api();
    return a && a->characterGrounded(rm::Api()->ctx, e.id) != 0;
}
// 足元の地面の法線 (何にも立っていないときは 0, 0, 0)。
inline Vec3 GroundNormal(Entity e) {
    float v[3] = {0, 0, 0};
    const RmPhysicsApi* a = Physics::detail::Api();
    if (a) a->characterGroundNormal(rm::Api()->ctx, e.id, v);
    return {v[0], v[1], v[2]};
}
// 上へ速さ `upSpeed` (m/s) で跳ばす。地面にいなくても (空中ジャンプ、コヨーテタイム)。
inline bool Launch(Entity e, float upSpeed) {
    const RmPhysicsApi2* a = Physics::detail::Api2();
    return a && a->characterLaunch(rm::Api()->ctx, e.id, upSpeed) != 0;
}
// 立っている物 (動く床) の速さ。何にも立っていないときは 0, 0, 0。
inline Vec3 GroundVelocity(Entity e) {
    float v[3] = {0, 0, 0};
    const RmPhysicsApi2* a = Physics::detail::Api2();
    if (a) a->characterGroundVelocity(rm::Api()->ctx, e.id, v);
    return {v[0], v[1], v[2]};
}
// そのキャラクターにかかる重力 (m/s²: その場所の重力 (重力の場・シーンの 重力) × 重力の倍率)。物理が無いときは (0, -9.81, 0)。
inline Vec3 Gravity(Entity e) {
    float v[3] = {0, -9.81f, 0};
    const RmPhysicsApi2* a = Physics::detail::Api2();
    if (a) a->characterGravity(rm::Api()->ctx, e.id, v);
    return {v[0], v[1], v[2]};
}
// 体の大きさ: x = 半径、y = 足から頭までの高さ (m)。キャラクターでない (か物理が古い) と 0, 0。
inline Vec2 Size(Entity e) {
    float v[2] = {0, 0};
    const RmPhysicsApi6* a = Physics::detail::Api6();
    if (a) a->characterSize(rm::Api()->ctx, e.id, v);
    return {v[0], v[1]};
}
// 次のステップの縦の速さを `speed` (m/s。上が +) にする。Launch と違い、下向き (壁で滑り落ちる・急降下) も入れられる。
inline bool SetVerticalSpeed(Entity e, float speed) {
    const RmPhysicsApi6* a = Physics::detail::Api6();
    return a && a->characterSetVerticalSpeed(rm::Api()->ctx, e.id, speed) != 0;
}
// 上の向き (長さ 1。重力の場では重力の反対へ回る)。キャラクターでない (か物理が古い) と (0, 1, 0)。
inline Vec3 Up(Entity e) {
    float v[3] = {0, 1, 0};
    const RmPhysicsApi7* a = Physics::detail::Api7();
    if (a) a->characterUp(rm::Api()->ctx, e.id, v);
    return {v[0], v[1], v[2]};
}
}  // namespace Character

// 関節 (部品「関節」)。n: その物の何番目の関節か (0 から)。物理が無い・そんな関節が無いと何もせず false / 0。
namespace Joint {
// その物の関節の数。
inline int Count(Entity e) {
    const RmPhysicsApi3* a = Physics::detail::Api3();
    return a ? a->jointCount(rm::Api()->ctx, e.id) : 0;
}
// 外す (スクリプトから。OnJointBreak は送らない)。false: もう外れている。
inline bool Break(Entity e, int n = 0) {
    const RmPhysicsApi3* a = Physics::detail::Api3();
    return a && a->jointBreak(rm::Api()->ctx, e.id, n) != 0;
}
// 外れたか (壊れる力を超えた、または Break)。
inline bool Broken(Entity e, int n = 0) {
    const RmPhysicsApi3* a = Physics::detail::Api3();
    return a && a->jointBroken(rm::Api()->ctx, e.id, n) != 0;
}
// モーターを「速さで動かす」にする: ヒンジは度/秒、スライダーは長さ/秒 (マイナスで逆)。
inline bool SetMotorSpeed(Entity e, int n, float speed) {
    const RmPhysicsApi3* a = Physics::detail::Api3();
    return a && a->jointSetMotorSpeed(rm::Api()->ctx, e.id, n, speed) != 0;
}
// モーターを「目標へ動かす」にする: ヒンジは度、スライダーは長さ (Play の始めの所が 0)。
inline bool SetMotorTarget(Entity e, int n, float target) {
    const RmPhysicsApi3* a = Physics::detail::Api3();
    return a && a->jointSetMotorTarget(rm::Api()->ctx, e.id, n, target) != 0;
}
// ヒンジの今の角度 (度。Play の始めが 0)。
inline float Angle(Entity e, int n = 0) {
    float v = 0;
    const RmPhysicsApi3* a = Physics::detail::Api3();
    if (a) a->jointAngle(rm::Api()->ctx, e.id, n, &v);
    return v;
}
// スライダーの今の位置 (Play の始めが 0。軸の向きが +)。
inline float Position(Entity e, int n = 0) {
    float v = 0;
    const RmPhysicsApi3* a = Physics::detail::Api3();
    if (a) a->jointPosition(rm::Api()->ctx, e.id, n, &v);
    return v;
}
}  // namespace Joint

}  // namespace rm
