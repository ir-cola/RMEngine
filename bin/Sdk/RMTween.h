// RMTween.h - スクリプト用の Tween (時間をかけて動かす・回す・大きくする・色を変える。プラグイン Tween が提供する)。
// 3D の物も 2D の物も同じ呼び方: その物が 3D なら Transform、2D なら Transform 2D を動かす (設計 docs/TWEEN.md)。
//
//   #include "RMTween.h"
//   rm::Tween::MoveTo(door, {0, 3, 0}, 1.0f);                         // そこへ 1 秒 (既定の曲線は Out)
//   rm::Tween::MoveBy(coin, {0, 0.3f, 0}, 0.8f, rm::Tween::Ease::InOut,
//                     {.loop = rm::Tween::Loop::PingPong});           // 今から +0.3 m を往復し続ける
//   rm::Tween::RotateBy(fan, {0, 360, 0}, 2.0f, rm::Tween::Ease::Linear, {.loop = rm::Tween::Loop::Repeat});
//   rm::Tween::ScaleTo(pop, {1.2f, 1.2f, 1.2f}, 0.2f, rm::Tween::Ease::Back, {.delay = 0.5f});
//   rm::Tween::FadeTo(ghost, 0.f, 1.0f);                              // 透明度だけ
//   rm::Tween::ColorTo(lamp, {1, 0.3f, 0.3f, 1}, 0.5f);
//   rm::Tween::Stop(door);                                            // 全部止める (その場で止まる)
//   bool moving = rm::Tween::Playing(door);
//   rm::Tween::Play(platform);                                        // 部品「動き (Tween)」を始める (Play で始めない物)
//
// 終わったら、その物のスクリプトの OnEvent に届く (止めたとき・ずっと繰り返すものは届かない):
//   void OnEvent(rm::Entity self, const rm::Event& e) {
//       if (e.Is(rm::Tween::kDone) && e.text == "move" && e.number == 1) { ... }   // text: "move" "rotate" "scale" "color"
//   }
//
// - オプション {.delay (待つ秒), .loop (Once / Repeat / PingPong), .count (回数。0: ずっと。往復は行って戻って 1 回), .id (TweenDone の number)}
// - 同じ物の同じつまみ (位置・回転・大きさ・色) に新しく頼むと、前のものはそこで止まって替わる。ほかのつまみは続く
// - 待つ が終わったときの値から動く (MoveBy などの「今から」もそこから)。繰り返す は毎回その値に戻ってから
// - 回転は度のまま混ぜる (360 を超えて回せる)
// - 2D の物: 位置と大きさは x と y だけ (z は捨てる)。回転は z (反時計回りが +)。{0, 0, 90}
// - 色: 3D はメッシュ (3D モデル) の「色」、2D はスプライトの「色」。3D で透明度を 1 より下げると、不透明の材質も透けて描く。
//   0 では描かない (影も落とさない)
// - 剛体の付いた物の位置・回転を動かす間は、物理の「キネマティック」になる (上に乗った物は運ばれ、ぶつかった物は押される)。
//   終わると元の動き方に戻る。物理の「キャラクター」は動かさない (コンソールに 1 回知らせる)
// - 物を消す・Play を止めると、その Tween も消える
// プラグイン Tween がない (または動かせない物) と何も起きず、false を返す。
#pragma once

#include "RM.h"
#include "RMTweenAbi.h"

namespace rm {
namespace Tween {

// 速さの曲線 (UI の rm::UI::Ease・部品「動き」の 速さの曲線 と同じ)。
enum class Ease : int { Linear = 0, In = 1, Out = 2, InOut = 3, Bounce = 4, Back = 5 };
enum class Loop : int { Once = 0, Repeat = 1, PingPong = 2 };
struct Options {
    float delay = 0;          // 頼んでから動き始めるまでの秒
    Loop loop = Loop::Once;
    int count = 0;            // 繰り返す・往復の回数 (0: ずっと)
    double id = 0;            // 終わったときの TweenDone の number
};
inline constexpr const char* kDone = "TweenDone";

namespace detail {
inline const RmTweenApi* Get() { return Part<RmTweenApi>(RM_PART_TWEEN, RM_PART_TWEEN_VERSION); }
inline bool Start(Entity e, int channel, float x, float y, float z, float w, uint32_t mask, bool relative, float seconds, Ease ease,
                  const Options& o) {
    const RmTweenApi* t = Get();
    if (!t) return false;
    const float v[4] = {x, y, z, w};
    return t->start(Api()->ctx, e.id, channel, v, mask, relative ? 1 : 0, seconds, static_cast<int>(ease), o.delay, static_cast<int>(o.loop),
                    o.count, o.id) != 0;
}
}  // namespace detail

// 位置 (親から見た Transform の値) を、そこへ / 今から足した所へ。
inline bool MoveTo(Entity e, Vec3 to, float seconds, Ease ease = Ease::Out, Options o = {}) {
    return detail::Start(e, RM_TWEEN_POSITION, to.x, to.y, to.z, 0, 7, false, seconds, ease, o);
}
inline bool MoveBy(Entity e, Vec3 by, float seconds, Ease ease = Ease::Out, Options o = {}) {
    return detail::Start(e, RM_TWEEN_POSITION, by.x, by.y, by.z, 0, 7, true, seconds, ease, o);
}
// 回転 (度。X → Y → Z のオイラー角)。
inline bool RotateTo(Entity e, Vec3 degrees, float seconds, Ease ease = Ease::Out, Options o = {}) {
    return detail::Start(e, RM_TWEEN_ROTATION, degrees.x, degrees.y, degrees.z, 0, 7, false, seconds, ease, o);
}
inline bool RotateBy(Entity e, Vec3 degrees, float seconds, Ease ease = Ease::Out, Options o = {}) {
    return detail::Start(e, RM_TWEEN_ROTATION, degrees.x, degrees.y, degrees.z, 0, 7, true, seconds, ease, o);
}
// 大きさ (倍)。1 つの数なら全部の向きに同じ。
inline bool ScaleTo(Entity e, Vec3 scale, float seconds, Ease ease = Ease::Out, Options o = {}) {
    return detail::Start(e, RM_TWEEN_SCALE, scale.x, scale.y, scale.z, 0, 7, false, seconds, ease, o);
}
inline bool ScaleTo(Entity e, float scale, float seconds, Ease ease = Ease::Out, Options o = {}) {
    return detail::Start(e, RM_TWEEN_SCALE, scale, scale, scale, 0, 7, false, seconds, ease, o);
}
inline bool ScaleBy(Entity e, Vec3 by, float seconds, Ease ease = Ease::Out, Options o = {}) {
    return detail::Start(e, RM_TWEEN_SCALE, by.x, by.y, by.z, 0, 7, true, seconds, ease, o);
}
// 色 (透明度も) / 透明度だけ (0: 見えない .. 1: そのまま)。
inline bool ColorTo(Entity e, Color c, float seconds, Ease ease = Ease::Out, Options o = {}) {
    return detail::Start(e, RM_TWEEN_COLOR, c.r, c.g, c.b, c.a, 15, false, seconds, ease, o);
}
inline bool FadeTo(Entity e, float alpha, float seconds, Ease ease = Ease::Out, Options o = {}) {
    return detail::Start(e, RM_TWEEN_COLOR, 0, 0, 0, alpha, 8, false, seconds, ease, o);
}
// その物の全部の Tween を止める (その場で止まる。TweenDone は届かない)。
inline void Stop(Entity e) {
    if (const RmTweenApi* t = detail::Get()) t->stop(Api()->ctx, e.id);
}
// 何か動いている (待っているものも)。
inline bool Playing(Entity e) {
    const RmTweenApi* t = detail::Get();
    return t && t->playing(Api()->ctx, e.id) != 0;
}
// その物の部品「動き (Tween)」を全部始める (「Play で始める」を切った物・もう終わった物も、始めから)。始めた数。
inline int Play(Entity e) {
    const RmTweenApi* t = detail::Get();
    return t ? t->play(Api()->ctx, e.id) : 0;
}

}  // namespace Tween
}  // namespace rm
