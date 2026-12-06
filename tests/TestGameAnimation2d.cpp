// 2D のコマ送り (docs/ANIMATION.md 7-4) のテスト: コマのクリップ (space2d/FrameClip: 読み書き・時刻とコマ・イベントが
// ループや逆再生でも 1 回ずつ) と、スプライトのアニメーター (状態とルール・混ぜる状態は一番重いクリップ・割合の引き継ぎ・
// 1 回のクリップの終わり・シーンのシステムがスプライトに書く)。

#include "Test.h"

#include "rm_engine/game_production/runtime/Components.h"
#include "rm_engine/game_x_2d/runtime/Sprite.h"
#include "rm_engine/game_x_animation2d/runtime/SpriteAnimationSystem.h"
#include "rm_engine/game_x_animation2d/runtime/SpriteAnimatorRun.h"
#include "rm_engine/space2d/runtime/FrameClip.h"

#include <cmath>

using namespace rm;
using namespace rm::space2d;
using namespace rm::game_x_animation2d;

namespace {

FrameClip Clip(const char* name, std::vector<int> frames, float fps, bool loop) {
    FrameClip c;
    c.name = name;
    c.frames = std::move(frames);
    c.framesPerSecond = fps;
    c.loop = loop;
    return c;
}

// 4 x 2 のシート: idle (0,1) 2 fps・walk (2,3,4,5) 8 fps・jump (6,7) 4 fps 1 回・run (4,5) 8 fps。
std::shared_ptr<FrameClipSet> Set() {
    auto s = std::make_shared<FrameClipSet>();
    s->columns = 4;
    s->rows = 2;
    s->clips = {Clip("idle", {0, 1}, 2, true), Clip("walk", {2, 3, 4, 5}, 8, true), Clip("jump", {6, 7}, 4, false), Clip("run", {4, 5}, 8, true)};
    return s;
}

std::shared_ptr<const animation::CompiledController> Rules() {
    const char* text = R"({"kind": "rm_engine.animator_rules",
      "params": [{"name": "speed", "type": "Float"}, {"name": "jump", "type": "Trigger"}],
      "states": [
        {"name": "Idle", "clip": "idle"},
        {"name": "Move", "kind": "Blend1D", "paramX": "speed", "motions": [{"clip": "walk", "x": 1}, {"clip": "run", "x": 3}]},
        {"name": "Jump", "clip": "jump", "loop": false, "exit": "OwnUntilEnd"}
      ],
      "rules": [
        {"condition": "jump", "to": "Jump"},
        {"from": "Jump", "condition": "ended", "to": "Idle"},
        {"condition": "speed > 0.1", "to": "Move"},
        {"condition": "", "to": "Idle"}
      ]})";
    std::string err;
    const auto c = animation::ReadController(text, &err);
    CHECK(c.has_value());
    if (!c) return nullptr;
    return std::make_shared<const animation::CompiledController>(animation::Compile(*c));
}

}  // namespace

RM_TEST(FrameClip_ReadWriteAndTime) {
    FrameClipSet s = *Set();
    s.clips[1].events = {{1, "Step", 2, "左"}};
    const std::string text = WriteFrameClips(s);
    std::string err;
    const auto back = ReadFrameClips(text, &err);
    CHECK(back && back->columns == 4 && back->rows == 2 && back->clips.size() == 4);
    if (!back) return;
    CHECK(back->clips[1].frames == std::vector<int>({2, 3, 4, 5}) && back->clips[1].events.size() == 1 && back->clips[1].events[0].name == "Step");
    CHECK(!ReadFrameClips(R"({"kind": "other"})", &err) && !err.empty());
    CHECK(!ReadFrameClips("{", &err));
    // 名前で引く (空: 最初)。
    CHECK(FindFrameClip(s, "") == 0 && FindFrameClip(s, "run") == 3 && FindFrameClip(s, "fly") == -1);
    // 長さと時刻 -> コマ。ループは回り、ループでなければ最後で止まる。
    CHECK(std::fabs(ClipSeconds(s.clips[1], 8) - 0.5f) < 1e-6f);
    CHECK(CellAt(s.clips[1], 8, 0.0, true) == 2 && CellAt(s.clips[1], 8, 0.125, true) == 3 && CellAt(s.clips[1], 8, 0.5, true) == 2);
    CHECK(CellAt(s.clips[1], 8, 0.625, true) == 3 && CellAt(s.clips[1], 8, -0.125, true) == 5);
    CHECK(CellAt(s.clips[2], 8, 10.0, false) == 7 && CellAt(s.clips[2], 8, -1.0, false) == 6);
    // 並びが空: 画像の全部のセル。
    const FrameClip all = Clip("all", {}, 8, true);
    CHECK(StepCount(all, 8) == 8 && CellAt(all, 8, 0.875, true) == 7);
    CHECK(ClipSeconds(Clip("still", {1}, 0, true), 8) == 0 && CellAt(Clip("still", {3}, 0, true), 8, 5.0, true) == 3);
}

RM_TEST(FrameClip_EventsOncePerPass) {
    FrameClip c = Clip("walk", {2, 3, 4, 5}, 8, true);
    c.events = {{0, "Zero", 0, ""}, {2, "Two", 0, ""}};
    std::vector<const FrameEvent*> out;
    auto names = [&] {
        std::string s;
        for (const FrameEvent* e : out) s += e->name + " ";
        out.clear();
        return s;
    };
    // 流し始めは始めのコマのイベントも。2 周で 2 回ずつ。刻みの境目は 1 回だけ。
    double t = 0;
    for (int i = 0; i < 32; ++i) {
        PassedFrameEvents(c, 8, t, t + 1.0 / 32.0, i == 0, true, out);
        t += 1.0 / 32.0;
    }
    CHECK(names() == "Zero Two Zero Two Zero ");
    // 大きな dt でも順に。
    PassedFrameEvents(c, 8, 0.0, 1.0, false, true, out);
    CHECK(names() == "Two Zero Two Zero ");
    // 逆再生: 下がって入ったコマ。
    PassedFrameEvents(c, 8, 0.5, 0.0, true, true, out);
    CHECK(names() == "Two Zero ");
    // ループでない: 1 回だけ。
    c.loop = false;
    PassedFrameEvents(c, 8, 0.0, 3.0, true, false, out);
    CHECK(names() == "Zero Two ");
    PassedFrameEvents(c, 8, 0.5, 2.0, false, false, out);
    CHECK(names().empty());
    // 速さ 0・イベント無し。
    PassedFrameEvents(Clip("x", {1}, 0, true), 8, 0, 1, true, true, out);
    CHECK(out.empty());
}

RM_TEST(SpriteAnim_RulesAndBlend) {
    SpriteAnimator a;
    SpriteAnimatorRun& run = RunOf(a, 7);
    BindSet(run, Set());
    BindSpriteRules(run, a, Rules());
    std::vector<const FrameEvent*> fired;
    auto step = [&](float dt) {
        StepSpriteRules(run, a, dt);
        StepSprite(run, a, dt, fired);
    };
    step(0.01f);
    CHECK(animation::RunStateName(run) == "Idle" && a.clip == "idle" && CurrentCell(run, a) == 0);
    step(0.5f);
    CHECK(CurrentCell(run, a) == 1);
    // 速さ 1: 混ぜる状態の一番重いクリップ walk。
    animation::SetRunParam(run, "speed", 1.f, false);
    step(0.01f);
    CHECK(animation::RunStateName(run) == "Move" && a.clip == "walk");
    step(0.25f);  // walk の半分 (2 コマ分)
    const float half = StateFraction(run, a);
    CHECK(half > 0.45f && half < 0.6f);
    // 速さ 3: 一番重いのが run に替わる。割合は引き継ぐ。
    animation::SetRunParam(run, "speed", 3.f, false);
    StepSpriteRules(run, a, 0.f);
    CHECK(a.clip == "run" && animation::RunStateName(run) == "Move" && std::fabs(StateFraction(run, a) - half) < 0.02f);
    CHECK(run.blend.size() == 2 && run.blend[1] > 0.99f);
    // トリガー: 1 回のジャンプ。終わるまで歩きに戻らない。終わったら Idle -> Move。
    animation::SetRunParam(run, "jump", 1.f, true);
    step(0.01f);
    CHECK(animation::RunStateName(run) == "Jump" && a.clip == "jump" && !a.loop && CurrentCell(run, a) == 6);
    step(0.3f);
    CHECK(CurrentCell(run, a) == 7 && !Ended(run, a));
    step(0.1f);
    CHECK(animation::RunStateName(run) == "Jump");
    step(0.2f);
    CHECK(Ended(run, a) || animation::RunStateName(run) != "Jump");
    step(0.01f);
    CHECK(animation::RunStateName(run) == "Idle" || animation::RunStateName(run) == "Move");
    // 状態へ直接・無い名前。
    CHECK(PlayState(run, a, "Jump") && a.clip == "jump" && !PlayState(run, a, "Fly"));
    CHECK(!PlayClip(run, a, "fly") && PlayClip(run, a, "walk") && a.clip == "walk");
}

RM_TEST(SpriteAnim_NoRulesPauseAndTime) {
    SpriteAnimator a;
    a.clip = "jump";
    a.playOnStart = false;
    SpriteAnimatorRun& run = RunOf(a, 1);
    BindSet(run, Set());
    std::vector<const FrameEvent*> fired;
    StepSprite(run, a, 1.f, fired);
    CHECK(CurrentCell(run, a) == 6 && run.paused);
    run.paused = false;
    StepSprite(run, a, 0.25f, fired);
    CHECK(CurrentCell(run, a) == 7);
    // 部品がループでも、クリップが 1 回なら 1 回。
    CHECK(!Looping(run, a) && Ended(run, a) == false);
    StepSprite(run, a, 1.f, fired);
    CHECK(Ended(run, a) && std::fabs(Time(run, a) - 0.5f) < 1e-6f);
    SetTime(run, 0.f);
    CHECK(CurrentCell(run, a) == 6);
    // 逆向き: 終わりから。
    a.speed = -1;
    PlayClip(run, a, "jump");
    CHECK(CurrentCell(run, a) == 7);
    StepSprite(run, a, 0.3f, fired);
    CHECK(CurrentCell(run, a) == 6);
    // 別のエンティティに写った部品は、新しい再生。
    SpriteAnimator b = a;
    CHECK(&RunOf(b, 2) != a.run.get());
    // 「1 秒のコマ数」が 0 の止め絵 (長さ 0) は、1 回のクリップでも「終わった」にならない (ended のルールがすぐ抜けない)。
    auto stills = std::make_shared<FrameClipSet>();
    stills->columns = 4;
    stills->rows = 2;
    stills->clips = {Clip("still", {3}, 0, false)};
    SpriteAnimator still;
    still.clip = "still";
    SpriteAnimatorRun& stillRun = RunOf(still, 3);
    BindSet(stillRun, stills);
    StepSprite(stillRun, still, 0.5f, fired);
    CHECK(!Looping(stillRun, still) && Duration(stillRun) == 0 && !Ended(stillRun, still));
}

RM_TEST(SpriteAnim_SystemWritesSprite) {
    // 部品の型を登録したシーンで、システムがクリップ集を読んでスプライトに書き、イベントを送る。
    const reflect::TypeDesc& spriteType = reflect::TypeOf<game_x_2d::Sprite>();
    const reflect::TypeDesc& animatorType = reflect::TypeOf<SpriteAnimator>();
    game_production::Scene scene;
    scene.SetComponentTypes({&spriteType, &animatorType});
    const int hero = scene.Create("Hero");
    CHECK(scene.AddComponent(hero, spriteType) && scene.AddComponent(hero, animatorType));
    auto& a = *static_cast<SpriteAnimator*>(scene.Find(hero)->FindComponent(animatorType.name)->value.Get());
    a.clips.guid = "set";
    a.clip = "walk";
    FrameClipSet set = *Set();
    set.image.guid = "sheet";
    set.clips[1].events = {{1, "Step", 0, ""}};
    game_production::AssetAccess assets;
    const std::string bytes = WriteFrameClips(set);
    assets.bytes = [&](const AssetRef& ref) -> std::optional<std::string> {
        return ref.guid == "set" ? std::optional<std::string>(bytes) : std::nullopt;
    };
    std::vector<game_production::SystemEvent> events;
    game_production::SystemContext ctx{scene};
    ctx.assets = &assets;
    ctx.events = &events;
    ctx.dt = 0.125f;
    RunSpriteAnimators(ctx);
    const auto& sprite = *static_cast<game_x_2d::Sprite*>(scene.Find(hero)->FindComponent(spriteType.name)->value.Get());
    CHECK(sprite.image.guid == "sheet" && sprite.columns == 4 && sprite.rows == 2 && sprite.cell == 3);
    CHECK(events.size() == 1 && events[0].name == "Step");
    RunSpriteAnimators(ctx);
    CHECK(sprite.cell == 4);
}
