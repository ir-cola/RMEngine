#pragma once
// ゲーム制作 × パーティクル - 1 つの絵がパーティクルを動かす所 (3D の絵 ParticleDraw と 2D の絵
// particles_x_2d が同じものを使う: 憲法 3)。部品 パーティクル を持つエンティティごとに EffectPlayer を
// 1 つ作り、絵の時間で進める。描くのは絵の側 (3D: 絵の中に / 2D: 別の絵に描いてスプライトの間に重ねる)。
//
//   再生中 (Play、書き出したゲーム)   始めから出す がついたパーティクルすべて (とスクリプトの頼み)
//   再生していない (エディター)        選んだもの (見るため)。選んだ時に始めから
//
// エフェクトはアセットから 1 度だけ読み、あとは時々見直す (その間に保存されたファイル -
// パーティクルタブや別のソフトで - は、今の内容で再生される)。問題 (読めないエフェクト、
// コンパイルできないシェーダー) はコンソールに 1 度だけ知らせる。ぶつかる形はコネクターが
// kCollisionShapesPoint に出すものを、その絵の `world` で集める。

#include "base/Ref.h"
#include "core/RuntimeRegistry.h"
#include "platform/Gfx.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_x_particles/runtime/ParticleSystem.h"
#include "rm_engine/particles/runtime/ModuleSource.h"
#include "rm_engine/particles/runtime/ParticleEffect.h"
#include "rm_engine/particles/runtime/ParticlePlayer.h"
#include "rm_engine/particles/runtime/ParticleShader.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <d3d11.h>
#include <wrl/client.h>

#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace rm::game_x_particles {

// エフェクトが名前で挙げるモジュール: 組み込みのものと、`read` で読む (.rmfx の) ファイル。
// 時々見直す (その間に保存されたファイルは新しい元として扱い、プレイヤーがシェーダーを作り直す)。
class ModuleFiles {
public:
    using Read = std::function<std::optional<std::string>(const AssetRef&)>;
    using Name = std::function<std::string(const AssetRef&)>;
    // `often`: 4 分の 1 秒ごとに見直す (エディター)。そうでなければ 1 秒半ごと。
    std::shared_ptr<const particles::ModuleSource> Find(const particles::ParticleModule& m, std::string& file, const Read& read, const Name& name,
                                                        bool often);

private:
    struct Entry {
        std::shared_ptr<const particles::ModuleSource> source;
        std::string bytes;
        std::string name;
        double lookedAt = -1e9;
    };
    std::unordered_map<std::string, Entry> files_;  // アセット ID ごと
};

// エミッターが見せる絵 (その 絵) を GPU に置いたもの: `read` で読み (絵のファイル、
// またはゲームに焼いたもの)、時々見直す。読めないものは 1 度だけ知らせる。
class ParticleImages {
public:
    ID3D11ShaderResourceView* Find(const AssetRef& ref, platform::Gfx& gfx, const ModuleFiles::Read& read, bool often);

private:
    struct Entry {
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view;
        std::string bytes;
        double lookedAt = -1e9;
        uint64_t generation = 0;
    };
    std::unordered_map<std::string, Entry> images_;  // アセット ID ごと
    std::set<std::string> told_;
};

// アセットを読み直す間隔 (秒): 止まっているエディターの時と、それ以外の時。
inline constexpr double kLookOften = 0.25, kLookSeldom = 1.5;
double NowSeconds();

// このフレームに、1 つの絵がパーティクルを動かすためのもの。
struct RunFrame {
    const game_production::Scene& scene;
    platform::Gfx& gfx;
    // エンティティがこの絵の世界のどこにあるか (2D の絵: 平面 z = 0 に置いたもの)。null: この絵の空間に
    // 居ない (3D の絵の Transform 2D の物など)、またはオフ: 動かさない。
    std::function<const space3d::Mat4*(int entity)> world;
    float dt = 0;          // 前のフレームからの秒数
    bool playing = false;  // ゲームが動いている (エディターの Play、書き出したゲーム)
    std::span<const int> selection;  // 動いていない (エディター): 選ばれているもの
    std::function<std::optional<std::string>(const AssetRef&)> asset;
    std::function<std::string(const AssetRef&)> name;  // メッセージに使うアセットの名前 (null: id)
    const RuntimeRegistry* registry = nullptr;          // ぶつかる形を出すコネクター
    const char* picture = nullptr;                      // デバッグパネル: "scene" / "game" / "preview" (null: 書き出したゲーム)
};

// このフレームに動いた 1 つのエフェクト。
struct RunningEffect {
    int entity = 0;
    const ParticleSystem* system = nullptr;
    particles::EffectPlayer* player = nullptr;  // 次の Run まで生きている
};

class ParticleRunner {
public:
    // `f` の絵で動かすパーティクルを進める (`collide`: 形のほかに当たる物 - 3D の絵の深度。形はここで
    // 集めて足す)。今フレームに動いたもの (木の順) を返す: 次の Run まで持つ。
    std::span<const RunningEffect> Run(const RunFrame& f, particles::CollisionWorld collide);
    // 直前の Run で動いたもの。
    std::span<const RunningEffect> Running() const { return ran_; }
    // エミッターの絵 (描くときに引く)。
    ID3D11ShaderResourceView* Image(const AssetRef& ref, platform::Gfx& gfx, const ModuleFiles::Read& read, bool often) {
        return images_.Find(ref, gfx, read, often);
    }
    // 直前の Run で何かを動かした (エディターは描き直しを続ける)。
    bool Animating() const { return !ran_.empty(); }

private:
    struct Slot {
        particles::EffectPlayer player;
        bool seen = false;
    };
    struct Done {
        uint32_t restarts = 0, emitted = 0;  // スクリプトの頼みをやり終えた数 (ParticleSystem の数)
        bool seen = false;                   // このフレームにシーンに居た (居なくなった物の欄は消す)
    };
    struct Loaded {
        std::shared_ptr<const particles::ParticleEffect> effect;
        std::string bytes;
        double lookedAt = -1e9;
    };

    // アセットが持つエフェクト (ときどき読み直す)。なければ見本 (NewEffect)。
    std::shared_ptr<const particles::ParticleEffect> EffectOf(const AssetRef& ref, const RunFrame& f, double now);
    void Tell(const std::string& text);
    static uint64_t RunKey(int entity, size_t nth) { return (static_cast<uint64_t>(static_cast<uint32_t>(entity)) << 32) | static_cast<uint32_t>(nth); }

    std::unordered_map<uint64_t, Slot> running_;  // エンティティと、その何番目の パーティクル か (RunKey) ごと
    std::unordered_map<uint64_t, Done> done_;        // 同じ鍵。Play の間はプレイヤーが消えても、物がシーンに居る間は残す
    std::unordered_map<std::string, Loaded> effects_;  // アセット id ごと
    ModuleFiles modules_;
    ParticleImages images_;
    std::vector<particles::CollisionShape> shapes_;
    std::vector<particles::GravityFieldGpu> gravity_;
    std::vector<RunningEffect> ran_;
    std::set<std::string> told_;
    uint64_t generation_ = 0;
    bool playing_ = false;
    bool toldNoGpu_ = false;
};

}  // namespace rm::game_x_particles
