#include "rm_engine/audio/runtime/Effect.h"

#include "rm_engine/audio/runtime/dsp/Delay.h"
#include "rm_engine/audio/runtime/dsp/Distortion.h"
#include "rm_engine/audio/runtime/dsp/Dynamics.h"
#include "rm_engine/audio/runtime/dsp/Filters.h"
#include "rm_engine/audio/runtime/dsp/Gate.h"
#include "rm_engine/audio/runtime/dsp/Modulation.h"
#include "rm_engine/audio/runtime/dsp/Pitch.h"
#include "rm_engine/audio/runtime/dsp/Reverb.h"
#include "rm_engine/audio/runtime/dsp/Stereo.h"

namespace rm::audio {

namespace {

using text::TrKey;

// 「足す」メニューの分け方。
constexpr const wchar_t* kTone = TrKey(L"音色");
constexpr const wchar_t* kSpace = TrKey(L"響き");
constexpr const wchar_t* kDynamics = TrKey(L"ダイナミクス");
constexpr const wchar_t* kModulation = TrKey(L"揺らす");
constexpr const wchar_t* kDrive = TrKey(L"歪ませる");
constexpr const wchar_t* kStereo = TrKey(L"左右");
constexpr const wchar_t* kPitch = TrKey(L"音の高さ");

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
        // 段階 ④ 色づけ
        {"chorus", TrKey(L"コーラス"), kModulation, dsp::ChorusParams(), &dsp::CreateChorus},
        {"flanger", TrKey(L"フランジャー"), kModulation, dsp::FlangerParams(), &dsp::CreateFlanger},
        {"phaser", TrKey(L"フェイザー"), kModulation, dsp::PhaserParams(), &dsp::CreatePhaser},
        {"tremolo", TrKey(L"トレモロ"), kModulation, dsp::TremoloParams(), &dsp::CreateTremolo},
        {"saturator", TrKey(L"サチュレーター"), kDrive, dsp::SaturatorParams(), &dsp::CreateSaturator},
        {"overdrive", TrKey(L"オーバードライブ"), kDrive, dsp::OverdriveParams(), &dsp::CreateOverdrive},
        {"distortion", TrKey(L"ディストーション"), kDrive, dsp::DistortionParams(), &dsp::CreateDistortion},
        {"bitcrusher", TrKey(L"ビットクラッシャー"), kDrive, dsp::BitcrusherParams(), &dsp::CreateBitcrusher},
        {"pan", TrKey(L"パン"), kStereo, dsp::PanParams(), &dsp::CreatePan},
        {"imager", TrKey(L"ステレオイメージャー (左右の広がり)"), kStereo, dsp::ImagerParams(), &dsp::CreateImager},
        // 段階 ⑤ 強さ
        {"gate", TrKey(L"ノイズゲート"), kDynamics, dsp::GateParams(), &dsp::CreateGate},
        {"expander", TrKey(L"エキスパンダー"), kDynamics, dsp::ExpanderParams(), &dsp::CreateExpander},
        {"deesser", TrKey(L"ディエッサー (歯擦音を抑える)"), kDynamics, dsp::DeesserParams(), &dsp::CreateDeesser},
        {"maximizer", TrKey(L"マキシマイザー"), kDynamics, dsp::MaximizerParams(), &dsp::CreateMaximizer},
        // 段階 ⑥ ピッチ
        {"pitchshift", TrKey(L"ピッチシフター"), kPitch, dsp::PitchShiftParams(), &dsp::CreatePitchShift},
        {"autotune", TrKey(L"オートチューン"), kPitch, dsp::AutotuneParams(), &dsp::CreateAutotune, dsp::kReadCount},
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
