// RMPath.h - スクリプト用の道 (部品「道に沿って動く」を動かす・止める・どこにいるか。プラグイン 道 が提供する)。
// 3D の物も 2D の物も同じ呼び方 (設計 docs/PATH.md)。
//
//   #include "RMPath.h"
//   rm::Path::Play(lift);                        // 動き出す (「Play で始める」を切った物・端で止まった物は始めから)
//   rm::Path::Stop(lift);                        // その場で止める
//   bool moving = rm::Path::Playing(lift);
//   rm::Path::SetSpeed(train, -3.0f);            // 1 秒の道のり。マイナス: 逆に進む
//   rm::Path::SetProgress(train, 0.5f);          // 道の真ん中へ (0: 始め、1: 終わり)
//   float done = rm::Path::Progress(train);      // 0..1
//   rm::Path::SetDistance(train, 2.0f);          // 始めから 2 の所へ
//   float length = rm::Path::Length(rail);       // 道の長さ (rail は部品「道」を持つ物)
//   rm::Vec3 p = rm::Path::PointAt(rail, 0.25f); // 道の 1/4 の所 (ワールド)
//
// 点のイベントは、動く物のスクリプトの OnEvent に届く (点で待ち終えたとき):
//   void OnEvent(rm::Entity self, const rm::Event& e) {
//       if (e.Is("LookAround")) { ... }   // e.number: 点の番号 (0 から)、e.entity: 道の物
//   }
//
// 分岐と合流 (点の「枝」・道の「合流する道」):
//   rm::Path::SetRoute(train, sideRail);         // 次の分岐 (枝のある点) で sideRail へ (枝が別の道なら今の道のまま)
//   rm::Path::SetRoute(train, rm::Entity());     // 次の分岐は今の道のまま (「切り替える変数」が on でも)
//   rm::Entity on = rm::Path::CurrentPath(train); // 今走っている道の物
//
// - 道のりは道の物から見た長さ (道の物の大きさが 1 なら、ワールドの長さと同じ)
// - Distance / Progress / SetDistance / SetProgress は、今走っている道 (CurrentPath) の値
// - SetDistance / SetProgress で点の上に置くと、その点は済ませたことになる (待たない・イベントを送らない)
// - 物を消す・Play を止めると、その動きも消える
// プラグイン 道 がない (または部品「道に沿って動く」が無い・道が使えない) と何も起きず、false / 0 を返す。
#pragma once

#include "RM.h"
#include "RMPathAbi.h"

namespace rm {
namespace Path {

namespace detail {
inline const RmPathApi* Get() { return Part<RmPathApi>(RM_PART_PATH, RM_PART_PATH_VERSION); }
inline const RmPathApi2* Get2() { return Part<RmPathApi2>(RM_PART_PATH, RM_PART_PATH_VERSION2); }
}  // namespace detail

// 動き出す (止めた所から。「止まる」で端に着いて止まった物は、始める所から)。
inline bool Play(Entity e) {
    const RmPathApi* t = detail::Get();
    return t && t->play(Api()->ctx, e.id) != 0;
}
// その場で止める (待っている点の残りの秒は覚えている)。
inline void Stop(Entity e) {
    if (const RmPathApi* t = detail::Get()) t->stop(Api()->ctx, e.id);
}
// 動いている (点で待っている間も)。
inline bool Playing(Entity e) {
    const RmPathApi* t = detail::Get();
    return t && t->playing(Api()->ctx, e.id) != 0;
}
// 速さ (1 秒の道のり。マイナス: 逆に進む)。
inline void SetSpeed(Entity e, float speed) {
    if (const RmPathApi* t = detail::Get()) t->setSpeed(Api()->ctx, e.id, speed);
}
inline float Speed(Entity e) {
    const RmPathApi* t = detail::Get();
    return t ? t->speed(Api()->ctx, e.id) : 0.0f;
}
// 道の始めからの道のり (輪と円は 1 周で回り、線は始めと終わりの間に収める)。
inline void SetDistance(Entity e, float distance) {
    if (const RmPathApi* t = detail::Get()) t->setDistance(Api()->ctx, e.id, distance);
}
inline float Distance(Entity e) {
    const RmPathApi* t = detail::Get();
    return t ? t->distance(Api()->ctx, e.id) : 0.0f;
}
// 道のりを道の長さの割合で (0: 始め、1: 終わり)。
inline void SetProgress(Entity e, float progress) {
    if (const RmPathApi* t = detail::Get()) t->setProgress(Api()->ctx, e.id, progress);
}
inline float Progress(Entity e) {
    const RmPathApi* t = detail::Get();
    return t ? t->progress(Api()->ctx, e.id) : 0.0f;
}
// 道 (部品「道」を持つ物) の長さ。使えない道: 0。
inline float Length(Entity path) {
    const RmPathApi* t = detail::Get();
    return t ? t->length(Api()->ctx, path.id) : 0.0f;
}
// 道の上の、長さの割合 `progress` (0..1) の所 (ワールド。2D の物は z = 0)。使えない道: (0, 0, 0)。
inline Vec3 PointAt(Entity path, float progress) {
    const RmPathApi* t = detail::Get();
    float p[3] = {0, 0, 0};
    if (t) t->pointAt(Api()->ctx, path.id, progress, p);
    return Vec3{p[0], p[1], p[2]};
}

// --- 分岐と合流 (版 2。古いエンジンでは何もせず false / 空の物) ---
// この物の次の分岐 (枝のある点) を決める: `path` がその点の枝なら枝へ、ほか (空の物 = 0) は今の道のまま。
// グローバル変数の「切り替える変数」より強い。1 回使うと消える (その次の分岐はまた変数のとおり)。
inline bool SetRoute(Entity e, Entity path) {
    const RmPathApi2* t = detail::Get2();
    return t && t->setRoute(Api()->ctx, e.id, path.id) != 0;
}
// 今走っている道の物 (枝・合流で移ると変わる。始めは部品の「道」)。部品が無い・道が使えない: 空の物。
inline Entity CurrentPath(Entity e) {
    const RmPathApi2* t = detail::Get2();
    return Entity{t ? t->currentPath(Api()->ctx, e.id) : 0};
}

}  // namespace Path
}  // namespace rm
