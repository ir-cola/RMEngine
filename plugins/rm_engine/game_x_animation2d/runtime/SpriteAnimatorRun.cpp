#include "rm_engine/game_x_animation2d/runtime/SpriteAnimatorRun.h"

#include <algorithm>
#include <cmath>

namespace rm::game_x_animation2d {

namespace {

int Cells(const SpriteAnimatorRun& run) { return run.set ? space2d::CellCount(*run.set) : 1; }

float Speed(const SpriteAnimator& a) { return std::isfinite(a.speed) ? std::clamp(a.speed, -10.f, 10.f) : 1.f; }

// 混ぜる状態の今の重みを run.blend に書き、一番重いクリップの名前を返す (混ぜない状態: null)。
const std::string* HeaviestClip(SpriteAnimatorRun& run, int state) {
    if (!run.rules) return nullptr;
    animation::StateBlend(*run.rules, run.params, state, run.blend);
    if (run.blend.empty() || state < 0 || static_cast<size_t>(state) >= run.rules->states.size()) return nullptr;
    const animation::AnimState& s = run.rules->states[static_cast<size_t>(state)];
    const size_t n = std::min(run.blend.size(), s.motions.size());
    if (n == 0) return nullptr;
    size_t best = 0;
    for (size_t k = 1; k < n; ++k) {
        if (run.blend[k] > run.blend[best]) best = k;
    }
    return &s.motions[best].clip;
}

// クリップを `clip` に替える。`fraction` < 0: 始めから (逆向きでループしないなら終わりから)。
void Switch(SpriteAnimatorRun& run, SpriteAnimator& a, std::string_view clip, float fraction) {
    a.clip = std::string(clip);
    if (!run.set) return;  // (まだ読んでいない: 最初の StepSprite が欄のクリップを流す)
    run.clip = space2d::FindFrameClip(*run.set, a.clip);
    run.playing = a.clip;
    const float length = Duration(run);
    if (fraction >= 0) {
        run.time = static_cast<double>(fraction) * length;
        run.fresh = false;
    } else {
        run.time = Speed(a) < 0 && !Looping(run, a) ? length : 0.0;
        run.fresh = true;
    }
}

// 状態 `index` に入る: そのクリップ・ループ・速さを欄に書く (混ぜる状態は一番重いクリップ)。フェードは使わない。
void EnterState(SpriteAnimatorRun& run, SpriteAnimator& a, int index) {
    if (!run.rules || index < 0 || static_cast<size_t>(index) >= run.rules->states.size()) return;
    const animation::AnimState& s = run.rules->states[static_cast<size_t>(index)];
    a.loop = s.loop;
    a.speed = std::isfinite(s.speed) ? std::clamp(s.speed, -10.f, 10.f) : 1.f;
    const std::string* heaviest = HeaviestClip(run, index);
    Switch(run, a, heaviest ? *heaviest : animation::MainClip(s), -1.f);
    run.paused = false;
    run.asked = true;
    animation::MarkEntered(run, index, Time(run, a));
}

}  // namespace

SpriteAnimatorRun& RunOf(SpriteAnimator& a, int entity) {
    if (!a.run || a.run->owner != entity) {
        a.run = std::make_shared<SpriteAnimatorRun>();
        a.run->owner = entity;
    }
    return *a.run;
}

void BindSet(SpriteAnimatorRun& run, std::shared_ptr<const space2d::FrameClipSet> set) {
    run.set = std::move(set);
    run.started = false;
    run.clip = -1;
    run.time = 0;
    run.fresh = false;
    run.missing.clear();
}

void BindSpriteRules(SpriteAnimatorRun& run, SpriteAnimator& a, std::shared_ptr<const animation::CompiledController> rules) {
    animation::BindRun(run, std::move(rules));
    if (run.rules) EnterState(run, a, 0);
}

void StepSpriteRules(SpriteAnimatorRun& run, SpriteAnimator& a, float dt) {
    if (!run.rules || run.rules->states.empty()) return;
    if (run.state < 0) EnterState(run, a, 0);
    const animation::PlayNow now{Time(run, a), Duration(run), Looping(run, a), Speed(a) >= 0, run.started && !run.paused, Ended(run, a)};
    const animation::RuleStep r = animation::StepStateRules(*run.rules, run.params, run, now, dt);
    if (r.to >= 0) EnterState(run, a, r.to);
    // 混ぜる状態: 一番重いクリップに替える (割合を引き継ぐ)。
    if (const std::string* heaviest = HeaviestClip(run, run.state); heaviest && *heaviest != a.clip) {
        const float fraction = StateFraction(run, a);
        Switch(run, a, *heaviest, run.set ? fraction : -1.f);
        run.lastTime = Time(run, a);  // (状態は同じ: 1 周の数え直しだけ - 時刻が変わったことを 1 周と見ない)
    }
}

void StepSprite(SpriteAnimatorRun& run, const SpriteAnimator& a, float dt, std::vector<const space2d::FrameEvent*>& fired) {
    if (!run.set) return;
    if (!run.started || a.clip != run.playing) {
        // 始め・欄のクリップが変わった (インスペクター・スクリプト)。
        run.clip = space2d::FindFrameClip(*run.set, a.clip);
        run.playing = a.clip;
        run.time = Speed(a) < 0 && !Looping(run, a) ? Duration(run) : 0.0;
        run.fresh = true;
        if (!run.started) run.paused = !(a.playOnStart || run.asked);
        run.started = true;
    }
    const space2d::FrameClip* c = CurrentClip(run);
    if (!c || run.paused) return;
    const double before = run.time;
    const double step = std::isfinite(dt) && dt > 0 ? static_cast<double>(dt) * Speed(a) : 0.0;
    run.time += step;
    const bool loop = Looping(run, a);
    if (!loop) run.time = std::clamp(run.time, 0.0, static_cast<double>(Duration(run)));
    const bool start = run.fresh;
    run.fresh = false;
    space2d::PassedFrameEvents(*c, Cells(run), before, run.time, start, loop, fired);
}

bool PlayClip(SpriteAnimatorRun& run, SpriteAnimator& a, std::string_view clip) {
    run.paused = false;
    run.asked = true;
    if (run.set && space2d::FindFrameClip(*run.set, clip) < 0) return false;
    Switch(run, a, clip, -1.f);
    return true;
}

bool PlayState(SpriteAnimatorRun& run, SpriteAnimator& a, std::string_view state) {
    if (!run.rules) return false;
    const int i = run.rules->FindState(state);
    if (i < 0) return false;
    EnterState(run, a, i);
    return true;
}

const space2d::FrameClip* CurrentClip(const SpriteAnimatorRun& run) {
    if (!run.set || run.clip < 0 || static_cast<size_t>(run.clip) >= run.set->clips.size()) return nullptr;
    return &run.set->clips[static_cast<size_t>(run.clip)];
}

bool Looping(const SpriteAnimatorRun& run, const SpriteAnimator& a) {
    const space2d::FrameClip* c = CurrentClip(run);
    return a.loop && (!c || c->loop);
}

float Duration(const SpriteAnimatorRun& run) {
    const space2d::FrameClip* c = CurrentClip(run);
    return c ? space2d::ClipSeconds(*c, Cells(run)) : 0.f;
}

float Time(const SpriteAnimatorRun& run, const SpriteAnimator& a) {
    const space2d::FrameClip* c = CurrentClip(run);
    return c ? static_cast<float>(space2d::ClipTimeIn(*c, Cells(run), run.time, Looping(run, a))) : 0.f;
}

void SetTime(SpriteAnimatorRun& run, float seconds) {
    if (std::isfinite(seconds)) run.time = std::clamp(static_cast<double>(seconds), 0.0, static_cast<double>(Duration(run)));
}

bool Ended(const SpriteAnimatorRun& run, const SpriteAnimator& a) {
    const space2d::FrameClip* c = CurrentClip(run);
    if (!c || !run.started || Looping(run, a)) return false;
    // 長さが 0 (「1 秒のコマ数」が 0 の止め絵): 終わりは無い (2026-12-04: 最初のフレームから「終わった」になり、
    // ended を条件にしたルールが止め絵の状態からすぐ抜けていた)。
    const float length = Duration(run);
    if (!(length > 0)) return false;
    return Speed(a) < 0 ? run.time <= 0 : run.time >= length - 1e-6;
}

float StateFraction(const SpriteAnimatorRun& run, const SpriteAnimator& a) {
    const float d = Duration(run);
    return d > 0 ? std::clamp(Time(run, a) / d, 0.f, 1.f) : 0.f;
}

int CurrentCell(const SpriteAnimatorRun& run, const SpriteAnimator& a) {
    const space2d::FrameClip* c = CurrentClip(run);
    return c ? space2d::CellAt(*c, Cells(run), run.time, Looping(run, a)) : -1;
}

}  // namespace rm::game_x_animation2d
