#pragma once
// ゲーム制作 × エフェクト - Play の間のエフェクトの全部 (docs/EFFECTS.md 2-4): 部品「エフェクト」ごとの時刻・読んだファイル・
// 終わり。シーンが持つ (Scene::PlayState: ■ でシーンのコピーごと消える)。描き手 (EffectDraw) はこれを読むだけ。
//
//   システム「エフェクト」(毎フレーム、スクリプトの Tick の後)   Advance   新しい部品を見つけ (始めから出す物は始め)、時刻を
//                                                                       速さと物ごとの時間で進め、くり返しは折り返す。くり返さない
//                                                                       物は長さで EffectDone を送り、粒が消える目安の後に止める
//                                                                       (その場に出した物は物ごと消す)
//   スクリプト (rm::Effects::Play / Stop / Spawn)                 頼みを覚え、次の Advance で当てる
//
// ログ (書き出したゲームの game.log。check_export が読む): 始めた時・終わった時に 1 行。

#include "base/Math.h"
#include "base/Ref.h"
#include "rm_engine/effects/runtime/Effect.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/game_x_effects/runtime/EffectSource.h"
#include "rm_engine/particles/runtime/ParticleEffect.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <unordered_set>
#include <vector>

namespace rm::game_x_effects {

inline constexpr char kEffectDoneEvent[] = "EffectDone";

// 粒が消えるまでの目安 (秒): 使うエミッターの寿命の一番長い値 (組み込みの「はじめの値」の life) + トレイルの長さ。
// 寿命の分からないエミッター (ファイルのモジュールだけ) は 5 秒。サブエミッターがあれば、その寿命も足す (1 段)。純粋。
float ParticleTail(const particles::ParticleEffect& effect);

// エフェクトの時間の進み方 (部品の速さ × 物ごとの時間 (ヒットストップ))。システムの時刻と描き手の粒が同じ式で進む (憲法 2)。
inline float EffectRate(const EffectSource& source, float local) { return std::max(source.speed, 0.f) * local; }

// 部品 1 つの今。
struct EffectPlayback {
    int entity = 0;
    AssetRef ref;                                 // 読んだファイル
    std::shared_ptr<const effects::Effect> effect;  // 読めた物 (まだ・読めない: null)
    std::string name;                             // ファイルの名前 (EffectDone の e.text・ログ)
    float time = 0;                               // エフェクトの時刻 (始めからの秒。くり返しは折り返した後)
    float length = 0;                             // エフェクトの長さ (EffectLength)
    float tail = 0;                               // 長さの後、粒が消えるまでの目安 (材料「パーティクル」の ParticleTail の一番長い物)
    bool playing = false;                         // 時刻が進む (出している間と、やめた後に粒が消えるまで)
    bool stopped = false;                         // スクリプトの Stop (材料を出さない。粒が消えるまで時刻は進む)
    float stopAt = 0;                             // Stop した時刻
    bool logged = false;                          // 「出し始めました」をログに書いた
    bool done = false;                            // EffectDone を送った (くり返さない物の長さを過ぎた)
    bool spawned = false;                         // スクリプトの Spawn の物 (止まったら物ごと消す)
    uint32_t round = 0;                           // 始めから出した回数とくり返しの折り返し (描き手は変わったら材料をやり直す)
    bool failed = false;                          // 読めない (部品の欄が変わるまで試さない)
};

class EffectWorld {
public:
    // --- スクリプト (部品が無い物: false) ---
    bool Play(game_production::Scene& scene, int entity);  // 始めから
    bool Stop(game_production::Scene& scene, int entity);  // やめる (出た粒は寿命まで残る)
    // その場に出す: Transform と部品「エフェクト」を持つ見えない物を作る (`parent` != 0: その子に。位置と向きはローカル)。
    // `up`: エフェクトの +Y を向ける向き (長さ 0: そのまま)。作った物の id (作れない: 0)。
    int Spawn(game_production::Scene& scene, const AssetRef& effect, Vec3 position, Vec3 up, int parent);

    const EffectPlayback* Find(int entity) const;

    // 1 フレーム (システム「エフェクト」)。
    void Advance(game_production::SystemContext& ctx);

private:
    EffectPlayback* FindMut(int entity);
    EffectPlayback& Ensure(int entity);
    bool Load(game_production::SystemContext& ctx, EffectPlayback& p);
    float TailOf(game_production::SystemContext& ctx, const AssetRef& particle);
    void Tell(const std::string& key, const std::string& text);

    std::vector<EffectPlayback> playbacks_;
    std::vector<int> asked_;                 // Play を頼まれた物 (次の Advance で始めから)
    std::vector<int> stopAsked_;             // Stop を頼まれた物
    std::map<std::string, float> tails_;     // .rmparticle の id ごとの ParticleTail
    std::unordered_set<std::string> told_;
};

// 再生中のシーンのエフェクト (最初に使うときに作る)。
EffectWorld& EffectWorldOf(game_production::Scene& scene);
// あれば (まだ: null。作らない: 描き手・スクリプトの問い合わせ)。
const EffectWorld* FindEffectWorld(const game_production::Scene& scene);

// システム「エフェクト」(SystemPhase::Frame)。
void RunEffects(game_production::SystemContext& ctx);

}  // namespace rm::game_x_effects
