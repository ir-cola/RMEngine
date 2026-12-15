#include "rm_engine/game_x_mesh_edit/runtime/Register.h"

#include "rm_engine/game_production/runtime/Components.h"
#include "rm_engine/game_production/runtime/PlayServices.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/game_x_3d/runtime/MeshRenderer.h"
#include "rm_engine/game_x_mesh_edit/runtime/ScriptSlice.h"
#include "rm_engine/game_x_mesh_edit/runtime/SliceScene.h"
#include "rm_engine/game_x_mesh_edit/runtime/Sliceable.h"

#include <algorithm>

// rmgen --builtin rm_engine/game_x_mesh_edit が scripts/ から作る (src/RM.ScriptTemplates.targets)。
extern "C" const RmModule* rm_builtin_scripts__rm_engine__game_x_mesh_edit(const RmApi* api);

namespace rm::game_x_mesh_edit {

namespace {

// アセットの読み方を覚える (スクリプトが斬るときにモデルを読む)。固定の刻みとフレームの両方の初めに。
void RunRemember(game_production::SystemContext& ctx) { RememberAssets(ctx.scene, ctx.assets); }

// かけらの残し方「時間で消す」: 斬ってからの秒を数え、薄くし、消す (スクリプトと同じく、フレームの終わりに EndPlay してから)。
class PieceService final : public game_production::PlayService {
public:
    void Frame(const game_production::PlayFrame& f) override {
        game_production::Scene& scene = f.scene;
        const std::string mesh = reflect::TypeOf<game_x_3d::MeshRenderer>().name;
        game_production::ForEachComponent(scene, reflect::TypeOf<Sliceable>().name, [&](game_production::SceneEntity& e, game_production::Component& c) {
            auto& s = *static_cast<Sliceable*>(c.value.Get());
            if (s.age < 0) return;
            s.age += f.dt;
            if (s.keep != PieceKeep::Fade) return;
            const float t = s.age - s.lifetime;
            if (t < 0) return;
            game_production::Component* m = e.FindComponent(mesh);
            auto* mr = m && m->Known() ? static_cast<game_x_3d::MeshRenderer*>(m->value.Get()) : nullptr;
            if (t >= s.fadeTime) {
                s.age = -2;
                if (f.world) f.world->destroyAsked.push_back(e.data.id);
                else if (mr) mr->color.a = 0;
                return;
            }
            if (!mr) return;
            if (s.fadeFrom < 0) s.fadeFrom = mr->color.a;
            mr->color.a = s.fadeFrom * std::clamp(1 - t / s.fadeTime, 0.0f, 1.0f);
        });
    }
};

std::unique_ptr<game_production::PlayService> CreatePieceService(const game_production::PlayHost&) { return std::make_unique<PieceService>(); }

}  // namespace

void RegisterRuntime(RuntimeRegistry& registry) {
    // 部品「斬れる」「刃」: データだけ。斬るのはスクリプト (rm::Slice) と、エディターの試し斬り。
    static const game_production::ComponentInfo kSliceable{.type = &reflect::TypeOf<Sliceable>, .space = "3d", .folder = "形の加工"};
    registry.Contribute(game_production::kComponentPoint, kSliceable);
    static const game_production::ComponentInfo kBlade{.type = &reflect::TypeOf<SliceBlade>, .space = "3d", .folder = "形の加工"};
    registry.Contribute(game_production::kComponentPoint, kBlade);
    static const game_production::SystemInfo kRememberFixed{"斬る (アセット)", game_production::SystemPhase::Fixed, -100, &RunRemember};
    registry.Contribute(game_production::kSystemPoint, kRememberFixed);
    static const game_production::SystemInfo kRememberFrame{"斬る (アセット・フレーム)", game_production::SystemPhase::Frame, -100, &RunRemember};
    registry.Contribute(game_production::kSystemPoint, kRememberFrame);
    static const game_production::PlayServiceInfo kPieces{"rm_engine.game_x_mesh_edit.pieces", &CreatePieceService, "斬ったかけら"};
    registry.Contribute(game_production::kPlayServicePoint, kPieces);
    // スクリプト: rm::Slice (sdk/RMSlice.h)。スクリプトが include していれば、部品が無くても書き出したゲームに入れる。
    registry.Contribute(game_production::kScriptApiPoint, ScriptSlicePart());
    static const game_production::ScriptHeaderInfo kHeader{"RMSlice.h"};
    registry.Contribute(game_production::kScriptHeaderPoint, kHeader);
    // テンプレートのスクリプト: マウスで斬る。テンプレートの版: 中身を変えたら上げる (「自分のスクリプトにする」で写したものの先頭に書く)。
    static const game_production::BuiltinScriptsInfo kScripts{&rm_builtin_scripts__rm_engine__game_x_mesh_edit, "1", "形の加工"};
    registry.Contribute(game_production::kBuiltinScriptsPoint, kScripts);
}

}  // namespace rm::game_x_mesh_edit

RM_RUNTIME_ENTRY(rm_engine, game_x_mesh_edit, rm::game_x_mesh_edit::RegisterRuntime)
