#pragma once
// 物ごとの時間の速さとヒットストップ (docs/NEXT_DESIGN.md 19-1。お手本: モンハン・スマブラ)。
// 全体の時間の速さ (rm::SetTimeScale) は変えずに、当てた物と当たった物だけを一瞬止める。
//
//   スクリプト    rm::HitStop(物, 0.08f)            その物 (と子) を 0.08 秒止める (長い方が勝つ)
//                 rm::SetLocalTimeScale(物, 0.5f)   その物 (と子) だけゆっくり (0: 止める・1: ふつう)
//   システム      float dt = ctx.dt * LocalTimeReader(ctx.scene)(e.data.id);   その物の秒数で進める
//   描き手        同じ (パーティクル: 絵の秒数に掛ける)
//   ホスト        SettleTremors (フレームの初め) / ApplyTremors (フレームの終わり): 止めている間の震え
//
// 値はシーンの PlayState (kLocalTimeKey) に置く: Play のコピーと生き死にをともにし、保存しない。■ で消える。
// 止める時間はゲームの時間 (全体の倍率を掛けた後) で減る: 全体を止めている間 (ポーズ) はヒットストップも止まる。
// 本当の時間で動く物 (UI・音) は止めない。
//
// 効く物: スクリプトの Tick / OnFixedUpdate の dt・回り続ける (3D / 2D)・スプライトのアニメーション・
// アニメーター (3D / 2D)・パーティクル・Tween・物理 (剛体は止めている間だけキネマティックにして速さを覚えて戻す。
// キャラクターは動かさない。0 と 1 の間の速さは物理には効かない: 止めるか、ふつうか)。
// 純粋 (Scene のほかは標準ライブラリだけ)。tests/TestLocalTime.cpp でテストする。

#include "base/Math.h"
#include "core/RuntimeRegistry.h"
#include "rm_engine/game_production/runtime/Scene.h"

#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace rm::game_production {

// シーンの PlayState の名前。
inline constexpr char kLocalTimeKey[] = "rm_engine.game_production.local_time";

// 止められる長さの上限 (秒) と、震えの上限 (位置の単位)。それより大きい値はここで止める。
inline constexpr float kHitStopMaxSeconds = 10.f;
inline constexpr float kHitStopMaxTremor = 100.f;
// 震えの速さ (1 秒に行って戻る回数)。
inline constexpr float kTremorHz = 30.f;

struct LocalClock {
    float scale = 1;       // 自分の時間の速さ (rm::SetLocalTimeScale。0..100)
    float stop = 0;        // ヒットストップの残りの秒数 (0: 止めていない)
    float stopTotal = 0;   // そのヒットストップの全体の秒数 (震えが弱まる割合)
    float tremor = 0;      // 止めている間の震えの強さ (位置の単位。0: 震えない)
    float clock = 0;       // 止め始めてからの秒数 (震えの形)
};

// カメラを揺らす頼み (rm::HitStop の cameraShake)。今のゲームのカメラのシステム (3D / 2D) が受け取る。
struct CameraShakeAsk {
    float strength = 0;
    float seconds = 0;
};

class LocalTimes {
public:
    // 自分の時間の速さ (数でない値は 1、0..100 に収める)。1 に戻した物は表から消す (止めていなければ)。
    void SetScale(int entity, float scale);
    float OwnScale(int entity) const;
    // ヒットストップ: `seconds` 秒止める。止めている間なら長い方 (震えは強い方)。seconds <= 0: 止めるのをやめる。
    void HitStop(int entity, float seconds, float tremor = 0);
    // 残りの秒数 (止めていない: 0)。その物自身のもの (親は見ない)。
    float StopLeft(int entity) const;
    // その物が今進む速さ: 自分と親全部の速さを掛けたもの。自分か親のどれかを止めていれば 0。表が空なら 1。
    float ScaleOf(const Scene& scene, int entity) const;
    // ゲームの時間を `dt` 秒進める: 止める時間を減らし、終わった物・シーンに居ない物を表から消す。
    // カメラの揺れの頼みもここで捨てる (そのフレームのシステムが受け取った後)。
    void Advance(const Scene& scene, float dt);
    bool Empty() const { return clocks_.empty(); }
    void Clear();

    void AskCameraShake(float strength, float seconds);
    const std::optional<CameraShakeAsk>& ShakeAsk() const { return shake_; }

    // このフレームに震わせる物と、ずらす量 (位置の単位。2D は x, y だけ使う)。
    std::vector<std::pair<int, Vec3>> Tremors() const;
    // ApplyTremors がずらす前の位置を覚える所 (ホストが SettleTremors で戻す)。
    std::vector<std::pair<int, Vec3>>& Nudged() { return nudged_; }

    const std::unordered_map<int, LocalClock>& Clocks() const { return clocks_; }

private:
    void DropIfPlain(int entity);
    std::unordered_map<int, LocalClock> clocks_;
    std::optional<CameraShakeAsk> shake_;
    std::vector<std::pair<int, Vec3>> nudged_;
};

// 震えのずれ: 強さ `tremor` が残りの割合 `left` (0..1) でまっすぐ弱まり、`clock` 秒で行ったり来たりする。
// 横 (x) と奥 (z) に。物ごと (`entity`) に少し形を変える。同じ値なら同じずれ。
Vec3 TremorOffset(float tremor, float left, float clock, int entity);

// シーンの表 (無い: null。作らない)。
const LocalTimes* FindLocalTimes(const Scene& scene);
LocalTimes* FindLocalTimes(Scene& scene);
// シーンの表 (無ければ作る: スクリプトが書くとき)。
LocalTimes& LocalTimesOf(Scene& scene);

// システムと描き手が、物ごとの速さを引く物 (表を 1 回だけ探す。表が無いか空なら、いつも 1)。
class LocalTimeReader {
public:
    explicit LocalTimeReader(const Scene& scene) : scene_(scene), times_(FindLocalTimes(scene)) {
        if (times_ && times_->Empty()) times_ = nullptr;
    }
    float operator()(int entity) const { return times_ ? times_->ScaleOf(scene_, entity) : 1.f; }
    bool Any() const { return times_ != nullptr; }

private:
    const Scene& scene_;
    const LocalTimes* times_;
};

// ホスト (エディターの Play・書き出したゲーム) が呼ぶ: フレームの初めに、前のフレームで震わせた物の位置を戻す
// (スクリプト・物理・セーブは震えていない位置を見る) / フレームの終わりに、止めている物を震わせる (描く絵だけに出る)。
// 位置を変えるのは空間のプラグイン (PlaceInfo::localPosition / setLocalPosition)。
void SettleTremors(Scene& scene, const RuntimeRegistry* registry);
void ApplyTremors(Scene& scene, const RuntimeRegistry* registry);

}  // namespace rm::game_production
