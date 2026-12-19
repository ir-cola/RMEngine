#include "rm_engine/game_x_particles/runtime/ParticleRunner.h"

#include "base/Log.h"
#include "core/asset/BakedImage.h"
#include "core/reflect/Reflect.h"
#include "rm_engine/game_production/runtime/LocalTime.h"
#include "platform/Image.h"
#include "rm_engine/game_x_particles/runtime/CollisionShapes.h"
#include "rm_engine/game_x_particles/runtime/ParticleStats.h"
#include "rm_engine/space3d/runtime/TexturePixels.h"

#include <algorithm>
#include <chrono>
#include <format>
#include <limits>

namespace rm::game_x_particles {

using particles::EffectPlayer;
using particles::ParticleEffect;

std::span<const RunningEffect> ParticleRunner::Run(const RunFrame& f, particles::CollisionWorld collide) {
    ran_.clear();
    if (f.gfx.Generation() != generation_ || f.playing != playing_) {
        running_.clear();  // (新しいデバイス、Play の開始か停止: すべて始めから)
        if (f.playing != playing_) done_.clear();  // (Play のコピーの数は 0 から数え直す)
        generation_ = f.gfx.Generation();
        playing_ = f.playing;
    }
    ID3D11Device* device = f.gfx.D3D();
    const game_production::LocalTimeReader local(f.scene);
    ID3D11DeviceContext* ctx = f.gfx.D3DContext();
    if (!device || !ctx) return ran_;
    const std::string type = reflect::TypeOf<ParticleSystem>().name;
    const double now = NowSeconds();
    for (auto& [id, r] : running_) r.seen = false;
    for (auto& [id, d] : done_) d.seen = false;
    // ぶつかる形 (最初に動くパーティクルで集める)。
    bool gathered = false;
    // 各エンティティの各 パーティクル (1 つに複数あれば複数のエフェクトで、それぞれ専用のプレイヤー)。
    struct Found {
        const game_production::SceneEntity* entity;
        size_t nth;
        const ParticleSystem* system;
    };
    std::vector<Found> found;
    for (const auto& t : f.scene.TreeOrder()) {
        for (size_t nth = 0;; ++nth) {
            const game_production::Component* c = t.entity->FindComponent(type, nth);
            if (!c) break;
            if (c->Known()) found.push_back({t.entity, nth, static_cast<const ParticleSystem*>(c->value.Get())});
        }
    }
    for (const Found& one : found) {
        const auto& e = *one.entity;
        const size_t nth = one.nth;
        const auto& ps = *one.system;
        // Play 中: パーティクルを出しているものと、スクリプトが止めて残りが消えていくもの。
        const uint64_t key = RunKey(e.data.id, nth);
        const auto there = running_.find(key);
        // スクリプトのまだやっていない頼み (Emit・Restart)。「始めから出す」を外して Emit だけ呼ぶときも、
        // ここでプレイヤーを作る。やり終えた数は running_ の外に持つ (プレイヤーが消えても、前の Emit を出し直さない)。
        // (読むだけ: 欄は作らない。2026-12-04: done_[key] で読んでいて、止まっているパーティクルにも欄ができていた)
        const auto doneAt = done_.find(key);
        if (doneAt != done_.end()) doneAt->second.seen = true;
        const Done done = doneAt != done_.end() ? doneAt->second : Done{};
        const bool asked = ps.emitted != done.emitted || ps.restarts != done.restarts;
        if (f.playing ? !Emitting(ps) && !asked && (there == running_.end() || there->second.player.Finished())
                      : std::find(f.selection.begin(), f.selection.end(), e.data.id) == f.selection.end()) {
            continue;
        }
        const space3d::Mat4* world = f.world ? f.world(e.data.id) : nullptr;
        if (!world) continue;  // この絵の空間に居ない、またはオフ
        if (!particles::CanRunParticles(device)) {
            if (!toldNoGpu_) log::Warn("この GPU ではパーティクルを出せません (Direct3D 11 の機能レベル 11_0 が要ります)");
            toldNoGpu_ = true;
            ran_.clear();
            return ran_;
        }
        std::shared_ptr<const ParticleEffect> effect = EffectOf(ps.effect, f, now);
        if (!effect) continue;
        Slot& r = running_[key];
        r.seen = true;
        r.player.Set(effect, [&](const particles::ParticleModule& m, std::string& file) { return modules_.Find(m, file, f.asset, f.name, !f.playing); });
        if (!gathered) {
            gathered = true;
            shapes_.clear();
            gravity_.clear();
            if (f.registry) {
                for (const auto& s : f.registry->Contributions<CollisionShapesInfo>(kCollisionShapesPoint)) {
                    if (s.item->gather) s.item->gather(f.scene, f.world, shapes_);
                    if (s.item->gatherGravity) s.item->gatherGravity(f.scene, f.world, gravity_);
                }
            }
            collide.shapes = shapes_;
            collide.gravity = gravity_;
        }
        if (f.playing) {
            // 前のフレームからスクリプトが頼んだこと (それぞれ 1 回)。
            r.player.SetEmitting(Emitting(ps));
            Done& d = done_[key];
            d.seen = true;
            if (ps.restarts != d.restarts) r.player.Restart();
            if (ps.emitted != d.emitted) r.player.Emit(ps.emitted - d.emitted);
            d.restarts = ps.restarts;
            d.emitted = ps.emitted;
        }
        // 線の目標: スクリプトの SetTarget、なければ部品の「線の目標」のエンティティの所。
        std::optional<Vec3> target;
        if (ps.scriptAimed) {
            target = ps.scriptTarget;
        } else if (!ps.target.Empty() && ps.target.id <= static_cast<uint64_t>(std::numeric_limits<int>::max()) && f.world) {
            if (const space3d::Mat4* tw = f.world(static_cast<int>(ps.target.id))) target = Vec3{tw->m[3][0], tw->m[3][1], tw->m[3][2]};
        }
        r.player.SetTarget(target);
        const float speed = f.playing && ps.paused ? 0.f : std::max(ps.speed, 0.f);
        const float own = f.playing ? local(e.data.id) : 1.f;  // (ヒットストップ: 物ごとの速さ)
        r.player.Advance(device, ctx, &world->m[0][0], f.dt * speed * own, &collide);
        for (const std::string& p : r.player.TakeProblems()) Tell(p);
        ran_.push_back({e.data.id, &ps, &r.player});
    }
    std::erase_if(running_, [](const auto& kv) { return !kv.second.seen; });
    // シーンから居なくなった物の欄を消す (2026-12-04: Play の終わりまで残していたので、弾やヒットのエフェクトを
    // 作っては消すゲームで増え続けた)。オフにしただけの物は木に居るので残る (オンに戻しても前の Emit を出し直さない)。
    std::erase_if(done_, [](const auto& kv) { return !kv.second.seen; });
    // この絵が再生しているもの。デバッグパネル用。
    PictureParticles stats;
    stats.picture = f.picture ? f.picture : "";
    stats.playing = f.playing;
    stats.systems = found.size();
    stats.effects = running_.size();
    stats.aliveKnown = true;
    for (const auto& [key, r] : running_) {
        const EffectPlayer::Census c = r.player.Count();
        stats.emitters += c.emitters;
        stats.capacity += c.capacity;
        stats.alive += c.alive;
        stats.aliveKnown = stats.aliveKnown && c.aliveKnown;
    }
    ReportParticles(this, std::move(stats));
    return ran_;
}

std::shared_ptr<const ParticleEffect> ParticleRunner::EffectOf(const AssetRef& ref, const RunFrame& f, double now) {
    if (ref.Empty()) {
        static const auto sample = std::make_shared<const ParticleEffect>(particles::NewEffect());
        return sample;
    }
    Loaded& l = effects_[ref.guid];
    // (再生中でない - エディター: よく見直すので、パーティクル タブでの編集がすぐ出る。)
    if (now - l.lookedAt < (f.playing ? kLookSeldom : kLookOften)) return l.effect;
    l.lookedAt = now;
    const auto bytes = f.asset ? f.asset(ref) : std::nullopt;
    if (!bytes) {
        if (!l.effect) Tell(std::format("パーティクルのエフェクト ({}) が見つかりません", ref.guid));
        return l.effect;
    }
    if (l.effect && *bytes == l.bytes) return l.effect;
    std::string err;
    auto effect = particles::ReadEffect(*bytes, &err);
    if (!effect) {
        Tell(std::format("パーティクルのエフェクト ({}) を読めません: {}", ref.guid, err));
        return l.effect;
    }
    l.bytes = *bytes;
    l.effect = std::make_shared<const ParticleEffect>(std::move(*effect));
    return l.effect;
}

void ParticleRunner::Tell(const std::string& text) {
    if (told_.insert(text).second) log::Warn("{}", text);
}

double NowSeconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

std::shared_ptr<const particles::ModuleSource> ModuleFiles::Find(const particles::ParticleModule& m, std::string& file, const Read& read, const Name& name,
                                                                 bool often) {
    if (!m.builtin.empty()) return particles::BuiltinLookup(m, file);
    if (m.file.Empty()) return nullptr;
    Entry& e = files_[m.file.guid];
    const double now = NowSeconds();
    if (now - e.lookedAt >= (often ? kLookOften : kLookSeldom)) {
        e.lookedAt = now;
        if (e.name.empty()) e.name = name ? name(m.file) : std::string();
        if (e.name.empty()) e.name = m.file.guid;
        if (const auto bytes = read ? read(m.file) : std::nullopt; bytes && (!e.source || *bytes != e.bytes)) {
            e.bytes = *bytes;
            e.source = std::make_shared<const particles::ModuleSource>(particles::ParseModule(*bytes));
        }
    }
    file = e.name;
    return e.source;
}

ID3D11ShaderResourceView* ParticleImages::Find(const AssetRef& ref, platform::Gfx& gfx, const ModuleFiles::Read& read, bool often) {
    if (ref.Empty()) return nullptr;
    Entry& e = images_[ref.guid];
    if (e.generation != gfx.Generation()) {
        e = {};  // (なくなったデバイスで作ったもの)
        e.generation = gfx.Generation();
    }
    const double now = NowSeconds();
    if (now - e.lookedAt < (often ? kLookOften : kLookSeldom)) return e.view.Get();
    e.lookedAt = now;
    const auto bytes = read ? read(ref) : std::nullopt;
    if (!bytes || (e.view && *bytes == e.bytes)) return e.view.Get();
    e.bytes = *bytes;
    e.view.Reset();
    auto tell = [&](const std::string& why) {
        if (told_.insert(ref.guid + why).second) log::Warn("パーティクルの絵 ({}) を読めません: {}", ref.guid, why);
    };
    std::string err;
    const auto baked = asset::ReadBakedImage(*bytes, &err);  // (ゲームのもの: ベイク済み。エディターのもの: ファイル)
    if (!baked) return tell(err), nullptr;
    const auto* data = reinterpret_cast<const uint8_t*>(baked->picture.data());
    const auto image = platform::DecodeImage(gfx.Wic(), std::span(data, baked->picture.size()), platform::PixelOrder::Rgba, {1024, 1024}, &err);
    if (!image) return tell(err), nullptr;
    // ミップマップつき (3D 空間の絵が持つ、小さくしたコピー。光として平均する): 大きな絵を小さな
    // パーティクルや遠いパーティクルに貼ってもちらつかない (2026-11-18: 以前は 1 段しかなかった)。
    // テクセルは絵のまま (UNORM: パーティクルのシェーダーはそのまま受け取る)。
    const space3d::TexturePixels pixels = space3d::MakeTexturePixels(*image, true);
    if (pixels.levels.empty() || pixels.format != space3d::TextureFormat::Rgba8) return tell("ミップマップを作れません"), nullptr;
    D3D11_TEXTURE2D_DESC td{};
    td.Width = image->width;
    td.Height = image->height;
    td.MipLevels = static_cast<UINT>(pixels.levels.size());
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    std::vector<D3D11_SUBRESOURCE_DATA> init;
    for (const platform::Image& level : pixels.levels) init.push_back({level.pixels.data(), level.width * 4, 0});
    Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
    if (!gfx.D3D() || FAILED(gfx.D3D()->CreateTexture2D(&td, init.data(), &texture)) ||
        FAILED(gfx.D3D()->CreateShaderResourceView(texture.Get(), nullptr, &e.view))) {
        tell("GPU に上げられません");
        return nullptr;
    }
    return e.view.Get();
}

}  // namespace rm::game_x_particles
