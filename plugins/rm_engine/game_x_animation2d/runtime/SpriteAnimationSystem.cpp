#include "rm_engine/game_x_animation2d/runtime/SpriteAnimationSystem.h"

#include "base/Log.h"
#include "platform/Shell.h"
#include "rm_engine/game_production/runtime/LocalTime.h"
#include "rm_engine/game_x_2d/runtime/Sprite.h"
#include "rm_engine/game_x_2d/runtime/SpriteAnimation.h"
#include "rm_engine/game_x_animation2d/runtime/SpriteAnimatorRun.h"

#include <format>

namespace rm::game_x_animation2d {

namespace {

using game_production::AssetAccess;
using game_production::Component;
using game_production::SceneEntity;

std::optional<std::string> AssetBytes(const AssetAccess* assets, const AssetRef& ref, std::string* err) {
    std::optional<std::string> bytes;
    if (assets && assets->bytes) bytes = assets->bytes(ref);
    if (!bytes && assets && assets->file) {
        if (const auto file = assets->file(ref); !file.empty()) bytes = platform::ReadFileBytes(file, err);
    }
    if (!bytes && err && err->empty()) *err = "ファイルが見つかりません";
    return bytes;
}

}  // namespace

void RunSpriteAnimators(game_production::SystemContext& ctx) {
    const game_production::LocalTimeReader local(ctx.scene);  // (ヒットストップ: 物ごとの速さ)
    game_production::ForEachComponent(ctx.scene, reflect::TypeOf<SpriteAnimator>().name, [&](SceneEntity& e, Component& c) {
        if (!c.Known()) return;
        SpriteAnimator& a = *static_cast<SpriteAnimator*>(c.value.Get());
        SpriteAnimatorRun& run = RunOf(a, e.data.id);
        // コマのクリップ集 (替えたら読み直す)。
        if (a.clips.guid != run.setId) {
            run.setId = a.clips.guid;
            run.setFailed = false;
            BindSet(run, nullptr);
        }
        if (!run.set && !run.setFailed && !a.clips.Empty()) {
            std::string err;
            const auto bytes = AssetBytes(ctx.assets, a.clips, &err);
            auto set = bytes ? space2d::ReadFrameClips(*bytes, &err) : std::nullopt;
            if (!set) {
                run.setFailed = true;
                log::Warn("スプライトのアニメーター ({}): コマのクリップ集を読めません ({})", e.data.name, err);
            } else {
                BindSet(run, std::make_shared<const space2d::FrameClipSet>(std::move(*set)));
            }
        }
        // 状態とルール (3D と同じ .rmanim)。行の問題は 1 度だけ知らせる。
        if (a.rules.guid != run.rulesId) {
            run.rulesId = a.rules.guid;
            run.rulesFailed = false;
            BindSpriteRules(run, a, nullptr);
            if (!a.rules.Empty()) {
                std::string err;
                const auto bytes = AssetBytes(ctx.assets, a.rules, &err);
                auto controller = bytes ? animation::ReadController(*bytes, &err) : std::nullopt;
                if (!controller) {
                    run.rulesFailed = true;
                    log::Warn("スプライトのアニメーター ({}): 状態とルールを読めません ({})", e.data.name, err);
                } else {
                    auto rules = std::make_shared<const animation::CompiledController>(animation::Compile(*controller));
                    for (size_t i = 0; i < rules->rules.size(); ++i) {
                        if (!rules->rules[i].problem.empty()) log::Warn("スプライトのアニメーター ({}): ルール {}: {}", e.data.name, i + 1, rules->rules[i].problem);
                    }
                    if (rules->states.empty()) log::Warn("スプライトのアニメーター ({}): 状態とルールに状態がありません", e.data.name);
                    BindSpriteRules(run, a, std::move(rules));
                }
            }
        }
        if (!run.set) return;
        if (!a.clip.empty() && space2d::FindFrameClip(*run.set, a.clip) < 0 && run.missing != a.clip) {
            log::Warn("スプライトのアニメーター ({}): コマのクリップ集にクリップ「{}」がありません", e.data.name, a.clip);
            run.missing = a.clip;
        }
        const float own = ctx.dt * local(e.data.id);
        StepSpriteRules(run, a, own);
        std::vector<const space2d::FrameEvent*> fired;
        StepSprite(run, a, own, fired);
        // スプライトに書く (画像・切り方・コマ)。
        Component* sc = e.FindComponent(reflect::TypeOf<game_x_2d::Sprite>().name);
        if (!sc || !sc->Known()) {
            if (!run.toldNoSprite) log::Warn("スプライトのアニメーター ({}): 同じエンティティにスプライトがありません", e.data.name);
            run.toldNoSprite = true;
        } else {
            auto& sprite = *static_cast<game_x_2d::Sprite*>(sc->value.Get());
            if (!run.toldBoth && e.FindComponent(reflect::TypeOf<game_x_2d::SpriteAnimation>().name)) {
                log::Warn("スプライトのアニメーター ({}): 「スプライトのアニメーション」もありますが、アニメーターが勝ちます", e.data.name);
                run.toldBoth = true;
            }
            if (!run.set->image.Empty()) sprite.image = run.set->image;
            sprite.columns = run.set->columns;
            sprite.rows = run.set->rows;
            if (const int cell = CurrentCell(run, a); cell >= 0) sprite.cell = cell;
            if (!run.toldPlaying && run.started && !run.paused && CurrentClip(run) && Time(run, a) > 0) {
                // (書き出したゲームの検査 tools/check_export.ps1 の game_anim2d がこの行を探す)
                log::Info("スプライトのアニメーター: 「{}」がクリップ「{}」のコマ {} を見せました ({:.2f} 秒)", e.data.name, CurrentClip(run)->name,
                          sprite.cell, Time(run, a));
                run.toldPlaying = true;
            }
        }
        if (ctx.events) {
            for (const space2d::FrameEvent* ev : fired) ctx.events->push_back({e.data.id, ev->name, ev->number, ev->text, e.data.id});
        }
    });
}

}  // namespace rm::game_x_animation2d
