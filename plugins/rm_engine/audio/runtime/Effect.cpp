#include "rm_engine/audio/runtime/Effect.h"

namespace rm::audio {

// 組み込みの種類の表 (段階 ① の計算は dsp/ に足す)。
std::span<const EffectKind> BuiltinEffects() { return {}; }

const EffectKind* FindBuiltinEffect(std::string_view id) {
    for (const EffectKind& k : BuiltinEffects()) {
        if (k.id == id) return &k;
    }
    return nullptr;
}

}  // namespace rm::audio
