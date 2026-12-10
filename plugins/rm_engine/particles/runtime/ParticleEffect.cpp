#include "rm_engine/particles/runtime/ParticleEffect.h"

#include <format>

namespace rm::particles {

ParticleEffect NewEffect() {
    ParticleEmitter e;
    e.name = "光";
    e.rate = 40;
    auto module = [](const char* id) {
        ParticleModule m;
        m.builtin = id;
        return m;
    };
    e.modules = {module("shape_cone"), module("initial"), module("force"), module("color_over_life"), module("size_over_life")};
    // ゆっくり上る (力の初期値は下へ引く): 代わりに少し上向きにする。
    e.modules[2].values.push_back({"acceleration", 0, 0.5f, 0, 0});
    ParticleEffect effect;
    effect.emitters.push_back(std::move(e));
    return effect;
}

int ParentIndex(const ParticleEffect& effect, size_t child) {
    if (child >= effect.emitters.size()) return -1;
    const std::string& name = effect.emitters[child].parent;
    if (name.empty()) return -1;
    for (size_t i = 0; i < effect.emitters.size(); ++i) {
        if (effect.emitters[i].name == name) return i == child ? -1 : static_cast<int>(i);
    }
    return -1;
}

void RenameEmitter(ParticleEffect& effect, size_t index, const std::string& name) {
    if (index >= effect.emitters.size()) return;
    const std::string old = effect.emitters[index].name;
    if (old == name) return;
    // (同じ名前のエミッターがほかにもあれば、子はそちらを指したままにする。)
    bool shared = false;
    for (size_t i = 0; i < effect.emitters.size(); ++i) shared = shared || (i != index && effect.emitters[i].name == old);
    effect.emitters[index].name = name;
    if (shared || old.empty()) return;
    for (size_t i = 0; i < effect.emitters.size(); ++i) {
        if (i != index && effect.emitters[i].parent == old) effect.emitters[i].parent = name;
    }
}

}  // namespace rm::particles

namespace rm::particles {

std::optional<ParticleEffect> ReadEffect(std::string_view bytes, std::string* error, reflect::Unknowns* unknowns) {
    json::ParseError pe;
    const auto v = json::Parse(bytes, &pe);
    if (!v) {
        if (error) *error = std::format("JSON として読めません ({} 行目: {})", pe.line, pe.message);
        return std::nullopt;
    }
    if (!v->IsObject() || v->Get("kind").AsString() != kEffectKind) {
        if (error) *error = "パーティクルのエフェクトのファイルではありません";
        return std::nullopt;
    }
    EffectFile file;
    reflect::Unknowns u;
    reflect::Load(file, *v, &u);
    if (unknowns) *unknowns = std::move(u);
    return std::move(file.effect);
}

std::string WriteEffect(const ParticleEffect& effect, const reflect::Unknowns* unknowns) {
    EffectFile file;
    file.kind = kEffectKind;
    file.effect = effect;
    return json::Write(reflect::Save(file, unknowns));
}

}  // namespace rm::particles
