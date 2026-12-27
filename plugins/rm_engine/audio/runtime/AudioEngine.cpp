#include "rm_engine/audio/runtime/AudioEngine.h"

#include "platform/Win.h"
#include "rm_engine/audio/runtime/VoiceFilter.h"

#include <mmdeviceapi.h>
#include <mmreg.h>
#include <x3daudio.h>
#include <xapo.h>
#include <xaudio2.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <format>
#include <limits>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>

#pragma comment(lib, "xaudio2.lib")  // XAudio2 2.9 と X3DAudio (xaudio2_9.dll: Windows 10 以降)

using Microsoft::WRL::ComPtr;

namespace rm::audio {

void ApplyImport(SoundSource& sound, const asset::SoundImport& import) {
    sound.assetVolume = import.volume;
    sound.stream = import.stream == asset::SoundStream::Always  ? StreamMode::Always
                   : import.stream == asset::SoundStream::Never ? StreamMode::Never
                                                                : StreamMode::Auto;
    sound.loopStart = import.loopStart;
    sound.loopEnd = import.loopEnd;
}

namespace {

constexpr int kStreamBuffers = 4;   // ストリームの待ち行列に入れた断片 (同時に多くて kStreamBuffers - 1 個)
constexpr double kPieceSeconds = 0.25;

enum class State : uint8_t { Loading, Playing, Done };

struct Voice {
    AudioEngine::VoiceId id = 0;
    SoundSource sound;
    PlayParams p;
    State state = State::Loading;
    bool stopAsked = false;  // 止めてほしい (エンジンのスレッドが壊す)
    bool paused = false;
    bool fadingOut = false;
    double fadeInT = 0, fadeOutT = 0, fadeOutLen = 0;
    // デバイス上
    IXAudio2SourceVoice* src = nullptr;
    IXAudio2Voice* bus = nullptr;
    Format format;
    std::shared_ptr<const Pcm> pcm;  // 丸ごとデコードした音 (共有)
    // ストリーム
    std::unique_ptr<Decoder> dec;
    uint64_t total = 0, pos = 0;
    uint64_t from = 0;  // 鳴り始めた所 (フレーム: PlayParams::startAt)
    LoopPoints loop;
    bool streamEnded = false;
    std::array<std::vector<float>, kStreamBuffers> buffers;
    int nextBuffer = 0;
    // 無音: 「鳴らす」ために残っている時間 (秒。ループ中は無限)
    double silentLeft = 0;
    // 無音の Render: 今の音量 (Apply が決める) と、読んでいる所 (フレーム。ピッチで進む)
    float gain = 0;
    double renderPos = 0;
    // 空間 (段階 ②): こもり (装置: 声の差し込み口 VoiceXapo が、無音: MixVoice が計算する。周波数は Apply が渡す)・
    // 壁 (SetOcclusion)・動き (ドップラー)・Apply が出した今の値 (SpatialOf。ドップラーの倍率はピッチにも使う)
    std::shared_ptr<VoiceFilter> filter = std::make_shared<VoiceFilter>();
    Muffle wall;
    struct Motion {
        Vec3 last{0, 0, 0};
        Vec3 velocity{0, 0, 0};  // 単位 / 秒 (ならした)
        bool known = false;
    } motion;
    AudioEngine::SpatialFacts facts;
    // 立体音響 (段階 ③): 向き付け (空間の声だけ作る。装置: 向きのサブミックスの差し込み口 DirectionXapo が、無音: MixVoice
    // が計算する。向きと HRTF を掛けるかは Apply / SelectHrtf が渡す)・向きのサブミックス (出す先が 2 チャンネルのとき。
    // 作れなければ dirFailed で X3DAudio の行列のまま)・声が今それへ送っているか・選ばれているか (ChooseHrtf)。
    std::shared_ptr<Spatializer> spatializer;
    IXAudio2SubmixVoice* dirVoice = nullptr;
    bool dirFailed = false;
    bool viaDir = false;
    bool hrtfOn = false;
};

// 動き (ドップラー用): 前のフレームとの差 ÷ dt を kVelocitySeconds でならす。とても速い (kTeleportSpeed 超え) 跳びは
// 瞬間移動: そのフレームの速さは 0 (ならした値も捨てる)。dt 0 (鳴り始め): 場所を覚えるだけ。
constexpr float kVelocitySeconds = 0.1f;
constexpr float kTeleportSpeed = 20.f * kSpeedOfSound;

void Track(Voice::Motion& m, Vec3 pos, double dt) {
    if (!m.known) {
        m = {pos, {0, 0, 0}, true};
        return;
    }
    if (!(dt > 0)) return;
    const float inv = static_cast<float>(1.0 / dt);
    const Vec3 raw{(pos.x - m.last.x) * inv, (pos.y - m.last.y) * inv, (pos.z - m.last.z) * inv};
    m.last = pos;
    const float speed = std::sqrt(raw.x * raw.x + raw.y * raw.y + raw.z * raw.z);
    if (!(speed <= kTeleportSpeed)) {  // (NaN も)
        m.velocity = {0, 0, 0};
        return;
    }
    const auto k = static_cast<float>(1.0 - std::exp(-dt / kVelocitySeconds));
    m.velocity = {m.velocity.x + (raw.x - m.velocity.x) * k, m.velocity.y + (raw.y - m.velocity.y) * k, m.velocity.z + (raw.z - m.velocity.z) * k};
}

// X3DAudio は左手系。エンジンの 3D 空間も左手系 (2026-11-20 から): そのまま渡す。
X3DAUDIO_VECTOR Left(Vec3 v) { return {v.x, v.y, v.z}; }

// KSDATAFORMAT_SUBTYPE_IEEE_FLOAT (ksmedia.h を読まずに)。
constexpr GUID kFloatSubtype = {0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};

bool IsFloat32(const WAVEFORMATEX& f) {
    if (f.wBitsPerSample != 32) return false;
    if (f.wFormatTag == WAVE_FORMAT_IEEE_FLOAT) return true;
    return f.wFormatTag == WAVE_FORMAT_EXTENSIBLE && f.cbSize >= sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX) &&
           reinterpret_cast<const WAVEFORMATEXTENSIBLE&>(f).SubFormat == kFloatSubtype;
}

// --- 差し込み口 (XAPO) ---------------------------------------------------------------------------
// XAudio2 の音のスレッドが 1 ブロック (10 ms) ごとに Process を呼ぶ。IXAPO を自分で書く
// (xapobase.lib の CXAPOBase を使わない: 書き出したゲームのリンクに別のライブラリが要らない)。値は IXAPOParameters で
// なく atomic で渡す (エンジンが持っている物なので、XAudio2 を通す必要がない)。
//   BusXapo        バスのサブミックスボイスに 1 つ: MixGraph::Process (効果を順に → 音量 → メーター)
//   VoiceXapo      声 (ソースボイス) に 1 つ: VoiceFilter (こもり)。その音のサンプルレートとチャンネル数で
//   DirectionXapo  向きのサブミックス (空間の声 1 つに 1 つ。出す先が 2 チャンネルのとき) に 1 つ: Spatializer
//                  (立体音響 / 左右に振る)。1 チャンネル → 2 チャンネル (その場でない)
// COM の数え方・登録の中身は XapoCommon。その場で計算する (入りと出は同じ所) 2 つの共通の所 (形の確かめ・無音の印) は
// InPlaceXapo。どれも float 32 ビットだけ。
const XAPO_REGISTRATION_PROPERTIES kBusXapoRegistration = {
    {0x5b3d9c21, 0x7a4e, 0x4f10, {0x9c, 0x2d, 0x61, 0x8e, 0x0b, 0x47, 0xa3, 0x15}},
    L"RM Engine mixer bus",
    L"RM Engine",
    1,
    0,
    XAPO_FLAG_CHANNELS_MUST_MATCH | XAPO_FLAG_FRAMERATE_MUST_MATCH | XAPO_FLAG_BITSPERSAMPLE_MUST_MATCH | XAPO_FLAG_BUFFERCOUNT_MUST_MATCH |
        XAPO_FLAG_INPLACE_SUPPORTED | XAPO_FLAG_INPLACE_REQUIRED,
    1,
    1,
    1,
    1};
const XAPO_REGISTRATION_PROPERTIES kVoiceXapoRegistration = {
    {0x2c71e0a4, 0x93b5, 0x4d6e, {0xa1, 0x58, 0x3f, 0x0d, 0x6c, 0x92, 0xe4, 0x7b}},
    L"RM Engine voice muffle",
    L"RM Engine",
    1,
    0,
    XAPO_FLAG_CHANNELS_MUST_MATCH | XAPO_FLAG_FRAMERATE_MUST_MATCH | XAPO_FLAG_BITSPERSAMPLE_MUST_MATCH | XAPO_FLAG_BUFFERCOUNT_MUST_MATCH |
        XAPO_FLAG_INPLACE_SUPPORTED | XAPO_FLAG_INPLACE_REQUIRED,
    1,
    1,
    1,
    1};
// 向き: チャンネル数が変わる (1 → 2) ので CHANNELS_MUST_MATCH と INPLACE は無し。
const XAPO_REGISTRATION_PROPERTIES kDirectionXapoRegistration = {
    {0x8e14b6d2, 0x5f03, 0x4a97, {0xb2, 0x6c, 0x0d, 0x39, 0xe5, 0x71, 0xa8, 0x4f}},
    L"RM Engine voice direction",
    L"RM Engine",
    1,
    0,
    XAPO_FLAG_FRAMERATE_MUST_MATCH | XAPO_FLAG_BITSPERSAMPLE_MUST_MATCH | XAPO_FLAG_BUFFERCOUNT_MUST_MATCH,
    1,
    1,
    1,
    1};

// 形を勧める (断ったときに XAudio2 へ返す): float 32 ビット・`channels`・`rate`。
WAVEFORMATEX* FloatFormat(UINT32 channels, UINT32 rate) {
    auto* f = static_cast<WAVEFORMATEX*>(XAPOAlloc(sizeof(WAVEFORMATEX)));
    if (f) {
        *f = {};
        f->wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
        f->nChannels = static_cast<WORD>(channels);
        f->nSamplesPerSec = rate;
        f->wBitsPerSample = 32;
        f->nBlockAlign = static_cast<WORD>(f->nChannels * 4);
        f->nAvgBytesPerSec = f->nSamplesPerSec * f->nBlockAlign;
    }
    return f;
}

// どの差し込み口にも共通: COM の数え方・登録の中身・何もしない所。
class XapoCommon : public IXAPO {
public:
    explicit XapoCommon(const XAPO_REGISTRATION_PROPERTIES& registration) : registration_(registration) {}

    STDMETHOD(QueryInterface)(REFIID riid, void** out) override {
        if (!out) return E_POINTER;
        if (riid == __uuidof(IXAPO) || riid == __uuidof(IUnknown)) {
            *out = static_cast<IXAPO*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHOD_(ULONG, AddRef)() override { return ++refs_; }
    STDMETHOD_(ULONG, Release)() override {
        const ULONG n = --refs_;
        if (n == 0) delete this;
        return n;
    }

    STDMETHOD(GetRegistrationProperties)(XAPO_REGISTRATION_PROPERTIES** out) override {
        if (!out) return E_POINTER;
        auto* p = static_cast<XAPO_REGISTRATION_PROPERTIES*>(XAPOAlloc(sizeof(XAPO_REGISTRATION_PROPERTIES)));
        if (!p) return E_OUTOFMEMORY;
        *p = registration_;
        *out = p;
        return S_OK;
    }
    STDMETHOD(Initialize)(const void* data, UINT32 bytes) override {
        (void)data, (void)bytes;
        return S_OK;
    }
    STDMETHOD_(void, Reset)() override {}
    STDMETHOD_(void, UnlockForProcess)() override {}
    STDMETHOD_(UINT32, CalcInputFrames)(UINT32 frames) override { return frames; }
    STDMETHOD_(UINT32, CalcOutputFrames)(UINT32 frames) override { return frames; }

protected:
    virtual ~XapoCommon() = default;

private:
    const XAPO_REGISTRATION_PROPERTIES& registration_;
    std::atomic<ULONG> refs_{1};
};

class InPlaceXapo : public XapoCommon {
public:
    using XapoCommon::XapoCommon;

    STDMETHOD(IsInputFormatSupported)(const WAVEFORMATEX* outputFormat, const WAVEFORMATEX* requested, WAVEFORMATEX** supported) override {
        return Supported(outputFormat, requested, supported);
    }
    STDMETHOD(IsOutputFormatSupported)(const WAVEFORMATEX* inputFormat, const WAVEFORMATEX* requested, WAVEFORMATEX** supported) override {
        return Supported(inputFormat, requested, supported);
    }
    STDMETHOD(LockForProcess)(UINT32 inCount, const XAPO_LOCKFORPROCESS_PARAMETERS* in, UINT32 outCount, const XAPO_LOCKFORPROCESS_PARAMETERS* out) override {
        if (inCount != 1 || outCount != 1 || !in || !out || !in[0].pFormat || !IsFloat32(*in[0].pFormat)) return E_INVALIDARG;
        channels_ = in[0].pFormat->nChannels;
        rate_ = in[0].pFormat->nSamplesPerSec;
        Locked();
        return S_OK;
    }
    STDMETHOD_(void, Process)(UINT32 inCount, const XAPO_PROCESS_BUFFER_PARAMETERS* in, UINT32 outCount, XAPO_PROCESS_BUFFER_PARAMETERS* out, BOOL enabled) override {
        if (inCount != 1 || outCount != 1 || !in || !out) return;
        auto* samples = static_cast<float*>(in[0].pBuffer);  // (その場で: 入りと出は同じ所)
        const UINT32 frames = in[0].ValidFrameCount;
        // 無音の印のブロックは中身が決まっていない: 0 にしてから通す (リバーブ・こもりの尾、メーターが下がる)。
        if (in[0].BufferFlags == XAPO_BUFFER_SILENT && samples) std::memset(samples, 0, static_cast<size_t>(frames) * channels_ * sizeof(float));
        if (enabled && samples) Run(samples, frames);
        out[0].BufferFlags = XAPO_BUFFER_VALID;
        out[0].ValidFrameCount = frames;
    }

protected:
    // LockForProcess の後 (channels_・rate_ が決まった。音のスレッドが Process を始める前)。
    virtual void Locked() {}
    // 1 ブロックをその場で (`samples` は frames × channels_)。
    virtual void Run(float* samples, UINT32 frames) = 0;

    UINT32 channels_ = 0, rate_ = 0;

private:
    // 32 ビット float で、もう片方とチャンネルとサンプルレートが同じもの。違えばその形を勧める。
    static HRESULT Supported(const WAVEFORMATEX* other, const WAVEFORMATEX* requested, WAVEFORMATEX** supported) {
        if (!requested) return E_POINTER;
        const bool ok = IsFloat32(*requested) && (!other || (other->nChannels == requested->nChannels && other->nSamplesPerSec == requested->nSamplesPerSec));
        if (ok) {
            if (supported) *supported = nullptr;
            return S_OK;
        }
        if (supported) *supported = FloatFormat(other ? other->nChannels : requested->nChannels, other ? other->nSamplesPerSec : requested->nSamplesPerSec);
        return XAPO_E_FORMAT_UNSUPPORTED;
    }
};

// 木 (MixGraph) は shared_ptr で持つ: 木を作り直しても、XAudio2 がこの差し込み口を手放すまで古い木は残る。
class BusXapo final : public InPlaceXapo {
public:
    BusXapo(std::shared_ptr<MixGraph> graph, int bus) : InPlaceXapo(kBusXapoRegistration), graph_(std::move(graph)), bus_(bus) {}

private:
    void Run(float* samples, UINT32 frames) override {
        if (channels_ == static_cast<UINT32>(graph_->Channels())) graph_->Process(bus_, samples, static_cast<int>(frames));
    }

    std::shared_ptr<MixGraph> graph_;
    int bus_ = 0;
};

// こもりは声 (Voice::filter) と分け持つ: 周波数はゲームのスレッドが atomic で書き、計算はここ (音のスレッド) だけ。
class VoiceXapo final : public InPlaceXapo {
public:
    explicit VoiceXapo(std::shared_ptr<VoiceFilter> filter) : InPlaceXapo(kVoiceXapoRegistration), filter_(std::move(filter)) {}

private:
    void Locked() override { filter_->Prepare(static_cast<int>(rate_), static_cast<int>(channels_)); }
    void Run(float* samples, UINT32 frames) override { filter_->Process(samples, static_cast<int>(frames)); }

    std::shared_ptr<VoiceFilter> filter_;
};

// 向きのサブミックスの差し込み口: 1 チャンネル (声をチャンネルの平均にした物) → 2 チャンネル (Spatializer)。出す先の
// レートで、ピッチ (ドップラー) を変えた後に計算する。Spatializer は声 (Voice::spatializer) と分け持つ: 向きと HRTF を
// 掛けるかはゲームのスレッドが SetTarget (atomic) で書き、計算はここ (音のスレッド) だけ。Prepare (メモリを取る) は
// LockForProcess (サブミックスを作るとき、作る側のスレッド) で、そのレートの HRIR (エンジンのスレッドが前もって作った物) を渡す。
// 入りが無音の印のまま応答の尾の長さを過ぎたら、計算せずに無音の印を出す (止まっている声のサブミックスが計算しない)。
class DirectionXapo final : public XapoCommon {
public:
    DirectionXapo(std::shared_ptr<Spatializer> spatializer, std::shared_ptr<const HrirSet> set)
        : XapoCommon(kDirectionXapoRegistration), spatializer_(std::move(spatializer)), set_(std::move(set)) {}

    STDMETHOD(IsInputFormatSupported)(const WAVEFORMATEX* outputFormat, const WAVEFORMATEX* requested, WAVEFORMATEX** supported) override {
        return Supported(1, outputFormat, requested, supported);
    }
    STDMETHOD(IsOutputFormatSupported)(const WAVEFORMATEX* inputFormat, const WAVEFORMATEX* requested, WAVEFORMATEX** supported) override {
        return Supported(2, inputFormat, requested, supported);
    }
    STDMETHOD(LockForProcess)(UINT32 inCount, const XAPO_LOCKFORPROCESS_PARAMETERS* in, UINT32 outCount, const XAPO_LOCKFORPROCESS_PARAMETERS* out) override {
        if (inCount != 1 || outCount != 1 || !in || !out || !in[0].pFormat || !out[0].pFormat) return E_INVALIDARG;
        const WAVEFORMATEX& fi = *in[0].pFormat;
        const WAVEFORMATEX& fo = *out[0].pFormat;
        if (!IsFloat32(fi) || !IsFloat32(fo) || fi.nChannels != 1 || fo.nChannels != 2 || fi.nSamplesPerSec != fo.nSamplesPerSec) return E_INVALIDARG;
        const auto rate = static_cast<int>(fi.nSamplesPerSec);
        spatializer_->Prepare(set_ && set_->sampleRate == rate ? set_ : nullptr, rate);
        zeros_.assign(std::max<UINT32>(in[0].MaxFrameCount, 1), 0.f);
        // 尾: 応答の長さ + 遅れの最大 + 塊 1 つ (Spatializer の中に残る前の音が全部出きるまで)。
        tail_ = static_cast<UINT32>((set_ ? set_->length + static_cast<int>(std::ceil(set_->maxDelay)) : 1) + Spatializer::kChunk);
        quiet_ = 0;
        return S_OK;
    }
    STDMETHOD_(void, Process)(UINT32 inCount, const XAPO_PROCESS_BUFFER_PARAMETERS* in, UINT32 outCount, XAPO_PROCESS_BUFFER_PARAMETERS* out, BOOL enabled) override {
        (void)enabled;  // (いつも使う: 切るときはサブミックスを通さない)
        if (inCount != 1 || outCount != 1 || !in || !out || !out[0].pBuffer) return;
        const UINT32 frames = std::min<UINT32>(in[0].ValidFrameCount, static_cast<UINT32>(zeros_.size()));
        auto* stereo = static_cast<float*>(out[0].pBuffer);
        const bool silentIn = in[0].BufferFlags == XAPO_BUFFER_SILENT || !in[0].pBuffer;
        quiet_ = silentIn ? quiet_ + frames : 0;
        out[0].ValidFrameCount = frames;
        if (quiet_ > tail_) {
            std::memset(stereo, 0, static_cast<size_t>(frames) * 2 * sizeof(float));
            out[0].BufferFlags = XAPO_BUFFER_SILENT;
            return;
        }
        // 無音の印のブロックは中身が決まっていない: 0 を通す (応答の尾が出きる)。
        const float* mono = silentIn ? zeros_.data() : static_cast<const float*>(in[0].pBuffer);
        spatializer_->Process(mono, static_cast<int>(frames), stereo);
        out[0].BufferFlags = XAPO_BUFFER_VALID;
    }

private:
    // float 32 ビットで、`channels` チャンネル、もう片方とサンプルレートが同じもの。違えばその形を勧める。
    static HRESULT Supported(UINT32 channels, const WAVEFORMATEX* other, const WAVEFORMATEX* requested, WAVEFORMATEX** supported) {
        if (!requested) return E_POINTER;
        const bool ok = IsFloat32(*requested) && requested->nChannels == channels && (!other || other->nSamplesPerSec == requested->nSamplesPerSec);
        if (ok) {
            if (supported) *supported = nullptr;
            return S_OK;
        }
        if (supported) *supported = FloatFormat(channels, other ? other->nSamplesPerSec : requested->nSamplesPerSec);
        return XAPO_E_FORMAT_UNSUPPORTED;
    }

    std::shared_ptr<Spatializer> spatializer_;
    std::shared_ptr<const HrirSet> set_;
    std::vector<float> zeros_;  // 無音の印のブロックの代わりに通す 0 (MaxFrameCount)
    UINT32 tail_ = 0, quiet_ = 0;
};

// 声 → 向きのサブミックスの大きさ: 声のチャンネルの平均 × kDirectionDownmix。
// 確かめた (2026-12-09): 前の X3DAudio の 2 チャンネルの行列は 直線で振る (左 + 右 = 1。真ん中 0.5 / 0.5・真横 1 / 0。
// ステレオの音もチャンネルの平均を振る)。新しい道 (PanOf: 等しい力) は真横で同じ 1 / 0、真ん中は 0.707 / 0.707
// (前の道は真ん中で力が半分 = 3 dB 下がっていた。新しい道はどの向きでも力が同じ)。HRTF は全方向の平均の力が PanOf と
// 同じ 1 (Hrtf.h)。真横で前と同じ大きさになるので、1 のまま (平均だけ) にする。
constexpr float kDirectionDownmix = 1.f;

// Windows の既定の出す先 (MMDevice の eRender・eConsole) がヘッドホン (ヘッドセット) か。PKEY_AudioEndpoint_FormFactor は
// functiondiscoverykeys_devpkey.h と同じ値を自分で持つ (INITGUID や別のライブラリ無しで使えるように)。COM を始めたスレッドで。
constexpr PROPERTYKEY kFormFactorKey = {{0x1da5d803, 0xd492, 0x4edd, {0x8c, 0x23, 0xe0, 0xc0, 0xff, 0xee, 0x7f, 0x0e}}, 0};

bool DefaultOutputIsHeadphones() {
    ComPtr<IMMDeviceEnumerator> devices;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&devices)))) return false;
    ComPtr<IMMDevice> device;
    if (FAILED(devices->GetDefaultAudioEndpoint(eRender, eConsole, &device))) return false;
    ComPtr<IPropertyStore> props;
    if (FAILED(device->OpenPropertyStore(STGM_READ, &props))) return false;
    PROPVARIANT value;
    PropVariantInit(&value);
    bool yes = false;
    if (SUCCEEDED(props->GetValue(kFormFactorKey, &value)) && value.vt == VT_UI4) yes = value.ulVal == Headphones || value.ulVal == Headset;
    PropVariantClear(&value);
    return yes;
}
constexpr auto kAskHeadphonesEvery = std::chrono::seconds(2);

}  // namespace

struct AudioEngine::Impl {
    bool silent = true;      // 装置が無い (まだ開いていない間も)。m の下で読み書きする
    bool wantDevice = false;  // 装置を開く (AudioEngine(silent = false))
    PlayerVolumes players;  // 遊ぶ人の音量 (SetVolumes。木を作るときにも掛ける)
    // 立体音響 (段階 ③。SetHrtf)。headphones は装置を開いたときと kAskHeadphonesEvery ごとに Windows に尋ねる (エンジンの
    // スレッド)。hrir は声を計算するレート (装置: outRate、無音: kRenderRate) の KEMAR (エンジンのスレッドが始めに作る)。
    // hrtfVoices は SelectHrtf が選んだ数 (Hrtf())。hrtfCandidates / hrtfList / hrtfChosen は SelectHrtf の置き場。
    HrtfMode hrtfMode = HrtfMode::Auto;
    int hrtfMax = 32;
    bool headphones = false;
    std::shared_ptr<const HrirSet> hrir;
    int hrtfVoices = 0;
    std::vector<HrtfCandidate> hrtfCandidates;
    std::vector<Voice*> hrtfList;
    std::unique_ptr<bool[]> hrtfChosen;
    size_t hrtfChosenSize = 0;
    ComPtr<IXAudio2> xa;
    IXAudio2MasteringVoice* master = nullptr;
    UINT32 outChannels = 2, outRate = 48000;
    X3DAUDIO_HANDLE x3d{};
    // ミキサー (SetMixer。RepairMixer 済み)・効果の種類の探し方・それから作った木と、バスごとのサブミックス
    // (木と同じ番号。装置のあるときだけ)。
    Mixer mixer = DefaultMixer();
    EffectLookup lookup;
    std::shared_ptr<MixGraph> graph;
    std::vector<IXAudio2SubmixVoice*> busVoices;

    mutable std::mutex m;
    std::condition_variable_any cv;
    std::unordered_map<VoiceId, std::shared_ptr<Voice>> voices;
    std::deque<std::shared_ptr<Voice>> loads;
    // 丸ごとデコードした音をキーごとに持つ: エンジンが生きている間は残す (鳴らし直す効果音は読み直さない)。
    // kKeepBytes まで - 超えたら古いものから手放す (それを鳴らしているボイスは自分の分を持ち続ける)。
    static constexpr size_t kKeepBytes = 256u << 20;
    std::unordered_map<std::string, std::shared_ptr<const Pcm>> decoded;
    std::deque<std::string> decodedOrder;
    size_t decodedBytes = 0;
    std::vector<std::string> messages;
    std::unordered_set<std::string> told;
    VoiceId nextId = 1;
    bool pausedAll = false;
    Vec3 listenerPos{0, 0, 0}, listenerFront{0, 0, 1}, listenerUp{0, 1, 0};
    Voice::Motion listenerMotion;  // 聞く人の動き (ドップラー。Update が進める)
    std::vector<float> voiceScratch;  // 無音の Render: 声 1 つの 1 ブロック (こもりを通してからバスへ足す)
    std::vector<float> stereoScratch;  // 無音の Render: 空間の声を向き付けした物 (2 チャンネル)
    std::jthread thread;

    void Tell(const std::string& key, std::string text) {
        if (told.insert(key).second) messages.push_back(std::move(text));
    }

    // --- エンジンのスレッド ------------------------------------------------------------------------
    void Run(std::stop_token stop) {
        const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);  // (Media Foundation・MMDevice)
        if (wantDevice) OpenDevice();
        PrepareHrir();
        AskHeadphones();
        auto nextAsk = std::chrono::steady_clock::now() + kAskHeadphonesEvery;
        while (!stop.stop_requested()) {
            if (const auto now = std::chrono::steady_clock::now(); now >= nextAsk) {
                nextAsk = now + kAskHeadphonesEvery;
                AskHeadphones();
            }
            std::shared_ptr<Voice> job;
            {
                std::unique_lock lock(m);
                cv.wait_for(lock, stop, std::chrono::milliseconds(20), [&] { return !loads.empty(); });
                if (stop.stop_requested()) break;
                if (!loads.empty()) {
                    job = std::move(loads.front());
                    loads.pop_front();
                }
            }
            if (job) Load(job);
            Feed();
        }
        CloseDevice();
        if (SUCCEEDED(co)) CoUninitialize();
    }

    // 音を出す装置を開く。30 ms ほどかかるので、作った側 (Play を始める UI) を待たせずにこのスレッドの始めで
    // (2026-12-03)。開くまでに頼まれた音は loads で待ち、開いた後に載る。装置はこのスレッドで開いて閉じる。
    void OpenDevice() {
        ComPtr<IXAudio2> made;
        IXAudio2MasteringVoice* madeMaster = nullptr;
        UINT32 channels = 2, rate = 48000;
        X3DAUDIO_HANDLE handle{};
        bool ok = false;
        if (SUCCEEDED(XAudio2Create(&made, 0, XAUDIO2_DEFAULT_PROCESSOR)) && SUCCEEDED(made->CreateMasteringVoice(&madeMaster))) {
            XAUDIO2_VOICE_DETAILS details{};
            madeMaster->GetVoiceDetails(&details);
            channels = details.InputChannels;
            rate = details.InputSampleRate;
            DWORD mask = 0;
            madeMaster->GetChannelMask(&mask);
            ok = SUCCEEDED(X3DAudioInitialize(mask, X3DAUDIO_SPEED_OF_SOUND, handle));
        }
        std::lock_guard lock(m);
        xa = std::move(made);
        master = madeMaster;
        outChannels = channels;
        outRate = rate;
        std::memcpy(x3d, handle, sizeof x3d);
        silent = !ok;
        // バスの木を装置の形 (サンプルレート・チャンネル) で作り直す (無音の木は捨てる)。作れない: 無音にする。
        if (ok && !BuildGraph()) silent = true;
        if (silent) {
            if (master) master->DestroyVoice();
            master = nullptr;
            xa.Reset();
            BuildGraph();
            messages.push_back("音を出す装置が見つからないので、音は鳴りません (ゲームはそのまま動きます。XAudio2 を使えません)");
        } else if (GetEnvironmentVariableW(L"RM_BENCH_MUTE", nullptr, 0) > 0) {
            // 計測と検査 (tools/bench_play.ps1・tools/check_export.ps1・RMTests) の間は鳴らさない: 混ぜる仕事はそのまま (重さは同じ)、装置へ出す音量だけ 0
            // (使う人が PC で作業している間に、計測のゲームの音が鳴らないように。2026-12-20)。
            master->SetVolume(0.f);
            messages.push_back("計測・検査の間なので音を出しません (RM_BENCH_MUTE)");
        }
    }

    // 声を計算するレートの KEMAR を作る (初めてのレートは窓付きの sinc で直すので時間がかかる: ロックの外で。音のスレッドが
    // 始まる前 = 声を載せる前に)。
    void PrepareHrir() {
        int rate = AudioEngine::kRenderRate;
        {
            std::lock_guard lock(m);
            if (!silent) rate = static_cast<int>(outRate);
        }
        std::shared_ptr<const HrirSet> set = KemarHrirSetAt(rate);
        std::lock_guard lock(m);
        hrir = std::move(set);
    }

    // Windows に、既定の出す先がヘッドホンかを尋ねる (装置を使っているときだけ。尋ねるのはロックの外)。
    void AskHeadphones() {
        {
            std::lock_guard lock(m);
            if (silent) return;
        }
        const bool yes = DefaultOutputIsHeadphones();
        std::lock_guard lock(m);
        headphones = yes;
    }

    // 全部の声と装置を閉じる (このスレッドの終わりに)。
    void CloseDevice() {
        std::lock_guard lock(m);
        for (auto& [id, v] : voices) Destroy(*v);
        voices.clear();
        if (graph) DestroyBusVoices(busVoices, *graph);
        busVoices.clear();
        if (master) master->DestroyVoice();
        master = nullptr;
        xa.Reset();
        silent = true;
    }

    // --- バスの木 (m の下で) ----------------------------------------------------------------------
    // `mixer` から木を作り、装置があればバスごとのサブミックス (差し込み口つき) も作る。鳴っている声は新しいバスへ
    // つなぎ替え、古いサブミックスを壊す。サブミックスを作れない: false (前の木のまま)。
    bool BuildGraph() {
        std::vector<std::string> unknown;
        const int rate = silent ? AudioEngine::kRenderRate : static_cast<int>(outRate);
        const int channels = silent ? AudioEngine::kRenderChannels : static_cast<int>(outChannels);
        auto g = std::make_shared<MixGraph>(mixer, lookup, rate, channels, &unknown);
        g->Update(mixer, players);
        for (const std::string& kind : unknown) {
            Tell("fx|" + kind, std::format("ミキサーの効果「{}」を知らないので、飛ばします (音はそのまま通ります。その効果を足すプラグインが無いのかもしれません)", kind));
        }
        std::vector<IXAudio2SubmixVoice*> made;
        if (!silent) {
            made.assign(static_cast<size_t>(g->Count()), nullptr);
            const std::span<const int> order = g->Order();
            for (auto it = order.rbegin(); it != order.rend(); ++it) {  // 浅いバスから (親のサブミックスが先にある)
                const int b = *it;
                const int parent = g->Parent(b);
                auto* xapo = new BusXapo(g, b);
                XAUDIO2_EFFECT_DESCRIPTOR fx{xapo, TRUE, outChannels};
                XAUDIO2_EFFECT_CHAIN chain{1, &fx};
                XAUDIO2_SEND_DESCRIPTOR send{0, parent < 0 ? static_cast<IXAudio2Voice*>(master) : made[static_cast<size_t>(parent)]};
                const XAUDIO2_VOICE_SENDS sends{1, &send};
                // 処理の段: 深いほど小さい (先に計算される。サブミックスは自分より大きい段のものにしか送れない)。
                // 0 は声ごとの向きのサブミックス (どのバスより先)。
                const auto stage = static_cast<UINT32>(g->MaxDepth() - g->Depth(b) + 1);
                const HRESULT hr = xa->CreateSubmixVoice(&made[static_cast<size_t>(b)], outChannels, outRate, 0, stage, &sends, &chain);
                xapo->Release();  // (XAudio2 が持つ)
                if (FAILED(hr)) {
                    made[static_cast<size_t>(b)] = nullptr;
                    DestroyBusVoices(made, *g);
                    Tell("mixer|voice", std::format("ミキサーのバスを作れません (XAudio2 0x{:08X})。前のバスのまま鳴らします", static_cast<uint32_t>(hr)));
                    return false;
                }
            }
        }
        std::vector<IXAudio2SubmixVoice*> oldVoices = std::exchange(busVoices, std::move(made));
        const std::shared_ptr<MixGraph> oldGraph = std::exchange(graph, std::move(g));
        for (auto& [id, v] : voices) {
            if (v->src) Route(*v);
        }
        if (oldGraph) DestroyBusVoices(oldVoices, *oldGraph);
        return true;
    }

    // サブミックスを深い方から壊す (親を先に壊すと、子がまだ送っているので断られる)。
    static void DestroyBusVoices(std::vector<IXAudio2SubmixVoice*>& list, const MixGraph& g) {
        for (const int b : g.Order()) {
            const auto i = static_cast<size_t>(b);
            if (i < list.size() && list[i]) list[i]->DestroyVoice();
            if (i < list.size()) list[i] = nullptr;
        }
        for (IXAudio2SubmixVoice*& v : list) {  // (木に無い番号: 念のため)
            if (v) v->DestroyVoice();
            v = nullptr;
        }
    }

    // 声の行き先のバスの番号 (mixerBus。空: BGM / 効果音。無い: 全体 = 0)。
    int BusIndex(const PlayParams& p) const {
        const std::string_view id = !p.mixerBus.empty() ? std::string_view(p.mixerBus) : p.bus == Bus::Music ? kMusicBusId : kEffectsBusId;
        const int b = graph ? graph->Find(id) : -1;
        return b < 0 ? 0 : b;
    }
    IXAudio2Voice* BusVoice(const PlayParams& p) const {
        const auto b = static_cast<size_t>(BusIndex(p));
        return b < busVoices.size() && busVoices[b] ? static_cast<IXAudio2Voice*>(busVoices[b]) : static_cast<IXAudio2Voice*>(master);
    }
    // 声を今の木のバスへつなぎ直す (木を作り直したとき・空間かどうかが変わったとき)。向きのサブミックスがあれば、それを
    // バスへ。声は 空間なら向きのサブミックスへ (チャンネルの平均)、でなければバスへ。出す行列 (X3DAudio) は次の Apply が
    // 掛け直す。
    void Route(Voice& v) {
        IXAudio2Voice* bus = BusVoice(v.p);
        const auto sendTo = [](IXAudio2Voice* from, IXAudio2Voice* to) {
            XAUDIO2_SEND_DESCRIPTOR send{0, to};
            const XAUDIO2_VOICE_SENDS sends{1, &send};
            if (SUCCEEDED(from->SetOutputVoices(&sends))) return true;
            from->SetOutputVoices(nullptr);  // (マスタリングボイスへ直に: 古いバスを壊せるように)
            return false;
        };
        if (v.dirVoice) sendTo(v.dirVoice, bus);
        const bool viaDir = v.dirVoice && v.p.spatial;
        if (sendTo(v.src, viaDir ? static_cast<IXAudio2Voice*>(v.dirVoice) : bus)) {
            v.bus = bus;
            v.viaDir = viaDir;
        } else {
            v.bus = master;
            v.viaDir = false;
        }
        if (v.viaDir) SetDownmix(v);
    }
    // 声 → 向きのサブミックス (1 チャンネル) の行列: チャンネルの平均 × kDirectionDownmix。
    static void SetDownmix(Voice& v) {
        const UINT32 channels = std::max<UINT32>(v.format.channels, 1);
        std::vector<float> mix(channels, kDirectionDownmix / static_cast<float>(channels));
        v.src->SetOutputMatrix(v.dirVoice, channels, 1, mix.data());
    }

    // 空間の声の向き付け (Spatializer) を用意する。無音: ここで kRenderRate に (装置: 向きのサブミックスの LockForProcess が)。
    void EnsureSpatializer(Voice& v) {
        if (v.spatializer || !v.p.spatial) return;
        v.spatializer = std::make_shared<Spatializer>();
        if (silent) v.spatializer->Prepare(hrir && hrir->sampleRate == AudioEngine::kRenderRate ? hrir : nullptr, AudioEngine::kRenderRate);
    }

    // 声の向きのサブミックス (1 チャンネル・出す先のレート・処理の段 0・差し込み口 DirectionXapo → 2 チャンネル) を作り、
    // バスへ送る。出す先が 2 チャンネルの空間の声だけ。作れない: dirFailed (X3DAudio の行列のまま鳴らす)。
    void MakeDirection(Voice& v) {
        if (v.dirVoice || v.dirFailed || silent || outChannels != 2 || !v.p.spatial || !xa) return;
        EnsureSpatializer(v);
        auto* xapo = new DirectionXapo(v.spatializer, hrir);
        XAUDIO2_EFFECT_DESCRIPTOR fx{xapo, TRUE, 2};
        XAUDIO2_EFFECT_CHAIN chain{1, &fx};
        XAUDIO2_SEND_DESCRIPTOR send{0, BusVoice(v.p)};
        const XAUDIO2_VOICE_SENDS sends{1, &send};
        const HRESULT hr = xa->CreateSubmixVoice(&v.dirVoice, 1, outRate, 0, 0, &sends, &chain);
        xapo->Release();  // (XAudio2 が持つ)
        if (FAILED(hr)) {
            v.dirVoice = nullptr;
            v.dirFailed = true;
            Tell("voice|direction", std::format("立体音響 (声の向きのサブミックス) を作れません (XAudio2 0x{:08X})。今までの左右の振り分けで鳴らします", static_cast<uint32_t>(hr)));
        }
    }

    void ApplyVolumes() {  // (m の下で)
        if (graph) graph->Update(mixer, players);
    }

    // 無音の Render: 声 1 つを、そのバスの置き場へ `n` フレーム足す (線形補間でピッチ (ドップラーを掛けた物) と
    // サンプルレートを合わせる)。バスへ足す前に、装置のときの差し込み口と同じこもり (VoiceFilter) に通す。空間の声は
    // 装置のときと同じに、チャンネルの平均 (× kDirectionDownmix) → こもり (1 チャンネル) → 向き付け (Spatializer) → 2 チャンネル。
    void MixVoice(Voice& v, MixGraph& g, size_t n) {
        if (v.state != State::Playing || v.stopAsked || !v.pcm || v.paused || pausedAll || v.total == 0 || v.format.channels == 0) return;
        const std::vector<float>& src = v.pcm->samples;
        const size_t srcCh = v.format.channels;
        const auto ch = static_cast<size_t>(g.Channels());
        const bool spatialize = v.p.spatial && v.spatializer && ch == 2;
        const size_t readCh = spatialize ? 1 : ch;  // 読んだ音のチャンネル数 (空間の声: 平均の 1 つ)
        const float average = kDirectionDownmix / static_cast<float>(srcCh);
        const double step = static_cast<double>(ClampPitch(v.p.pitch * v.facts.doppler)) * v.format.sampleRate / g.SampleRate();
        const bool loop = v.p.loop && v.loop.end > v.loop.start;
        const uint64_t end = loop ? v.loop.end : v.total;
        voiceScratch.assign(n * readCh, 0.f);  // (大きさが足りれば確保しない)
        float* tmp = voiceScratch.data();
        const auto at = [&](uint64_t i0, uint64_t i1, float t, size_t c) {
            const float a = src[static_cast<size_t>(i0) * srcCh + c];
            const float b = src[static_cast<size_t>(i1) * srcCh + c];
            return a + (b - a) * t;
        };
        for (size_t f = 0; f < n; ++f) {
            double pos = v.renderPos;
            if (pos >= static_cast<double>(end)) {
                if (!loop) break;
                pos = static_cast<double>(v.loop.start) + std::fmod(pos - static_cast<double>(v.loop.start), static_cast<double>(v.loop.end - v.loop.start));
            }
            const auto i0 = static_cast<uint64_t>(pos);
            const auto t = static_cast<float>(pos - static_cast<double>(i0));
            uint64_t i1 = i0 + 1;
            if (i1 >= end) i1 = loop ? v.loop.start : i0;
            if (spatialize) {
                float sum = 0;
                for (size_t c = 0; c < srcCh; ++c) sum += at(i0, i1, t, c);
                tmp[f] = sum * average;
            } else {
                for (size_t c = 0; c < ch; ++c) tmp[f * ch + c] = at(i0, i1, t, std::min(c, srcCh - 1));
            }
            v.renderPos = pos + step;
        }
        v.filter->Prepare(g.SampleRate(), static_cast<int>(readCh));
        v.filter->Process(tmp, static_cast<int>(n));
        if (spatialize) {
            stereoScratch.assign(n * 2, 0.f);
            v.spatializer->Process(tmp, static_cast<int>(n), stereoScratch.data());
            tmp = stereoScratch.data();
        }
        const std::span<float> buf = g.Scratch(BusIndex(v.p), n);
        for (size_t i = 0; i < n * ch; ++i) buf[i] += tmp[i] * v.gain;
    }

    // 音を読み (ロックの外: 時間がかかるかもしれない)、そのあとデバイスに載せる。
    void Load(const std::shared_ptr<Voice>& v) {
        {
            std::lock_guard lock(m);
            if (v->stopAsked) {
                voices.erase(v->id);
                return;
            }
        }
        const SoundBudget budget;
        std::string error;
        std::unique_ptr<Decoder> dec = OpenDecoder(v->sound.bytes, budget, &error);
        std::shared_ptr<const Pcm> pcm;
        bool stream = false;
        if (dec) {
            const double seconds = dec->format.sampleRate ? static_cast<double>(dec->frames) / dec->format.sampleRate : 0;
            stream = v->sound.stream == StreamMode::Always || dec->frames == 0 ||
                     (v->sound.stream == StreamMode::Auto && seconds > kStreamLongerThan) || seconds > budget.maxWholeSeconds;
            if (!stream) {
                {
                    std::lock_guard lock(m);
                    if (const auto it = decoded.find(v->sound.key); !v->sound.key.empty() && it != decoded.end()) pcm = it->second;
                }
                if (!pcm) {
                    auto whole = DecodeWhole(*dec, budget, &error);
                    if (whole) {
                        pcm = std::make_shared<const Pcm>(std::move(*whole));
                    } else {
                        stream = true;  // (結局長すぎた: ストリームにする)
                        dec = OpenDecoder(v->sound.bytes, budget, &error);
                    }
                }
            }
        }
        std::lock_guard lock(m);
        if (v->stopAsked || (!dec && !pcm)) {
            if (!dec && !pcm) Tell(v->sound.key + "|read", std::format("音「{}」を鳴らせません: {}", v->sound.name, error));
            voices.erase(v->id);
            return;
        }
        if (pcm && !v->sound.key.empty() && !decoded.contains(v->sound.key)) {
            decoded[v->sound.key] = pcm;
            decodedOrder.push_back(v->sound.key);
            decodedBytes += pcm->samples.size() * sizeof(float);
            while (decodedBytes > kKeepBytes && decodedOrder.size() > 1) {
                const auto old = decoded.find(decodedOrder.front());
                if (old != decoded.end()) {
                    decodedBytes -= old->second->samples.size() * sizeof(float);
                    decoded.erase(old);
                }
                decodedOrder.pop_front();
            }
        }
        v->format = pcm ? pcm->format : dec->format;
        v->total = pcm ? pcm->Frames() : dec->frames;
        v->loop = LoopFrames(v->sound.loopStart, v->sound.loopEnd, v->format.sampleRate, v->total);
        v->pcm = std::move(pcm);
        if (stream) v->dec = std::move(dec);
        v->from = v->p.startAt > 0 ? static_cast<uint64_t>(v->p.startAt * v->format.sampleRate) : 0;
        if (v->p.loop && v->from >= v->loop.end) v->from = v->loop.start;
        if (v->from >= v->total || (v->dec && v->from > 0 && !v->dec->Seek(v->from))) v->from = 0;
        v->pos = v->from;
        v->renderPos = static_cast<double>(v->from);
        v->silentLeft = v->p.loop ? std::numeric_limits<double>::infinity()
                                  : (v->format.sampleRate ? static_cast<double>(v->total - v->from) / v->format.sampleRate / ClampPitch(v->p.pitch) : 0);
        EnsureSpatializer(*v);
        if (!silent && !MakeSourceVoice(*v)) {
            voices.erase(v->id);
            return;
        }
        v->state = State::Playing;
        Apply(*v, 0);
        SelectHrtf();  // (鳴り始めから: 選ばれたら HRTF で始まる)
        if (v->src && !v->paused && !pausedAll) v->src->Start(0);
    }

    bool MakeSourceVoice(Voice& v) {
        WAVEFORMATEXTENSIBLE wf{};
        wf.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
        wf.Format.nChannels = v.format.channels;
        wf.Format.nSamplesPerSec = v.format.sampleRate;
        wf.Format.wBitsPerSample = 32;
        wf.Format.nBlockAlign = static_cast<WORD>(v.format.channels * 4);
        wf.Format.nAvgBytesPerSec = v.format.sampleRate * wf.Format.nBlockAlign;
        wf.Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
        wf.Samples.wValidBitsPerSample = 32;
        wf.dwChannelMask = v.format.channels == 1 ? SPEAKER_FRONT_CENTER : v.format.channels == 2 ? (SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT) : 0;
        wf.SubFormat = kFloatSubtype;
        // 空間の声 (出す先が 2 チャンネル): 向きのサブミックスを先に作り、声はそれへ送る (行列は Route が掛ける)。
        MakeDirection(v);
        v.bus = BusVoice(v.p);
        v.viaDir = v.dirVoice && v.p.spatial;
        XAUDIO2_SEND_DESCRIPTOR send{0, v.viaDir ? static_cast<IXAudio2Voice*>(v.dirVoice) : v.bus};
        const XAUDIO2_VOICE_SENDS sends{1, &send};
        // kMaxPitch までのピッチ用に作る (既定の MaxFrequencyRatio は 2 で、それ以上は断られる)。
        // 差し込み口 = こもり (VoiceXapo。その音のサンプルレートとチャンネル数で、ピッチを変える前に計算される)。
        auto* xapo = new VoiceXapo(v.filter);
        XAUDIO2_EFFECT_DESCRIPTOR fx{xapo, TRUE, v.format.channels};
        const XAUDIO2_EFFECT_CHAIN chain{1, &fx};
        HRESULT hr = xa->CreateSourceVoice(&v.src, &wf.Format, 0, kMaxPitch, nullptr, &sends, &chain);
        xapo->Release();  // (XAudio2 が持つ)
        if (FAILED(hr)) {  // 差し込み口を断られた: こもり無しで鳴らす (音が出ないよりよい)
            v.src = nullptr;
            const HRESULT refused = hr;
            hr = xa->CreateSourceVoice(&v.src, &wf.Format, 0, kMaxPitch, nullptr, &sends, nullptr);
            if (SUCCEEDED(hr)) Tell("voice|fx", std::format("声のこもり (差し込み口) を作れません (XAudio2 0x{:08X})。こもり無しで鳴らします", static_cast<uint32_t>(refused)));
        }
        if (FAILED(hr)) {
            v.src = nullptr;
            DestroyDirection(v);
            Tell(v.sound.key + "|voice", std::format("音「{}」の声を作れません ({} Hz・{} チャンネル)", v.sound.name, v.format.sampleRate, v.format.channels));
            return false;
        }
        if (v.viaDir) SetDownmix(v);
        if (v.pcm) {
            XAUDIO2_BUFFER b{};
            b.AudioBytes = static_cast<UINT32>(v.pcm->samples.size() * sizeof(float));
            b.pAudioData = reinterpret_cast<const BYTE*>(v.pcm->samples.data());
            b.Flags = XAUDIO2_END_OF_STREAM;
            b.PlayBegin = static_cast<UINT32>(v.from);
            if (v.p.loop) {
                b.LoopBegin = static_cast<UINT32>(v.loop.start);
                b.LoopLength = static_cast<UINT32>(v.loop.end - v.loop.start);
                b.LoopCount = XAUDIO2_LOOP_INFINITE;
                if (b.LoopBegin == 0 && v.loop.end >= v.total) b.LoopLength = 0;  // (全体)
            }
            v.src->SubmitSourceBuffer(&b);
        } else {
            FeedStream(v);
        }
        return true;
    }

    // ストリームは kStreamBuffers - 1 個先まで入れておく (ロックの下で)。
    void FeedStream(Voice& v) {
        if (!v.src || !v.dec) return;
        XAUDIO2_VOICE_STATE st{};
        v.src->GetState(&st, XAUDIO2_VOICE_NOSAMPLESPLAYED);
        const size_t want = std::max<size_t>(1, static_cast<size_t>(v.format.sampleRate * kPieceSeconds));
        int guard = 0;
        while (st.BuffersQueued < kStreamBuffers - 1 && !v.streamEnded && guard++ < kStreamBuffers) {
            const Piece piece = v.total ? NextPiece(v.pos, v.total, want, v.p.loop, v.loop) : Piece{v.pos, want, false};
            if (piece.from != v.pos && !v.dec->Seek(piece.from)) {
                v.streamEnded = true;
                break;
            }
            std::vector<float>& buf = v.buffers[static_cast<size_t>(v.nextBuffer)];
            buf.resize(piece.frames * v.format.channels);
            const size_t got = piece.frames ? v.dec->Read(buf.data(), piece.frames) : 0;
            v.pos = piece.from + got;
            if (got == 0) {
                // 本当の終わり (長さが間違っていた、または不明): もう一周するか、終わる。
                if (v.p.loop && v.pos != v.loop.start && v.dec->Seek(v.loop.start)) {
                    v.pos = v.loop.start;
                    continue;
                }
                v.streamEnded = true;
                break;
            }
            XAUDIO2_BUFFER b{};
            b.AudioBytes = static_cast<UINT32>(got * v.format.channels * sizeof(float));
            b.pAudioData = reinterpret_cast<const BYTE*>(buf.data());
            const bool last = piece.ends && got == piece.frames;
            if (last) {
                b.Flags = XAUDIO2_END_OF_STREAM;
                v.streamEnded = true;
            }
            v.src->SubmitSourceBuffer(&b);
            v.nextBuffer = (v.nextBuffer + 1) % kStreamBuffers;
            ++st.BuffersQueued;
        }
    }

    void Destroy(Voice& v) {
        if (v.src) {
            v.src->Stop(0);
            v.src->FlushSourceBuffers();
            v.src->DestroyVoice();  // (デバイスがバッファを手放すまで待つ)
            v.src = nullptr;
        }
        DestroyDirection(v);  // (声の後: 声がまだ送っている間は壊せない)
        v.state = State::Done;
    }
    void DestroyDirection(Voice& v) {
        if (v.dirVoice) v.dirVoice->DestroyVoice();
        v.dirVoice = nullptr;
        v.viaDir = false;
    }

    // ストリームに送り込む。終わった、または止められたボイスを消す (エンジンのスレッド)。
    void Feed() {
        std::lock_guard lock(m);
        for (auto it = voices.begin(); it != voices.end();) {
            Voice& v = *it->second;
            if (v.state != State::Playing) {
                ++it;
                continue;
            }
            bool done = v.stopAsked;
            if (!done && v.src) {
                if (v.dec) FeedStream(v);
                XAUDIO2_VOICE_STATE st{};
                v.src->GetState(&st, XAUDIO2_VOICE_NOSAMPLESPLAYED);
                done = st.BuffersQueued == 0 && (v.pcm || v.streamEnded);
            }
            if (done) {
                Destroy(v);
                it = voices.erase(it);
            } else {
                ++it;
            }
        }
    }

    // --- ゲームのスレッド -------------------------------------------------------------------------
    // 音量・ピッチ・聞こえてくる方向・こもり (ロックの下で)。
    //   音量 = 頼まれた値 × フェード × 距離 (RolloffGain) × 壁 (SetOcclusion)
    //   こもり = 空気 (AirCutoffHz) と壁の周波数の小さい方 → 声の VoiceFilter (atomic)
    //   ピッチ = 頼まれた値 × ドップラー (DopplerRatio。声と聞く人の動きから)
    // 空間でない声: 距離・空気・ドップラーは無し (壁だけは呼ばれれば掛かる)。
    void Apply(Voice& v, double dt) {
        Track(v.motion, v.p.position, dt);
        const bool running = !v.paused && !pausedAll;
        float g = Gain(1, 1, v.sound.assetVolume, v.p.volume);
        if (v.p.fadeIn > 0) {
            if (running) v.fadeInT += dt;
            g *= FadeGain(v.fadeInT, v.p.fadeIn, true);
        }
        if (v.fadingOut) {
            if (running) v.fadeOutT += dt;
            g *= FadeGain(v.fadeOutT, v.fadeOutLen, false);
            if (v.fadeOutT >= v.fadeOutLen) {
                v.stopAsked = true;
                if (v.src) v.src->Stop(0);
            }
        }
        AudioEngine::SpatialFacts& f = v.facts;
        f = {};
        f.wall = v.wall;
        float air = kOpenHz;
        if (v.p.spatial) {
            const float d = std::sqrt((v.p.position.x - listenerPos.x) * (v.p.position.x - listenerPos.x) +
                                      (v.p.position.y - listenerPos.y) * (v.p.position.y - listenerPos.y) +
                                      (v.p.position.z - listenerPos.z) * (v.p.position.z - listenerPos.z));
            f.distanceGain = RolloffGain(v.p.rolloff, d, v.p.minDistance, v.p.maxDistance, v.p.curve);
            air = AirCutoffHz(d, v.p.maxDistance, v.p.airAbsorption);
            if (v.p.doppler > 0) f.doppler = DopplerRatio(v.p.position, v.motion.velocity, listenerPos, listenerMotion.velocity, v.p.doppler);
        }
        f.cutoffHz = std::min(air, v.wall.cutoffHz);
        v.filter->SetCutoff(f.cutoffHz);
        g *= f.distanceGain * v.wall.gain;
        v.gain = g;
        // 向き (段階 ③): 聞く人から見た向きと、前に選ばれたか (今のフレームの選び直しは SelectHrtf)。
        if (v.p.spatial) {
            EnsureSpatializer(v);
            f.direction = DirectionOf(listenerPos, listenerFront, listenerUp, v.p.position);
            f.hrtf = v.hrtfOn ? 1.f : 0.f;
            v.spatializer->SetTarget(f.direction, v.hrtfOn);
        } else {
            v.hrtfOn = false;
        }
        if (silent) {
            if (running && v.state == State::Playing) v.silentLeft -= dt;
            if (v.silentLeft <= 0 && v.state == State::Playing) v.stopAsked = true;  // (終わった: Update が片づける)
            return;
        }
        if (!v.src) return;
        v.src->SetVolume(g);
        v.src->SetFrequencyRatio(ClampPitch(v.p.pitch * f.doppler));
        // 空間かどうかが変わった (SetDistanceModel): 向きのサブミックスを作る / 通す・通さないをつなぎ直す。
        if (v.p.spatial) MakeDirection(v);
        if (v.viaDir != (v.dirVoice && v.p.spatial)) Route(v);
        if (v.p.spatial && !v.viaDir) {
            // 出す先が 3 チャンネル以上 (または向きのサブミックスを作れなかった): 聞こえてくる方向 (左 / 右 ...) は
            // X3DAudio の行列。その距離カーブは平らにしてある
            // (距離による音の大きさは上の RolloffGain: どこでも同じ。テスト済み)。ドップラーも X3DAudio を使わない。
            static const X3DAUDIO_DISTANCE_CURVE_POINT kFlat[2] = {{0.f, 1.f}, {1.f, 1.f}};
            static const X3DAUDIO_DISTANCE_CURVE kFlatCurve{const_cast<X3DAUDIO_DISTANCE_CURVE_POINT*>(kFlat), 2};
            X3DAUDIO_LISTENER l{};
            l.OrientFront = Left(listenerFront);
            l.OrientTop = Left(listenerUp);
            l.Position = Left(listenerPos);
            std::vector<float> azimuths(v.format.channels, 0.f);
            X3DAUDIO_EMITTER e{};
            e.ChannelCount = v.format.channels;
            e.pChannelAzimuths = azimuths.data();
            e.CurveDistanceScaler = 1.f;
            e.OrientFront = {0, 0, 1};
            e.OrientTop = {0, 1, 0};
            e.Position = Left(v.p.position);
            e.pVolumeCurve = const_cast<X3DAUDIO_DISTANCE_CURVE*>(&kFlatCurve);
            std::vector<float> matrix(static_cast<size_t>(v.format.channels) * outChannels);
            X3DAUDIO_DSP_SETTINGS dsp{};
            dsp.SrcChannelCount = v.format.channels;
            dsp.DstChannelCount = outChannels;
            dsp.pMatrixCoefficients = matrix.data();
            X3DAudioCalculate(x3d, &l, &e, X3DAUDIO_CALCULATE_MATRIX, &dsp);
            v.src->SetOutputMatrix(v.bus, v.format.channels, outChannels, matrix.data());
        }
    }

    // 立体音響を掛ける声を選ぶ (Apply の後。ロックの下で)。候補 = 鳴っている空間の声で hrtf の物。大きさ = Apply が出した
    // 音量 (頼まれた値 × フェード × 距離 × 壁)。上限は SetHrtf。掛けない (HrtfWanted が false) なら全部左右に振る。
    // 選んだ結果を SpatialFacts::hrtf と Spatializer::SetTarget へ、数を hrtfVoices へ。
    void SelectHrtf() {
        const int channels = silent ? AudioEngine::kRenderChannels : static_cast<int>(outChannels);
        const bool wanted = HrtfWanted(hrtfMode, headphones, channels);
        hrtfCandidates.clear();
        hrtfList.clear();
        for (auto& [id, pv] : voices) {
            Voice& v = *pv;
            const bool candidate = wanted && v.p.spatial && v.p.hrtf && v.state == State::Playing && !v.stopAsked;
            if (candidate) {
                hrtfList.push_back(&v);
                hrtfCandidates.push_back({v.gain, v.hrtfOn});
            }
            v.hrtfOn = false;
        }
        if (hrtfChosenSize < hrtfList.size()) {
            hrtfChosenSize = std::max<size_t>(hrtfList.size(), 2 * hrtfChosenSize);
            hrtfChosen = std::make_unique<bool[]>(hrtfChosenSize);
        }
        const std::span<bool> chosen(hrtfChosen.get(), hrtfList.size());
        ChooseHrtf(hrtfCandidates, hrtfMax, chosen);
        hrtfVoices = 0;
        for (size_t i = 0; i < hrtfList.size(); ++i) {
            if (!chosen[i]) continue;
            hrtfList[i]->hrtfOn = true;
            ++hrtfVoices;
        }
        for (auto& [id, pv] : voices) {
            Voice& v = *pv;
            if (!v.p.spatial) continue;
            v.facts.hrtf = v.hrtfOn ? 1.f : 0.f;
            if (v.spatializer) v.spatializer->SetTarget(v.facts.direction, v.hrtfOn);
        }
    }
};

AudioEngine::AudioEngine(bool silent) : impl_(std::make_unique<Impl>()) {
    Impl& s = *impl_;
    s.silent = true;
    s.wantDevice = !silent;  // (装置はエンジンのスレッドが開く: OpenDevice)
    s.BuildGraph();          // (無音の木: 装置を開いたら、その形で作り直す)
    s.thread = std::jthread([&s](std::stop_token stop) { s.Run(stop); });
}

AudioEngine::~AudioEngine() {
    Impl& s = *impl_;
    s.thread.request_stop();
    s.cv.notify_all();
    if (s.thread.joinable()) s.thread.join();  // (スレッドが全部の声と装置を閉じる: CloseDevice)
}

bool AudioEngine::HasDevice() const {
    std::lock_guard lock(impl_->m);
    return !impl_->silent;
}

AudioEngine::VoiceId AudioEngine::Play(const SoundSource& sound, const PlayParams& params) {
    Impl& s = *impl_;
    auto v = std::make_shared<Voice>();
    v->sound = sound;
    v->p = params;
    v->p.pitch = ClampPitch(params.pitch);
    v->paused = params.paused;
    {
        std::lock_guard lock(s.m);
        v->id = s.nextId++;
        s.voices[v->id] = v;
        s.loads.push_back(v);
    }
    s.cv.notify_all();
    return v->id;
}

void AudioEngine::Stop(VoiceId id, double fadeOut) {
    Impl& s = *impl_;
    std::lock_guard lock(s.m);
    const auto it = s.voices.find(id);
    if (it == s.voices.end()) return;
    Voice& v = *it->second;
    if (fadeOut > 0 && !v.paused && !s.pausedAll) {  // (まだ読み込み中のものは、鳴り始めてからフェードする)
        if (!v.fadingOut) {
            v.fadingOut = true;
            v.fadeOutT = 0;
            v.fadeOutLen = fadeOut;
        }
        return;
    }
    v.stopAsked = true;
    if (v.src) v.src->Stop(0);  // (すぐ無音にする。エンジンのスレッドが壊す)
}

void AudioEngine::SetPaused(VoiceId id, bool paused) {
    Impl& s = *impl_;
    std::lock_guard lock(s.m);
    const auto it = s.voices.find(id);
    if (it == s.voices.end()) return;
    Voice& v = *it->second;
    v.paused = paused;
    if (v.src && !s.pausedAll && !v.stopAsked) {
        if (paused) {
            v.src->Stop(0);  // 位置を保つ (XAudio2 の Stop は一時停止)
        } else {
            v.src->Start(0);
        }
    }
}

void AudioEngine::SetVolume(VoiceId id, float volume) {
    std::lock_guard lock(impl_->m);
    if (const auto it = impl_->voices.find(id); it != impl_->voices.end()) it->second->p.volume = volume;
}

void AudioEngine::SetPitch(VoiceId id, float pitch) {
    std::lock_guard lock(impl_->m);
    if (const auto it = impl_->voices.find(id); it != impl_->voices.end()) it->second->p.pitch = ClampPitch(pitch);
}

void AudioEngine::SetPosition(VoiceId id, Vec3 position) {
    std::lock_guard lock(impl_->m);
    if (const auto it = impl_->voices.find(id); it != impl_->voices.end()) it->second->p.position = position;
}

bool AudioEngine::IsPlaying(VoiceId id) const {
    std::lock_guard lock(impl_->m);
    const auto it = impl_->voices.find(id);
    return it != impl_->voices.end() && !it->second->stopAsked && it->second->state != State::Done;
}

// (次の Apply = 次の Update で掛かる)
void AudioEngine::SetDistanceModel(VoiceId id, const PlayParams& params) {
    std::lock_guard lock(impl_->m);
    if (const auto it = impl_->voices.find(id); it != impl_->voices.end()) {
        PlayParams& p = it->second->p;
        p.spatial = params.spatial;
        p.minDistance = params.minDistance;
        p.maxDistance = params.maxDistance;
        p.rolloff = params.rolloff;
        p.curve = params.curve;
        p.airAbsorption = params.airAbsorption;
        p.doppler = params.doppler;
        p.hrtf = params.hrtf;
    }
}

void AudioEngine::SetOcclusion(VoiceId id, Muffle muffle) {
    std::lock_guard lock(impl_->m);
    if (const auto it = impl_->voices.find(id); it != impl_->voices.end()) {
        Muffle& w = it->second->wall;  // (次の Apply で掛かる)
        w.gain = std::isfinite(muffle.gain) ? std::clamp(muffle.gain, 0.f, 1.f) : 1.f;
        w.cutoffHz = std::isfinite(muffle.cutoffHz) ? std::max(muffle.cutoffHz, 10.f) : kOpenHz;
    }
}

AudioEngine::SpatialFacts AudioEngine::SpatialOf(VoiceId id) const {
    std::lock_guard lock(impl_->m);
    const auto it = impl_->voices.find(id);
    return it == impl_->voices.end() ? SpatialFacts{} : it->second->facts;
}

void AudioEngine::SetHrtf(HrtfMode mode, int maxVoices) {
    std::lock_guard lock(impl_->m);
    impl_->hrtfMode = mode;
    impl_->hrtfMax = std::clamp(maxVoices, 1, 128);
}

AudioEngine::HrtfStatus AudioEngine::Hrtf() const {
    const Impl& s = *impl_;
    std::lock_guard lock(s.m);
    HrtfStatus st;
    st.mode = s.hrtfMode;
    st.maxVoices = s.hrtfMax;
    st.headphones = s.headphones;
    st.outChannels = s.silent ? kRenderChannels : static_cast<int>(s.outChannels);
    st.active = HrtfWanted(s.hrtfMode, s.headphones, st.outChannels);
    st.voices = s.hrtfVoices;  // (SelectHrtf が選んだ数: SpatialOf().hrtf が 1 の声の数と同じ)
    return st;
}

void AudioEngine::SetListener(Vec3 position, Vec3 forward, Vec3 up) {
    std::lock_guard lock(impl_->m);
    impl_->listenerPos = position;
    impl_->listenerFront = forward;
    impl_->listenerUp = up;
}

void AudioEngine::SetVolumes(float master, float music, float effects) {
    Impl& s = *impl_;
    std::lock_guard lock(s.m);
    const PlayerVolumes now{master, music, effects};
    if (now == s.players) return;  // (毎フレーム呼ばれる)
    s.players = now;
    s.ApplyVolumes();
}

void AudioEngine::SetMixer(const Mixer& mixer) {
    Impl& s = *impl_;
    Mixer fixed = mixer;
    RepairMixer(fixed);
    std::lock_guard lock(s.m);
    s.mixer = std::move(fixed);
    if (s.graph && s.graph->Shape() == MixGraph::ShapeOf(s.mixer)) {
        s.graph->Update(s.mixer, s.players);  // 値だけ: 作り直さない (効果の尾も残る)
    } else {
        s.BuildGraph();
    }
}

void AudioEngine::SetEffectLookup(EffectLookup lookup) {
    Impl& s = *impl_;
    std::lock_guard lock(s.m);
    s.lookup = std::move(lookup);
    s.BuildGraph();
}

std::vector<BusMeter> AudioEngine::Meters() const {
    std::lock_guard lock(impl_->m);
    return impl_->graph ? impl_->graph->Meters() : std::vector<BusMeter>{};
}

BusMeter AudioEngine::Meter(std::string_view busId) const {
    std::lock_guard lock(impl_->m);
    const MixGraph* g = impl_->graph.get();
    const int b = g ? g->Find(busId) : -1;
    return b < 0 ? BusMeter{std::string(busId)} : BusMeter{std::string(busId), g->Peak(b), g->Rms(b)};
}

int AudioEngine::EffectReadout(std::string_view busId, int slot, std::span<float> out) const {
    std::lock_guard lock(impl_->m);
    const MixGraph* g = impl_->graph.get();
    return g ? g->Readout(g->Find(busId), slot, out) : 0;
}

std::string AudioEngine::BusOf(VoiceId id) const {
    std::lock_guard lock(impl_->m);
    const auto it = impl_->voices.find(id);
    return it == impl_->voices.end() || !impl_->graph ? std::string() : impl_->graph->Id(impl_->BusIndex(it->second->p));
}

float AudioEngine::PitchOf(VoiceId id) const {
    std::lock_guard lock(impl_->m);
    const auto it = impl_->voices.find(id);
    return it == impl_->voices.end() ? 0.f : it->second->p.pitch;
}

size_t AudioEngine::Render(size_t frames, float* out) {
    Impl& s = *impl_;
    std::lock_guard lock(s.m);
    if (!s.silent || !s.graph) return 0;
    MixGraph& g = *s.graph;
    constexpr size_t kBlock = 480;  // (XAudio2 の 1 ブロック = 10 ms と同じ)
    const auto ch = static_cast<size_t>(g.Channels());
    for (size_t done = 0; done < frames;) {
        const size_t n = std::min(kBlock, frames - done);
        for (int b = 0; b < g.Count(); ++b) {
            const std::span<float> buf = g.Scratch(b, n);
            std::fill(buf.begin(), buf.end(), 0.f);
        }
        for (auto& [id, v] : s.voices) s.MixVoice(*v, g, n);
        for (const int b : g.Order()) {  // 深いバスから: 子を計算して親へ足す
            const std::span<float> buf = g.Scratch(b, n);
            g.Process(b, buf.data(), static_cast<int>(n));
            if (const int parent = g.Parent(b); parent >= 0) {
                const std::span<float> to = g.Scratch(parent, n);
                for (size_t i = 0; i < buf.size(); ++i) to[i] += buf[i];
            } else if (out) {
                std::copy(buf.begin(), buf.end(), out + done * ch);
            }
        }
        done += n;
    }
    return frames;
}

void AudioEngine::PauseAll(bool paused) {
    Impl& s = *impl_;
    std::lock_guard lock(s.m);
    if (s.pausedAll == paused) return;
    s.pausedAll = paused;
    for (auto& [id, v] : s.voices) {
        if (!v->src || v->paused || v->stopAsked) continue;
        if (paused) {
            v->src->Stop(0);
        } else {
            v->src->Start(0);
        }
    }
}

void AudioEngine::StopAll() {
    Impl& s = *impl_;
    std::lock_guard lock(s.m);
    for (auto& [id, v] : s.voices) {
        v->stopAsked = true;
        if (v->src) v->src->Stop(0);
    }
}

double AudioEngine::PositionOf(VoiceId id) const {
    std::lock_guard lock(impl_->m);
    const auto it = impl_->voices.find(id);
    if (it == impl_->voices.end()) return -1;
    const Voice& v = *it->second;
    if (v.state != State::Playing || v.format.sampleRate == 0) return -1;
    double frame = 0;
    if (v.src) {
        XAUDIO2_VOICE_STATE st{};
        v.src->GetState(&st);
        frame = static_cast<double>(v.from + st.SamplesPlayed);
    } else if (v.p.loop) {
        frame = v.renderPos;
    } else {  // (無音: 残りの時間から)
        frame = static_cast<double>(v.total) - v.silentLeft * v.format.sampleRate * ClampPitch(v.p.pitch);
    }
    const auto start = static_cast<double>(v.loop.start), end = static_cast<double>(v.loop.end);
    if (v.p.loop && end > start && frame >= end) frame = start + std::fmod(frame - start, end - start);
    if (v.total > 0) frame = std::min(frame, static_cast<double>(v.total));
    return std::max(frame, 0.0) / v.format.sampleRate;
}

size_t AudioEngine::Voices() const {
    std::lock_guard lock(impl_->m);
    return static_cast<size_t>(std::count_if(impl_->voices.begin(), impl_->voices.end(), [](const auto& kv) { return !kv.second->stopAsked; }));
}

void AudioEngine::Update(double dt) {
    Impl& s = *impl_;
    std::lock_guard lock(s.m);
    Track(s.listenerMotion, s.listenerPos, dt);  // (声より先: ドップラーが今のフレームの速さを使う)
    for (auto it = s.voices.begin(); it != s.voices.end();) {
        Voice& v = *it->second;
        if (v.state == State::Playing && !v.stopAsked) s.Apply(v, dt);
        // 終わった (または止められた) 無音のボイスはここで消す: デバイスに手放すものは何もない。
        if (s.silent && v.state == State::Playing && v.stopAsked) {
            it = s.voices.erase(it);
        } else {
            ++it;
        }
    }
    s.SelectHrtf();
}

std::vector<std::string> AudioEngine::TakeMessages() {
    std::lock_guard lock(impl_->m);
    return std::exchange(impl_->messages, {});
}

}  // namespace rm::audio
