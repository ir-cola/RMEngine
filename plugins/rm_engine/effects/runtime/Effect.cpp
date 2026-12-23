#include "rm_engine/effects/runtime/Effect.h"

#include "base/Json.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace rm::effects {

std::optional<Effect> ReadEffect(std::string_view bytes, std::string* error, reflect::Unknowns* unknowns) {
    json::ParseError pe;
    const auto v = json::Parse(bytes, &pe);
    if (!v) {
        if (error) *error = std::format("JSON として読めません ({} 行目: {})", pe.line, pe.message);
        return std::nullopt;
    }
    if (!v->IsObject() || v->Get("kind").AsString() != kEffectKind) {
        if (error) *error = "エフェクトのファイルではありません";
        return std::nullopt;
    }
    EffectFile file;
    reflect::Unknowns u;
    reflect::Load(file, *v, &u);
    if (unknowns) *unknowns = std::move(u);
    return std::move(file.effect);
}

std::string WriteEffect(const Effect& effect, const reflect::Unknowns* unknowns) {
    EffectFile file;
    file.kind = kEffectKind;
    file.effect = effect;
    return json::Write(reflect::Save(file, unknowns));
}

float EffectLength(const Effect& effect) {
    float length = 0;
    for (const EffectItem& item : effect.items) {
        if (!item.enabled) continue;
        const float end = std::max(item.start, 0.f) + std::max(item.duration, 0.f);
        if (std::isfinite(end)) length = std::max(length, end);
    }
    return length;
}

std::optional<float> ItemProgress(const EffectItem& item, float t) {
    if (!item.enabled) return std::nullopt;
    const float start = std::max(item.start, 0.f);
    const float duration = std::max(item.duration, 0.f);
    if (!std::isfinite(t) || !std::isfinite(start) || !(duration > 0) || t < start || t >= start + duration) return std::nullopt;
    return std::clamp((t - start) / duration, 0.f, 1.f);
}

Stepped StepTime(float time, float dt, float length, bool loop) {
    Stepped s;
    s.time = time + (std::isfinite(dt) ? std::max(dt, 0.f) : 0.f);
    if (!loop) return s;
    if (!(length > 0)) {
        s.time = 0;
        return s;
    }
    while (s.time >= length && s.wraps < 1000) {
        s.time -= length;
        ++s.wraps;
    }
    if (s.time >= length) s.time = std::fmod(s.time, length);  // (とても大きな dt)
    return s;
}

float Sample(const FloatTrack& track, float u) {
    const float k = Eased(CurveOf(track.ease), u);
    return track.from + (track.to - track.from) * k;
}

Color Sample(const ColorTrack& track, float u) { return Mix(track.from, track.to, Eased(CurveOf(track.ease), u)); }

namespace {

EffectItem Board(const char* name, float start, float duration) {
    EffectItem i;
    i.name = name;
    i.kind = ItemKind::Board;
    i.start = start;
    i.duration = duration;
    return i;
}

EffectItem Ring(const char* name, float start, float duration) {
    EffectItem i;
    i.name = name;
    i.kind = ItemKind::Ring;
    i.start = start;
    i.duration = duration;
    i.facing = Facing::Flat;
    return i;
}

// 爆発: 白い閃光・広がる衝撃波・橙の火の玉。
Effect Explosion() {
    Effect e;
    EffectItem flash = Board("閃光", 0, 0.18f);
    flash.size = {0.5f, 4, EffectEase::Out};
    flash.color = {{1, 1, 0.9f, 1}, {1, 0.8f, 0.4f, 0}, EffectEase::Linear};
    flash.shape = BoardShape::Flare;
    EffectItem ball = Board("火の玉", 0, 0.7f);
    ball.size = {0.8f, 2.6f, EffectEase::Out};
    ball.color = {{1, 0.65f, 0.2f, 1}, {0.6f, 0.15f, 0.05f, 0}, EffectEase::In};
    ball.offset = {0, 0.5f, 0};
    EffectItem wave = Ring("衝撃波", 0.05f, 0.6f);
    wave.radius = {0.3f, 4.5f, EffectEase::Out};
    wave.width = {0.8f, 0.1f, EffectEase::Linear};
    wave.color = {{1, 0.85f, 0.6f, 1}, {1, 0.5f, 0.2f, 0}, EffectEase::Linear};
    wave.offset = {0, 0.05f, 0};
    e.items = {flash, ball, wave};
    return e;
}

// 魔法陣: 床に寝かせた輪の線が回りながら広がり、光の柱が立つ。くり返す。
Effect MagicCircle() {
    Effect e;
    e.loop = true;
    EffectItem circle = Board("魔法陣", 0, 2);
    circle.facing = Facing::Flat;
    circle.shape = BoardShape::RingLine;
    circle.size = {2.5f, 3, EffectEase::InOut};
    circle.spin = {0, 180, EffectEase::Linear};
    circle.color = {{0.4f, 0.8f, 1, 0.9f}, {0.4f, 0.8f, 1, 0.9f}, EffectEase::Linear};
    circle.offset = {0, 0.02f, 0};
    EffectItem pillar = Ring("光の柱", 0, 2);
    pillar.radius = {0.9f, 1.1f, EffectEase::InOut};
    pillar.width = {0.15f, 0.15f, EffectEase::Linear};
    pillar.height = {0.2f, 2.5f, EffectEase::Out};
    pillar.color = {{0.5f, 0.85f, 1, 0.8f}, {0.5f, 0.85f, 1, 0}, EffectEase::In};
    e.items = {circle, pillar};
    return e;
}

// 衝撃波: 2 重の輪と、立てた輪。
Effect ShockWave() {
    Effect e;
    EffectItem a = Ring("輪っか", 0, 0.5f);
    a.radius = {0.2f, 3, EffectEase::Out};
    a.offset = {0, 0.05f, 0};
    EffectItem b = Ring("輪っか (後)", 0.12f, 0.5f);
    b.radius = {0.2f, 2.2f, EffectEase::Out};
    b.color = {{0.6f, 0.8f, 1, 1}, {0.6f, 0.8f, 1, 0}, EffectEase::Linear};
    b.offset = {0, 0.05f, 0};
    EffectItem c = Ring("立てた輪っか", 0, 0.4f);
    c.facing = Facing::Object;
    c.radius = {0.1f, 1.6f, EffectEase::Out};
    c.width = {0.4f, 0.05f, EffectEase::Linear};
    c.offset = {0, 1, 0};
    e.items = {a, b, c};
    return e;
}

}  // namespace

Effect NewEffect() {
    Effect e;
    EffectItem glow = Board("光", 0, 1);
    glow.size = {0.5f, 1.5f, EffectEase::Out};
    glow.offset = {0, 0.5f, 0};
    EffectItem wave = Ring("輪っか", 0, 0.8f);
    wave.offset = {0, 0.05f, 0};
    e.items = {glow, wave};
    return e;
}

std::vector<EffectPreset> EffectPresets() {
    return {{"爆発", &Explosion}, {"魔法陣", &MagicCircle}, {"衝撃波", &ShockWave}, {"光と輪 (新しいエフェクト)", &NewEffect}};
}

}  // namespace rm::effects
