#include "rm_engine/animation/runtime/RulesRun.h"

#include <algorithm>
#include <cmath>

namespace rm::animation {

void BindRun(RulesRun& run, std::shared_ptr<const CompiledController> rules) {
    run.rules = std::move(rules);
    run.state = -1;
    run.rule = -1;
    run.checks.clear();
    run.params = {};
    run.blend.clear();
    run.stateClock = 0;
    run.looped = false;
    if (!run.rules) return;
    run.params = StartValues(*run.rules);
    for (const auto& [name, value] : run.pendingParams) SetParam(run.params, *run.rules, name, value);
    run.pendingParams.clear();
}

bool SetRunParam(RulesRun& run, std::string_view name, float value, bool trigger) {
    if (!run.rules) {
        // ルールがまだ無い (読む前・ルールの無いアニメーター): 名前ごとに最後の値だけを取っておく (毎フレーム送ると
        // 増え続けていた - 2026-12-04)。
        const float v = trigger ? 1.f : value;
        for (auto& [n, old] : run.pendingParams) {
            if (n == name) {
                old = v;
                return true;
            }
        }
        run.pendingParams.emplace_back(std::string(name), v);
        return true;
    }
    return trigger ? SetTrigger(run.params, *run.rules, name) : SetParam(run.params, *run.rules, name, value);
}

float RunParam(const RulesRun& run, std::string_view name) {
    if (!run.rules) {
        for (auto it = run.pendingParams.rbegin(); it != run.pendingParams.rend(); ++it) {
            if (it->first == name) return it->second;
        }
        return 0.f;
    }
    return ParamOf(run.params, *run.rules, name);
}

std::string_view RunStateName(const RulesRun& run) {
    if (!run.rules || run.state < 0 || static_cast<size_t>(run.state) >= run.rules->states.size()) return {};
    return run.rules->states[static_cast<size_t>(run.state)].name;
}

const std::string& MainClip(const AnimState& s) {
    static const std::string none;
    if (s.kind == StateKind::Clip) return s.clip;
    return s.motions.empty() ? none : s.motions.front().clip;
}

void MarkEntered(StateRun& s, int index, float time) {
    s.state = index;
    s.stateClock = 0;
    s.looped = false;
    s.lastTime = time;
}

RuleStep StepStateRules(const CompiledController& c, ParamValues& v, StateRun& s, const PlayNow& now, float dt) {
    const float step = std::isfinite(dt) && dt > 0 ? dt : 0.f;
    s.stateClock += step;
    // ループが 1 周したか (時刻が戻った: 前向きなら小さく、逆向きなら大きく)。
    if (now.playing && now.loop && (now.forward ? now.time + 1e-4f < s.lastTime : now.time > s.lastTime + 1e-4f)) s.looped = true;
    s.lastTime = now.time;
    StateNow sn;
    sn.state = s.state;
    sn.t = now.duration > 0 ? std::clamp(now.time / now.duration, 0.f, 1.f) : 0.f;
    sn.ended = now.loop ? s.looped : now.ended;
    const RuleStep r = StepRules(c, v, sn, step, &s.checks);
    if (r.rule >= 0) s.rule = r.rule;
    return r;
}

}  // namespace rm::animation
