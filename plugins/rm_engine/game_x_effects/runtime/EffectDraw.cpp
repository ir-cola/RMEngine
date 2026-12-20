#include "rm_engine/game_x_effects/runtime/EffectDraw.h"

#include "base/Log.h"
#include "core/reflect/Reflect.h"
#include "rm_engine/game_production/runtime/LocalTime.h"
#include "rm_engine/game_x_effects/runtime/EffectInstance.h"
#include "rm_engine/game_x_effects/runtime/EffectSource.h"
#include "rm_engine/game_x_effects/runtime/EffectWorld.h"
#include "rm_engine/game_x_particles/runtime/CollisionShapes.h"
#include "rm_engine/game_x_particles/runtime/ParticleDraw.h"

#include <algorithm>
#include <set>
#include <unordered_map>

namespace rm::game_x_effects {

namespace {

class EffectDraw final : public game_x_3d::WorldDrawer {
public:
    void Prepare(const game_x_3d::WorldDrawFrame& f, std::vector<space3d::ExtraDraw>& out) override {
        animating_ = false;
        if (f.gfx.Generation() != generation_ || f.playing != playing_) {
            slots_.clear();  // (新しいデバイス、Play の開始か停止: 全部始めから)
            generation_ = f.gfx.Generation();
            playing_ = f.playing;
        }
        ID3D11Device* device = f.gfx.D3D();
        ID3D11DeviceContext* ctx = f.gfx.D3DContext();
        if (!device || !ctx) return;
        const bool often = !f.playing;
        const EffectWorld* world = f.playing ? FindEffectWorld(f.scene) : nullptr;
        const game_production::LocalTimeReader local(f.scene);
        const std::string type = reflect::TypeOf<EffectSource>().name;
        for (auto& [id, s] : slots_) s.seen = false;
        bool gathered = false;
        for (const auto& t : f.scene.TreeOrder()) {
            const game_production::Component* c = t.entity->FindComponent(type, 0);
            if (!c || !c->Known()) continue;
            const auto& src = *static_cast<const EffectSource*>(c->value.Get());
            const int id = t.entity->data.id;
            const space3d::Mat4* placed = f.world ? f.world(id) : nullptr;
            if (!placed) continue;  // (この絵の空間に居ない・オフ)
            InstanceFrame frame{.device = device, .ctx = ctx, .world = *placed};
            std::shared_ptr<const effects::Effect> effect;
            Slot* slot = nullptr;
            if (f.playing) {
                const EffectPlayback* p = world ? world->Find(id) : nullptr;
                if (!p || !p->effect || !p->playing) continue;
                effect = p->effect;
                slot = &slots_[id];
                frame.time = p->time;
                frame.round = p->round;
                frame.on = !p->stopped;
                frame.dt = f.dt * EffectRate(src, local(id));
            } else {
                if (std::find(f.selection.begin(), f.selection.end(), id) == f.selection.end()) continue;
                effect = assets_.Effect(src.effect, f.asset, often);
                if (!effect) continue;
                slot = &slots_[id];
                // 自分の時計: くり返す物はそのまま、くり返さない物は終わって少しあけて始めから。
                const float length = effects::EffectLength(*effect);
                const float span = effect->loop ? length : length + kPreviewRest;
                const float dt = f.dt * EffectRate(src, 1.f);
                const effects::Stepped st = effects::StepTime(slot->clock, dt, span, true);
                slot->clock = st.time;
                slot->round += static_cast<uint32_t>(st.wraps);
                frame.time = slot->clock;
                frame.round = slot->round;
                frame.on = true;
                frame.dt = dt;
            }
            slot->seen = true;
            animating_ = true;
            slot->instance.Set(effect);
            if (!gathered) {
                gathered = true;
                shapes_.clear();
                gravity_.clear();
                if (f.registry) {
                    for (const auto& s : f.registry->Contributions<game_x_particles::CollisionShapesInfo>(game_x_particles::kCollisionShapesPoint)) {
                        if (s.item->gather) s.item->gather(f.scene, f.world, shapes_);
                        if (s.item->gatherGravity) s.item->gatherGravity(f.scene, f.world, gravity_);
                    }
                }
                collide_.shapes = shapes_;
                collide_.gravity = gravity_;
            }
            frame.collide = &collide_;
            slot->instance.Advance(
                frame, [&](const AssetRef& ref) { return assets_.Particle(ref, f.asset, often); },
                [&](const particles::ParticleModule& m, std::string& file) { return assets_.Module(m, file, f.asset, f.name, often); });
            for (const std::string& p : slot->instance.TakeProblems()) Tell(p);
            out.push_back([this, instance = &slot->instance, gfx = &f.gfx, read = f.asset, often](const space3d::ExtraDrawContext& dc) {
                instance->Draw(dc.ctx, game_x_particles::ViewOf(dc), [&](const AssetRef& ref) { return assets_.Image(ref, *gfx, read, often); });
            });
        }
        std::erase_if(slots_, [](const auto& kv) { return !kv.second.seen; });
    }

    bool Animating() const override { return animating_; }

private:
    struct Slot {
        EffectInstance instance;
        float clock = 0;     // 止まっているエディターの時計
        uint32_t round = 0;  // 止まっているエディターのくり返しの回
        bool seen = false;
    };
    void Tell(const std::string& text) {
        if (told_.insert(text).second) log::Warn("{}", text);
    }

    EffectAssets assets_;
    std::unordered_map<int, Slot> slots_;  // (unordered_map の値は動かない: 描く関数が指したまま持てる)
    std::vector<particles::CollisionShape> shapes_;
    std::vector<particles::GravityFieldGpu> gravity_;
    particles::CollisionWorld collide_;
    std::set<std::string> told_;
    uint64_t generation_ = 0;
    bool playing_ = false;
    bool animating_ = false;
};

}  // namespace

std::unique_ptr<game_x_3d::WorldDrawer> CreateEffectDraw() { return std::make_unique<EffectDraw>(); }

}  // namespace rm::game_x_effects
