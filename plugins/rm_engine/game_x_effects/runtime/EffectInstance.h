#pragma once
// ゲーム制作 × エフェクト - 1 つのエフェクトを再生する物 (docs/EFFECTS.md 2-5)。3D の絵の描き手 (EffectDraw) とタブ「エフェクト」の
// プレビューが同じ物を使う (憲法 3)。時刻は持ち主が決めて渡す (Play: システム「エフェクト」の時刻・止まっているエディター:
// 描き手の時計・タブ: タブの時計)。
//
//   材料「パーティクル」  材料ごとに particles::EffectPlayer。帯に入った時 (と、始めから出した回が変わった時) に新しいプレイヤーで
//                        始め、帯の間だけ粒を出す。前のプレイヤーは粒が消えるまで残して描く (くり返しで粒が急に消えない)
//   材料「板」「輪」     時刻の値 (effects::SampleShape) を毎フレーム作り、描く時にカメラの向きで三角形にする (ShapeRenderer)
//   物に付いていく       外した材料は、帯に入った時のエフェクトの所に残る
//
// エフェクトとパーティクルのファイルを読むのは EffectAssets (時々見直す。タブの編集がすぐ出る)。

#include "base/Ref.h"
#include "platform/Gfx.h"
#include "rm_engine/effects/runtime/Effect.h"
#include "rm_engine/effects/runtime/EffectShapes.h"
#include "rm_engine/effects/runtime/ShapeDraw.h"
#include "rm_engine/game_x_particles/runtime/ParticleRunner.h"
#include "rm_engine/particles/runtime/ParticleEffect.h"
#include "rm_engine/particles/runtime/ParticlePlayer.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <d3d11.h>

#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace rm::game_x_effects {

// エフェクト・パーティクルのファイルと、モジュールと絵 (時々見直す)。読めない物は 1 度だけコンソールへ。
class EffectAssets {
public:
    using Read = game_x_particles::ModuleFiles::Read;
    using Name = game_x_particles::ModuleFiles::Name;
    // `often`: エディターで止まっているとき (よく見直す)。
    std::shared_ptr<const effects::Effect> Effect(const AssetRef& ref, const Read& read, bool often);
    std::shared_ptr<const particles::ParticleEffect> Particle(const AssetRef& ref, const Read& read, bool often);
    std::shared_ptr<const particles::ModuleSource> Module(const particles::ParticleModule& m, std::string& file, const Read& read, const Name& name, bool often) {
        return modules_.Find(m, file, read, name, often);
    }
    ID3D11ShaderResourceView* Image(const AssetRef& ref, platform::Gfx& gfx, const Read& read, bool often) { return images_.Find(ref, gfx, read, often); }

private:
    template <class T>
    struct Loaded {
        std::shared_ptr<const T> value;
        std::string bytes;
        double lookedAt = -1e9;
    };
    void Tell(const std::string& text);
    std::unordered_map<std::string, Loaded<effects::Effect>> effects_;
    std::unordered_map<std::string, Loaded<particles::ParticleEffect>> particles_;
    game_x_particles::ModuleFiles modules_;
    game_x_particles::ParticleImages images_;
    std::set<std::string> told_;
};

// 1 フレームに渡すもの。
struct InstanceFrame {
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    space3d::Mat4 world;  // エフェクトの所 (ワールド)
    float time = 0;       // エフェクトの時刻
    uint32_t round = 0;   // 始めから出した回数 (変わったら材料をやり直す)
    bool on = true;       // 材料を出す (false: 粒を出さず、板と輪を描かない。出た粒は消えるまで動く)
    float dt = 0;         // 粒を進める秒 (速さ・物ごとの時間を掛けた後)
    const particles::CollisionWorld* collide = nullptr;
};

class EffectInstance {
public:
    using ParticleLookup = std::function<std::shared_ptr<const particles::ParticleEffect>(const AssetRef&)>;

    // 再生するエフェクト (変わったら材料を作り直す)。
    void Set(std::shared_ptr<const effects::Effect> effect);
    const std::shared_ptr<const effects::Effect>& Get() const { return effect_; }
    // 進める。粒のプレイヤーは `particles` でパーティクルを引き、`modules` でモジュールを引く。
    void Advance(const InstanceFrame& f, const ParticleLookup& particles, const particles::ModuleLookup& modules);
    // 描く (呼ぶ側が絵のレンダーターゲットと深度を結んである)。`images`: 板・輪と粒の絵。
    void Draw(ID3D11DeviceContext* ctx, const particles::ViewConstants& view, const particles::EffectPlayer::ImageLookup& images);
    // 全部やり直す (粒も消える。タブの時刻を飛ばす時)。
    void Reset();
    // 出ている粒が無い (止まった後に消し終えたか)。
    bool ParticlesGone() const;
    // 前に呼んでからうまくいかなかったこと (コンソール用の日本語)。
    std::vector<std::string> TakeProblems();
    // 生きている粒の数 (分かっている分。デバッグ)。
    uint64_t Particles() const;

private:
    struct Run {
        std::unique_ptr<particles::EffectPlayer> player;
        std::vector<std::unique_ptr<particles::EffectPlayer>> fading;  // 前の回の粒 (消えるまで)
        bool active = false;
        uint32_t round = 0;
        bool placed = false;
        space3d::Mat4 start;  // 帯に入った時のエフェクトの所 (付いていかない材料)
    };
    std::shared_ptr<const effects::Effect> effect_;
    std::vector<Run> runs_;  // 材料ごと
    std::vector<effects::ShapeState> shapes_;
    std::vector<size_t> shapeItems_;  // shapes_ のそれぞれが何番目の材料か (段の順に描く)
    effects::ShapeRenderer renderer_;
    std::vector<std::string> problems_;
};

}  // namespace rm::game_x_effects
