#include "rm_engine/game_production/runtime/Transition.h"

#include "core/reflect/Data.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace rm::game_production {

namespace {

float Clamp01(float v) { return std::isfinite(v) ? std::clamp(v, 0.f, 1.f) : 1.f; }

// 演出の長さ (0 以下: 演出なし)。
float SecondsOf(const SceneTransition& how) { return std::isfinite(how.seconds) ? std::max(how.seconds, 0.f) : 0.f; }

}  // namespace

SceneTransition Sanitized(const SceneTransition& how) {
    // 保存して読み直す: 数は欄の Min / Max に収まり、数でないものは既定の値になる (reflect::SanitizeNumber)。
    SceneTransition out;
    reflect::Load(out, reflect::Save(how));
    return out;
}

bool HasEffect(const SceneTransition& how) { return how.kind != TransitionKind::Cut && SecondsOf(how) > 0; }

bool SwitchesAtStart(const SceneTransition& how) {
    switch (how.kind) {
        case TransitionKind::CrossFade:
        case TransitionKind::Slide:
        case TransitionKind::Crack:
        case TransitionKind::RuleImage: return true;
        case TransitionKind::Wipe:
        case TransitionKind::Iris: return how.style == TransitionStyle::Reveal;
        default: return false;
    }
}

const char* TransitionName(TransitionKind kind) {
    if (const reflect::EnumDesc* e = reflect::FindEnum(typeid(TransitionKind))) {
        if (const reflect::EnumItem* item = reflect::FindItem(*e, static_cast<int64_t>(kind))) return item->label ? item->label : item->name;
    }
    return "?";
}

void BeginTransition(TransitionRun& run, const SceneTransition& how, uint32_t seed) {
    const uint64_t serial = run.serial + 1;
    run = TransitionRun{};
    run.serial = serial;
    if (!HasEffect(how)) return;  // カット: すぐ切り替わる
    run.how = how;
    run.seed = seed;
    run.phase = SwitchesAtStart(how) ? TransitionPhase::Capture : TransitionPhase::Run;
    run.skipDt = true;  // (頼んだフレームの秒は、頼む前に過ぎたもの)
}

void WaitBeforeStart(TransitionRun& run) {
    if (run.phase == TransitionPhase::Capture && !run.waited) run.phase = TransitionPhase::Wait;
}

void StartAfterWait(TransitionRun& run) {
    if (run.phase != TransitionPhase::Wait) return;
    run.phase = TransitionPhase::Capture;
    run.skipDt = true;  // (待っていた時間は数えない)
}

bool StepTransition(TransitionRun& run, float realDt) {
    if (!run.Active()) return false;
    if (run.phase == TransitionPhase::Wait) return false;  // (StartAfterWait まで: 何も進めない)
    const float dt = std::exchange(run.skipDt, false) || !std::isfinite(realDt) ? 0.f : std::max(realDt, 0.f);
    if (run.phase == TransitionPhase::Capture) {
        // 頼んだフレームの Step: 描く道がこの後で前の画面を写す。次の Step (次のフレームの初め) で切り替える。
        return std::exchange(run.waited, true);
    }
    const float total = SecondsOf(run.how);
    run.elapsed += dt;
    if (!run.switched && !SwitchesAtStart(run.how) && run.elapsed >= total * 0.5f) {
        run.elapsed = total * 0.5f;  // 真ん中に引き戻す: 閉じきった幕の下で切り替える (またいで透けない)
        return true;
    }
    if (run.switched && run.elapsed >= total) ResetTransition(run);
    return false;
}

void TransitionSwitched(TransitionRun& run) {
    if (!run.Active()) return;
    run.switched = true;
    run.skipDt = true;  // (シーンを読んだフレームの時間で飛ばない)
    if (run.phase == TransitionPhase::Capture) {
        run.phase = TransitionPhase::Run;
        run.elapsed = 0;
    }
}

void ResetTransition(TransitionRun& run) {
    const uint64_t serial = run.serial;
    run = TransitionRun{};
    run.serial = serial;
}

float TransitionProgress(const TransitionRun& run) {
    const float total = SecondsOf(run.how);
    if (!run.Active() || total <= 0) return 0;
    return Clamp01(run.elapsed / total);
}

TransitionLook LookOf(const TransitionRun& run) {
    TransitionLook look;
    if (!run.Active() || run.phase == TransitionPhase::Wait) return look;  // (待つ間: 今のシーンがそのまま見える)
    look.visible = true;
    const EaseCurve ease = EaseCurveOf(static_cast<int>(run.how.ease));
    if (run.phase == TransitionPhase::Capture) {
        look.capture = true;  // (まだ切り替えていない: 前の画面のまま。写すだけ)
        return look;
    }
    const float p = TransitionProgress(run);
    if (SwitchesAtStart(run.how)) {
        look.snapshot = true;
        // 行き過ぎる曲線 (Back) でも 0..1 に収める: 前の画面が裏返ったり、透けすぎたりしない。
        look.amount = Clamp01(Eased(ease, p));
        return look;
    }
    // 幕: 前半は閉じる (0 → 1)、後半は開く (1 → 0)。切り替える前は真ん中で止まっている (StepTransition)。
    look.closing = !run.switched;
    look.cover = look.closing ? Clamp01(Eased(ease, p * 2)) : 1 - Clamp01(Eased(ease, p * 2 - 1));
    return look;
}

}  // namespace rm::game_production
