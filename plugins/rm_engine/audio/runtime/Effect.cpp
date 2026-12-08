#include "rm_engine/audio/runtime/Effect.h"

#include "rm_engine/audio/runtime/dsp/Delay.h"
#include "rm_engine/audio/runtime/dsp/Dynamics.h"
#include "rm_engine/audio/runtime/dsp/Filters.h"
#include "rm_engine/audio/runtime/dsp/Reverb.h"

namespace rm::audio {

namespace {

using text::TrKey;

// 「足す」メニューの分け方。
constexpr const wchar_t* kTone = TrKey(L"音色");
constexpr const wchar_t* kSpace = TrKey(L"響き");
constexpr const wchar_t* kDynamics = TrKey(L"ダイナミクス");

}  // namespace

// 組み込みの種類の表 (計算は dsp/。id は保存に使うので変えない)。関数の中の static: ほかのファイルの起動時の
// 初期化から呼ばれても出来上がっている。
std::span<const EffectKind> BuiltinEffects() {
    static const EffectKind kBuiltins[] = {
        {"eq", TrKey(L"イコライザー"), kTone, dsp::EqParams(), &dsp::CreateEq},
        {"highpass", TrKey(L"ハイパス (低い音を切る)"), kTone, dsp::HighpassParams(), &dsp::CreateHighpass},
        {"lowpass", TrKey(L"ローパス (高い音を切る)"), kTone, dsp::LowpassParams(), &dsp::CreateLowpass},
        {"reverb", TrKey(L"リバーブ"), kSpace, dsp::ReverbParams(), &dsp::CreateReverb},
        {"delay", TrKey(L"ディレイ (やまびこ)"), kSpace, dsp::DelayParams(), &dsp::CreateDelay},
        {"compressor", TrKey(L"コンプレッサー"), kDynamics, dsp::CompressorParams(), &dsp::CreateCompressor},
        {"limiter", TrKey(L"リミッター"), kDynamics, dsp::LimiterParams(), &dsp::CreateLimiter},
        {"ducking", TrKey(L"ダッキング"), kDynamics, dsp::DuckingParams(), &dsp::CreateDucking},
    };
    return kBuiltins;
}

const EffectKind* FindBuiltinEffect(std::string_view id) {
    for (const EffectKind& k : BuiltinEffects()) {
        if (k.id == id) return &k;
    }
    return nullptr;
}

float EffectInitial(const EffectKind* kind, std::string_view name) {
    if (!kind) return 0.f;
    for (const EffectParam& p : kind->params) {
        if (p.name == name) return p.initial;
    }
    return 0.f;
}

}  // namespace rm::audio
