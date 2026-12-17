#include "rm_engine/particles/runtime/ParticlePlayer.h"

#include "rm_engine/particles/runtime/BuiltinModules.h"

#include <d3dcompiler.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <cmath>
#include <format>
#include <map>
#include <mutex>
#include <utility>

#pragma comment(lib, "d3dcompiler.lib")

namespace rm::particles {

using Microsoft::WRL::ComPtr;

uint32_t AdvanceClock(EmitterClock& c, const ParticleEmitter& e, float dt) {
    if (c.finished) return 0;
    const float duration = std::max(e.duration, 0.01f);
    const float rate = std::max(e.rate, 0.f);
    double out = 0;
    if (!c.burstDone) {
        out += std::max(e.burst, 0);
        c.burstDone = true;
    }
    float left = std::max(dt, 0.f);
    // (長い dt は何ラウンドかに分けて進める; 各ラウンドの頭でバーストを出す。)
    for (int rounds = 0; left > 0 && rounds < 1000; ++rounds) {
        // (0 を下回らせない: 長さを、もう再生した時間より短くした時 - ラウンドは今終わる。)
        const float span = std::max(0.f, std::min(left, duration - c.age));
        c.owed += rate * span;
        c.age += span;
        left -= span;
        if (c.age < duration) break;
        if (!e.loop) {
            c.finished = true;
            break;
        }
        c.age = 0;
        out += std::max(e.burst, 0);
    }
    const float whole = std::floor(c.owed);
    c.owed -= whole;
    out += whole;
    const double cap = static_cast<double>(std::max(e.capacity, 1));
    return static_cast<uint32_t>(std::min(out, cap));
}

uint32_t EmitterBirths(EmitterClock& c, const ParticleEmitter& e, float dt, bool emitting, uint32_t extra) {
    const uint64_t own = emitting ? AdvanceClock(c, e, dt) : 0;
    return static_cast<uint32_t>(std::min<uint64_t>(own + extra, static_cast<uint64_t>(std::max(e.capacity, 1))));
}

float ForgetDeadAfter(std::span<const ModuleInput> modules) {
    constexpr float kAtLeast = 30;  // (寿命のわからないモジュールの粒も、これだけたてば消えている)
    float longest = 0;
    for (const ModuleInput& m : modules) {
        const ModuleParam* life = m.source ? FindParam(*m.source, "life") : nullptr;
        if (!life || life->type != ParamType::Float2) continue;
        float y = life->value[1];
        for (const ParticleValue& v : m.values) {
            if (v.name == "life") y = v.y;
        }
        if (std::isfinite(y)) longest = std::max(longest, y);
    }
    return std::max(kAtLeast, longest + 1);
}

std::shared_ptr<const ModuleSource> BuiltinLookup(const ParticleModule& m, std::string& file) {
    if (m.builtin.empty()) return nullptr;
    file = m.builtin;
    const ModuleSource* src = FindBuiltin(m.builtin);
    // (組み込みのものはプログラムが動いている間ずっとある: 何も所有しないポインター)
    return src ? std::shared_ptr<const ModuleSource>(std::shared_ptr<const ModuleSource>(), src) : nullptr;
}

bool CanRunParticles(ID3D11Device* device) { return device && device->GetFeatureLevel() >= D3D_FEATURE_LEVEL_11_0; }

namespace {
std::atomic<int64_t> g_countUntil{0};  // steady_clock のミリ秒
int64_t NowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
}  // namespace

void CountAliveFor(double seconds) { g_countUntil = NowMs() + static_cast<int64_t>(seconds * 1000.0); }
bool CountingAlive() { return NowMs() < g_countUntil.load(); }

namespace {

// 1 つのテキストを 1 つのデバイスで使うシェーダー (同じモジュールを持つプレイヤー全員で共有)。
struct Programs {
    ComPtr<ID3D11ComputeShader> spawn, update, eventSpawn, eventHead;
    ComPtr<ID3D11VertexShader> vs, trailVs;
    ComPtr<ID3D11PixelShader> ps, trailPs;
    std::string error;  // コンパイラーの言葉 (出ると、上のものは何も作らない)
};

// どのエミッターも描く時に使うステート。デバイスごとに 1 つ。
struct States {
    ComPtr<ID3D11BlendState> add, alpha;
    ComPtr<ID3D11RasterizerState> raster;
    ComPtr<ID3D11SamplerState> sampler;  // 絵用: なめらか、端はクランプ
};

bool Compile(const std::string& hlsl, const char* entry, const char* target, ComPtr<ID3DBlob>& code, std::string& error) {
    ComPtr<ID3DBlob> errors;
    const HRESULT hr = D3DCompile(hlsl.data(), hlsl.size(), "particles", nullptr, nullptr, entry, target,
                                  D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errors);
    if (SUCCEEDED(hr)) return true;
    error = errors ? std::string(static_cast<const char*>(errors->GetBufferPointer()), errors->GetBufferSize())
                   : std::format("シェーダーを作れません (0x{:08X})", static_cast<uint32_t>(hr));
    while (!error.empty() && (error.back() == '\n' || error.back() == '\r' || error.back() == '\0')) error.pop_back();
    return false;
}

std::shared_ptr<const Programs> ProgramsFor(ID3D11Device* device, const std::string& hlsl) {
    static std::mutex mutex;
    static std::map<std::pair<ID3D11Device*, std::string>, std::weak_ptr<const Programs>> made;
    std::lock_guard lock(mutex);
    auto& slot = made[{device, hlsl}];
    if (auto p = slot.lock()) return p;
    auto p = std::make_shared<Programs>();
    ComPtr<ID3DBlob> spawn, update, eventSpawn, eventHead, vs, ps, trailVs, trailPs;
    if (Compile(hlsl, "SpawnMain", "cs_5_0", spawn, p->error) && Compile(hlsl, "UpdateMain", "cs_5_0", update, p->error) &&
        Compile(hlsl, "EventSpawnMain", "cs_5_0", eventSpawn, p->error) && Compile(hlsl, "EventHeadMain", "cs_5_0", eventHead, p->error) &&
        Compile(hlsl, "ParticleVS", "vs_5_0", vs, p->error) && Compile(hlsl, "ParticlePS", "ps_5_0", ps, p->error) &&
        Compile(hlsl, "TrailVS", "vs_5_0", trailVs, p->error) && Compile(hlsl, "TrailPS", "ps_5_0", trailPs, p->error)) {
        if (FAILED(device->CreateComputeShader(spawn->GetBufferPointer(), spawn->GetBufferSize(), nullptr, &p->spawn)) ||
            FAILED(device->CreateComputeShader(update->GetBufferPointer(), update->GetBufferSize(), nullptr, &p->update)) ||
            FAILED(device->CreateComputeShader(eventSpawn->GetBufferPointer(), eventSpawn->GetBufferSize(), nullptr, &p->eventSpawn)) ||
            FAILED(device->CreateComputeShader(eventHead->GetBufferPointer(), eventHead->GetBufferSize(), nullptr, &p->eventHead)) ||
            FAILED(device->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &p->vs)) ||
            FAILED(device->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &p->ps)) ||
            FAILED(device->CreateVertexShader(trailVs->GetBufferPointer(), trailVs->GetBufferSize(), nullptr, &p->trailVs)) ||
            FAILED(device->CreatePixelShader(trailPs->GetBufferPointer(), trailPs->GetBufferSize(), nullptr, &p->trailPs))) {
            p->error = "シェーダーを GPU に作れません";
        }
    }
    // (誰も再生しなくなったテキストは、時々忘れる。)
    if (made.size() > 64) std::erase_if(made, [](const auto& kv) { return kv.second.expired(); });
    slot = p;
    return p;
}

std::shared_ptr<const States> StatesFor(ID3D11Device* device) {
    static std::mutex mutex;
    static std::map<ID3D11Device*, std::weak_ptr<const States>> made;
    std::lock_guard lock(mutex);
    auto& slot = made[device];
    if (auto s = slot.lock()) return s;
    auto s = std::make_shared<States>();
    D3D11_BLEND_DESC bd{};
    auto& rt = bd.RenderTarget[0];
    rt.BlendEnable = TRUE;
    rt.SrcBlend = D3D11_BLEND_SRC_ALPHA;
    rt.DestBlend = D3D11_BLEND_ONE;
    rt.BlendOp = D3D11_BLEND_OP_ADD;
    rt.SrcBlendAlpha = D3D11_BLEND_ZERO;
    rt.DestBlendAlpha = D3D11_BLEND_ONE;
    rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    rt.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    device->CreateBlendState(&bd, &s->add);
    rt.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    rt.SrcBlendAlpha = D3D11_BLEND_ONE;
    rt.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    device->CreateBlendState(&bd, &s->alpha);
    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    device->CreateRasterizerState(&rd, &s->raster);
    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    device->CreateSamplerState(&sd, &s->sampler);
    slot = s;
    return s;
}

// 線のシェーダー (どのエミッターでも同じ)。デバイスごとに 1 つ。
struct LinePrograms {
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    std::string error;
};

std::shared_ptr<const LinePrograms> LineProgramsFor(ID3D11Device* device) {
    static std::mutex mutex;
    static std::map<ID3D11Device*, std::weak_ptr<const LinePrograms>> made;
    std::lock_guard lock(mutex);
    auto& slot = made[device];
    if (auto p = slot.lock()) return p;
    auto p = std::make_shared<LinePrograms>();
    const std::string hlsl(LineShaderHlsl());
    ComPtr<ID3DBlob> vs, ps;
    if (Compile(hlsl, "LineVS", "vs_5_0", vs, p->error) && Compile(hlsl, "LinePS", "ps_5_0", ps, p->error)) {
        if (FAILED(device->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &p->vs)) ||
            FAILED(device->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &p->ps))) {
            p->error = "シェーダーを GPU に作れません";
        }
    }
    slot = p;
    return p;
}

// 構造化バッファー (UAV と、要れば SRV)。
bool MakeStructured(ID3D11Device* device, UINT count, UINT stride, ComPtr<ID3D11Buffer>& b, ComPtr<ID3D11UnorderedAccessView>& u,
                    ComPtr<ID3D11ShaderResourceView>* s) {
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = count * stride;
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
    bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    bd.StructureByteStride = stride;
    if (FAILED(device->CreateBuffer(&bd, nullptr, &b)) || FAILED(device->CreateUnorderedAccessView(b.Get(), nullptr, &u)) ||
        (s && FAILED(device->CreateShaderResourceView(b.Get(), nullptr, s->ReleaseAndGetAddressOf())))) {
        b.Reset();
        u.Reset();
        if (s) s->Reset();
        return false;
    }
    return true;
}

// 4 バイトの数が `words` 個のバッファー (HLSL の RWByteAddressBuffer、要れば ByteAddressBuffer)。
bool MakeRaw(ID3D11Device* device, UINT words, ComPtr<ID3D11Buffer>& b, ComPtr<ID3D11UnorderedAccessView>& u, ComPtr<ID3D11ShaderResourceView>* s) {
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = words * 4;
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
    bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
    D3D11_UNORDERED_ACCESS_VIEW_DESC ud{};
    ud.Format = DXGI_FORMAT_R32_TYPELESS;
    ud.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
    ud.Buffer.NumElements = words;
    ud.Buffer.Flags = D3D11_BUFFER_UAV_FLAG_RAW;
    D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
    sd.Format = DXGI_FORMAT_R32_TYPELESS;
    sd.ViewDimension = D3D11_SRV_DIMENSION_BUFFEREX;
    sd.BufferEx.NumElements = words;
    sd.BufferEx.Flags = D3D11_BUFFEREX_SRV_FLAG_RAW;
    if (FAILED(device->CreateBuffer(&bd, nullptr, &b)) || FAILED(device->CreateUnorderedAccessView(b.Get(), &ud, &u)) ||
        (s && FAILED(device->CreateShaderResourceView(b.Get(), &sd, s->ReleaseAndGetAddressOf())))) {
        b.Reset();
        u.Reset();
        if (s) s->Reset();
        return false;
    }
    return true;
}

// 子が読む知らせの種類 (0 生まれた、1 消えた、2 当たった)。
uint32_t EventKindOf(SpawnTrigger t) {
    switch (t) {
        case SpawnTrigger::ParentBirth: return 0;
        case SpawnTrigger::ParentDeath: return 1;
        default: return 2;
    }
}

ComPtr<ID3D11Buffer> ConstantBuffer(ID3D11Device* device, UINT bytes) {
    D3D11_BUFFER_DESC d{};
    d.ByteWidth = (bytes + 15u) & ~15u;
    d.Usage = D3D11_USAGE_DEFAULT;
    d.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    ComPtr<ID3D11Buffer> b;
    device->CreateBuffer(&d, nullptr, &b);
    return b;
}

}  // namespace

struct EffectPlayer::Emitter {
    const ParticleEmitter* data = nullptr;  // effect_ の中
    std::vector<std::shared_ptr<const ModuleSource>> looked;  // 使っているすべてのモジュールを引いた結果 (null: 無し)
    std::vector<std::shared_ptr<const ModuleSource>> sources;  // 動くもの
    std::vector<std::string> files;
    std::string error;  // シェーダーがコンパイルできなかった時のコンパイラーの言葉
    std::vector<ModuleInput> inputs;
    EmitterShader shader;
    std::vector<float> params;
    std::shared_ptr<const Programs> programs;
    std::shared_ptr<const States> states;
    bool broken = false;  // モジュールかシェーダーが動かせない (1 度だけ知らせる)
    // GPU がこの数のパーティクル / トレイルの点を置く場所を用意できなかった (1 度だけ知らせる):
    // 粒の数の上限 / トレイルの点 が変わったらまた試す - 毎フレームではなく、永久にやめるのでもない (壊れてはいない)。
    uint32_t failedCapacity = 0, failedTrail = 0;

    ComPtr<ID3D11Buffer> particles;
    ComPtr<ID3D11UnorderedAccessView> uav;
    // 生きているものを数える (CountAliveFor): 4 バイトのカウンターと、数フレーム後に読み戻すコピー。
    ComPtr<ID3D11Buffer> count;
    ComPtr<ID3D11UnorderedAccessView> countUav;
    ComPtr<ID3D11Buffer> readBack[3];
    bool readBackFilled[3] = {};
    uint32_t readBackNext = 0;
    uint64_t alive = 0;
    bool aliveKnown = false;
    ComPtr<ID3D11ShaderResourceView> srv;
    uint32_t capacity = 0;  // 作ったバッファーの
    bool cleared = false;
    ComPtr<ID3D11Buffer> emitterCb, paramsCb, viewCb;
    uint32_t paramsCbSlots = 0;
    // トレイル: 粒 1 つにつき float4 を TrailPoints 個 (エミッターにトレイルがあれば、粒と一緒に作る)。
    ComPtr<ID3D11Buffer> trails;
    ComPtr<ID3D11UnorderedAccessView> trailsUav;
    ComPtr<ID3D11ShaderResourceView> trailsSrv;
    uint32_t trailPoints = 0;  // 作ったバッファーの

    EmitterConstants constants{};  // emitterCb に最後に書いた値 (絵が無ければ Draw が hasImage を変える)
    EmitterClock clock;
    uint32_t head = 0, serial = 0;
    float sinceFinished = 0;

    // サブエミッター。親: 子に頼まれた種類の知らせを書くバッファー (種類ごと) と、その数。
    int parent = -1;         // 親のエミッターの番号 (粒の知らせ、または線の当たった所)
    uint32_t eventMask = 0;  // 1 生まれた、2 消えた、4 当たった
    ComPtr<ID3D11Buffer> events[3];
    ComPtr<ID3D11UnorderedAccessView> eventsUav[3];
    ComPtr<ID3D11ShaderResourceView> eventsSrv[3];
    ComPtr<ID3D11Buffer> eventCounts;
    ComPtr<ID3D11UnorderedAccessView> eventCountsUav;
    ComPtr<ID3D11ShaderResourceView> eventCountsSrv;
    uint64_t eventsStamp = 0;    // 親: 知らせを書いた回数 (子は 1 回の分を 1 度だけ読む)
    uint64_t consumedStamp = 0;  // 子: 最後に読んだ親の回
    bool toldEvents = false;
    // 子: 次の粒を置く場所 (GPU が進める: 知らせの数を CPU は知らない)。
    ComPtr<ID3D11Buffer> head_;
    ComPtr<ID3D11UnorderedAccessView> headUav;

    // 線 (稲妻・ビーム)。
    LineEnds line;
    bool lineOn = false;
    std::vector<LinePath> lines;
    float boltTimer = 0;
    uint32_t boltSeed = 0;
    uint32_t flickerSeed = 0;
    float flicker = 1;  // 明るさ (ちらつき)
    ComPtr<ID3D11Buffer> lineVb;
    ComPtr<ID3D11ShaderResourceView> lineSrv;
    size_t lineVbCount = 0;
    ComPtr<ID3D11Buffer> lineCb;
    bool toldLine = false;
};

EffectPlayer::EffectPlayer() = default;
EffectPlayer::~EffectPlayer() = default;

void EffectPlayer::Set(std::shared_ptr<const ParticleEffect> effect, const ModuleLookup& lookup) {
    // 各エミッターがいま使っているモジュール。
    struct Found {
        const ParticleModule* module;
        std::shared_ptr<const ModuleSource> source;
        std::string file;
    };
    const size_t count = effect ? effect->emitters.size() : 0;
    std::vector<std::vector<Found>> found(count);
    for (size_t i = 0; i < count; ++i) {
        if (IsLine(effect->emitters[i])) continue;  // (線はモジュールを使わない)
        for (const ParticleModule& m : effect->emitters[i].modules) {
            if (!m.enabled) continue;
            Found f{&m, nullptr, {}};
            if (lookup) f.source = lookup(m, f.file);
            found[i].push_back(std::move(f));
        }
    }
    if (effect == effect_ && emitters_.size() == count) {
        bool same = true;
        for (size_t i = 0; same && i < count; ++i) {
            same = emitters_[i]->looked.size() == found[i].size();
            for (size_t j = 0; same && j < found[i].size(); ++j) same = emitters_[i]->looked[j] == found[i][j].source;
        }
        if (same) return;
    }
    effect_ = std::move(effect);
    std::vector<std::unique_ptr<Emitter>> next;
    for (size_t i = 0; i < count; ++i) {
        const ParticleEmitter& data = effect_->emitters[i];
        auto e = std::make_unique<Emitter>();
        e->data = &data;
        for (Found& f : found[i]) {
            const ParticleModule& m = *f.module;
            const std::string& file = f.file;
            e->looked.push_back(f.source);
            const std::shared_ptr<const ModuleSource>& src = f.source;
            if (!src) {
                problems_.push_back(std::format("パーティクル「{}」: モジュール「{}」が見つからないので飛ばします", data.name, m.builtin.empty() ? m.file.guid : m.builtin));
                continue;
            }
            if (!src->errors.empty()) {
                for (const ModuleError& err : src->errors) problems_.push_back(std::format("パーティクル「{}」: モジュール {}: {}", data.name, file, Message(err)));
                continue;
            }
            e->sources.push_back(src);
            e->files.push_back(file);
            e->inputs.push_back({src.get(), file, m.values});
        }
        e->shader = AssembleShader(e->inputs);
        e->params = PackParams(e->inputs);
        for (const ModuleError& err : e->shader.errors) problems_.push_back(std::format("パーティクル「{}」: {}", data.name, Message(err)));
        e->broken = !e->shader.errors.empty();
        // 前と同じモジュール: 粒はそのまま続く (値だけが変わった)。
        if (i < emitters_.size() && emitters_[i] && emitters_[i]->shader.hlsl == e->shader.hlsl && !e->broken) {
            Emitter& old = *emitters_[i];
            old.data = e->data;
            old.looked = std::move(e->looked);
            old.sources = std::move(e->sources);
            old.files = std::move(e->files);
            old.inputs = std::move(e->inputs);
            old.params = std::move(e->params);
            next.push_back(std::move(emitters_[i]));
            continue;
        }
        next.push_back(std::move(e));
    }
    emitters_ = std::move(next);
    Wire();
}

// サブエミッター: 子の親 (名前で) と、親が書く知らせの種類。
void EffectPlayer::Wire() {
    for (auto& e : emitters_) {
        e->parent = -1;
        e->eventMask = 0;
    }
    for (size_t i = 0; i < emitters_.size(); ++i) {
        Emitter& e = *emitters_[i];
        const ParticleEmitter& d = *e.data;
        if (d.kind != EmitterKind::Particles || d.trigger == SpawnTrigger::Self) continue;
        const int p = ParentIndex(*effect_, i);
        if (p < 0 || static_cast<size_t>(p) >= emitters_.size()) {
            problems_.push_back(std::format("パーティクル「{}」: 親のエミッター「{}」がありません", d.name, d.parent));
            continue;
        }
        Emitter& parent = *emitters_[static_cast<size_t>(p)];
        if (d.trigger == SpawnTrigger::ParentLineHit) {
            if (IsLine(*parent.data)) e.parent = p;
            else problems_.push_back(std::format("パーティクル「{}」: 親「{}」は稲妻・ビームではありません", d.name, d.parent));
            continue;
        }
        if (parent.data->kind != EmitterKind::Particles) {
            problems_.push_back(std::format("パーティクル「{}」: 親「{}」は粒のエミッターではありません", d.name, d.parent));
            continue;
        }
        e.parent = p;
        e.consumedStamp = parent.eventsStamp;  // (前の知らせは読まない)
        parent.eventMask |= 1u << EventKindOf(d.trigger);
    }
}

// 生きている粒のカウンターと、読み戻し用のコピー (初めて数える時に作る)。
bool EffectPlayer::MakeCounter(ID3D11Device* device, Emitter& e) {
    if (e.countUav) return true;
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = 4;
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
    bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
    D3D11_UNORDERED_ACCESS_VIEW_DESC ud{};
    ud.Format = DXGI_FORMAT_R32_TYPELESS;
    ud.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
    ud.Buffer.NumElements = 1;
    ud.Buffer.Flags = D3D11_BUFFER_UAV_FLAG_RAW;
    if (FAILED(device->CreateBuffer(&bd, nullptr, &e.count)) || FAILED(device->CreateUnorderedAccessView(e.count.Get(), &ud, &e.countUav))) {
        e.count.Reset();
        e.countUav.Reset();
        return false;
    }
    D3D11_BUFFER_DESC sd{};
    sd.ByteWidth = 4;
    sd.Usage = D3D11_USAGE_STAGING;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    for (auto& rb : e.readBack) {
        if (FAILED(device->CreateBuffer(&sd, nullptr, &rb))) {
            e.count.Reset();
            e.countUav.Reset();
            return false;
        }
    }
    return true;
}

// 数フレーム前のカウント。GPU に用意ができていれば使う (待たない); 今フレームのはコピーする。
void EffectPlayer::ReadBackCount(ID3D11DeviceContext* ctx, Emitter& e) {
    const uint32_t slot = e.readBackNext;
    if (e.readBackFilled[slot]) {
        D3D11_MAPPED_SUBRESOURCE m{};
        const HRESULT hr = ctx->Map(e.readBack[slot].Get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &m);
        if (hr == DXGI_ERROR_WAS_STILL_DRAWING) return;  // (まだ: この枠は取っておき、今フレームは何もコピーしない)
        if (SUCCEEDED(hr)) {
            e.alive = std::min<uint64_t>(*static_cast<const uint32_t*>(m.pData), e.capacity);
            e.aliveKnown = true;
            ctx->Unmap(e.readBack[slot].Get(), 0);
        }
    }
    ctx->CopyResource(e.readBack[slot].Get(), e.count.Get());
    e.readBackFilled[slot] = true;
    e.readBackNext = (slot + 1) % 3;
}

void EffectPlayer::SetEmitting(bool on) {
    if (on && !emitting_) {
        for (auto& e : emitters_) e->sinceFinished = 0;
    }
    emitting_ = on;
}

void EffectPlayer::Restart() {
    time_ = 0;
    pending_ = 0;
    for (auto& e : emitters_) {
        e->clock = {};
        e->head = e->serial = 0;
        e->cleared = false;
        e->sinceFinished = 0;
        e->boltTimer = 0;
        e->lineOn = false;
        if (e->parent >= 0) e->consumedStamp = emitters_[static_cast<size_t>(e->parent)]->eventsStamp;
    }
}

void EffectPlayer::Advance(ID3D11Device* device, ID3D11DeviceContext* ctx, const float world[16], float dt, const CollisionWorld* collide) {
    if (!device || !ctx) return;
    time_ += dt;
    struct Used {
        uint32_t& pending;
        ~Used() { pending = 0; }  // (各エミッターは、どこで return しても頼まれた粒を 1 度だけ受け取った)
    } used{pending_};
    // エミッターが当たる相手: 形 (バッファー 1 つ、要れば広げる) と、深度のカメラ。
    CollideConstants cc{};
    const size_t shapeCount = collide ? std::min<size_t>(collide->shapes.size(), 4096) : 0;
    if (shapeCount > shapesCapacity_ || !shapes_) {
        shapes_.Reset();
        shapesView_.Reset();
        shapesCapacity_ = std::max<size_t>({shapeCount, shapesCapacity_ * 2, 16});
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = static_cast<UINT>(shapesCapacity_ * sizeof(CollisionShape));
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        bd.StructureByteStride = sizeof(CollisionShape);
        if (FAILED(device->CreateBuffer(&bd, nullptr, &shapes_)) || FAILED(device->CreateShaderResourceView(shapes_.Get(), nullptr, &shapesView_))) {
            shapes_.Reset();
            shapesView_.Reset();
            shapesCapacity_ = 0;
        }
    }
    if (shapes_ && shapeCount > 0) {
        const D3D11_BOX box{0, 0, 0, static_cast<UINT>(shapeCount * sizeof(CollisionShape)), 1, 1};
        ctx->UpdateSubresource(shapes_.Get(), 0, &box, collide->shapes.data(), 0, 0);
        cc.count = static_cast<uint32_t>(shapeCount);
    }
    if (collide && collide->depth && collide->width > 0 && collide->height > 0) {
        std::copy(collide->viewProj, collide->viewProj + 16, cc.viewProj);
        std::copy(collide->inverse, collide->inverse + 16, cc.inverse);
        std::copy(collide->eye, collide->eye + 3, cc.eye);
        cc.size[0] = static_cast<float>(collide->width);
        cc.size[1] = static_cast<float>(collide->height);
        cc.depthMode = collide->samples > 1 ? 2u : 1u;
    }
    // 重力の場: いつも kMaxGravityFields 個の置き場 (小さい)。
    const size_t gravityCount = collide ? std::min<size_t>(collide->gravity.size(), kMaxGravityFields) : 0;
    if (gravityCount > 0 && !gravity_) {
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = static_cast<UINT>(kMaxGravityFields * sizeof(GravityFieldGpu));
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        bd.StructureByteStride = sizeof(GravityFieldGpu);
        if (FAILED(device->CreateBuffer(&bd, nullptr, &gravity_)) || FAILED(device->CreateShaderResourceView(gravity_.Get(), nullptr, &gravityView_))) {
            gravity_.Reset();
            gravityView_.Reset();
        }
    }
    if (gravity_ && gravityCount > 0) {
        const D3D11_BOX box{0, 0, 0, static_cast<UINT>(gravityCount * sizeof(GravityFieldGpu)), 1, 1};
        ctx->UpdateSubresource(gravity_.Get(), 0, &box, collide->gravity.data(), 0, 0);
        cc.gravityCount = static_cast<uint32_t>(gravityCount);
    }
    ID3D11ShaderResourceView* gravityView = cc.gravityCount > 0 ? gravityView_.Get() : nullptr;
    ctx->CSSetShaderResources(8, 1, &gravityView);
    if (!collideCb_) collideCb_ = ConstantBuffer(device, sizeof(CollideConstants));
    if (collideCb_) ctx->UpdateSubresource(collideCb_.Get(), 0, nullptr, &cc, 0, 0);
    ID3D11ShaderResourceView* collideViews[3] = {cc.count > 0 ? shapesView_.Get() : nullptr, cc.depthMode == 1 ? collide->depth : nullptr,
                                                 cc.depthMode == 2 ? collide->depth : nullptr};
    ctx->CSSetShaderResources(1, 3, collideViews);
    ID3D11Buffer* collideCb = collideCb_.Get();
    ctx->CSSetConstantBuffers(3, 1, &collideCb);
    for (auto& ptr : emitters_) {
        Emitter& e = *ptr;
        if (!e.data->enabled || e.broken) continue;
        if (IsLine(*e.data)) {
            AdvanceLine(e, world, dt, collide);
            continue;
        }
        if (!e.programs) {
            e.programs = ProgramsFor(device, e.shader.hlsl);
            if (!e.programs->error.empty()) {
                // 1 行で: コンソールはメッセージの 1 行目を見せる (2026-11-18 画面で)。
                std::string why = e.programs->error;
                std::replace(why.begin(), why.end(), '\n', ' ');
                std::erase(why, '\r');
                while (!why.empty() && why.back() == ' ') why.pop_back();
                problems_.push_back(std::format("パーティクル「{}」のシェーダーを作れません: {}", e.data->name, why));
                e.error = e.programs->error;
                e.broken = true;
                continue;
            }
            e.states = StatesFor(device);
        }
        const uint32_t capacity = static_cast<uint32_t>(std::clamp(e.data->capacity, 1, 1000000));
        if (!e.particles && e.failedCapacity == capacity) continue;
        if (!e.particles || e.capacity != capacity) {
            e.particles.Reset();
            e.uav.Reset();
            e.srv.Reset();
            D3D11_BUFFER_DESC bd{};
            bd.ByteWidth = capacity * e.shader.stride;
            bd.Usage = D3D11_USAGE_DEFAULT;
            bd.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
            bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
            bd.StructureByteStride = e.shader.stride;
            if (FAILED(device->CreateBuffer(&bd, nullptr, &e.particles)) || FAILED(device->CreateUnorderedAccessView(e.particles.Get(), nullptr, &e.uav)) ||
                FAILED(device->CreateShaderResourceView(e.particles.Get(), nullptr, &e.srv))) {
                problems_.push_back(std::format("パーティクル「{}」: GPU に粒 {} 個ぶんの場所を作れません", e.data->name, capacity));
                e.particles.Reset();
                e.uav.Reset();
                e.srv.Reset();
                e.failedCapacity = capacity;
                continue;
            }
            e.failedCapacity = 0;
            e.capacity = capacity;
            e.cleared = false;
            e.head = 0;
            e.trails.Reset();
            e.trailPoints = 0;
        }
        // トレイルの場所 (点の数か粒の数が変わったら作り直す)。
        const uint32_t points = e.data->trail ? static_cast<uint32_t>(std::clamp(e.data->trailPoints, 2, 64)) : 0;
        if (points != e.trailPoints && !(points > 0 && e.failedTrail == points)) {
            e.trails.Reset();
            e.trailsUav.Reset();
            e.trailsSrv.Reset();
            e.trailPoints = 0;
            if (points > 0) {
                D3D11_BUFFER_DESC bd{};
                bd.ByteWidth = e.capacity * points * 16u;
                bd.Usage = D3D11_USAGE_DEFAULT;
                bd.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
                bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
                bd.StructureByteStride = 16;
                if (SUCCEEDED(device->CreateBuffer(&bd, nullptr, &e.trails)) && SUCCEEDED(device->CreateUnorderedAccessView(e.trails.Get(), nullptr, &e.trailsUav)) &&
                    SUCCEEDED(device->CreateShaderResourceView(e.trails.Get(), nullptr, &e.trailsSrv))) {
                    e.trailPoints = points;
                    e.failedTrail = 0;
                    e.cleared = false;  // (最初からの粒: そのトレイルは新しい)
                } else {
                    problems_.push_back(std::format("パーティクル「{}」: GPU にトレイルの場所を作れません", e.data->name));
                    e.failedTrail = points;
                    e.trails.Reset();
                    e.trailsUav.Reset();
                    e.trailsSrv.Reset();
                }
            }
        }
        // サブエミッター: 親は知らせのバッファー (子に頼まれた種類だけ)、子は粒を置く場所の先頭。
        if (e.eventMask != 0) {
            bool made = e.eventCountsUav || MakeRaw(device, 4, e.eventCounts, e.eventCountsUav, &e.eventCountsSrv);
            for (uint32_t k = 0; k < 3 && made; ++k) {
                if ((e.eventMask & (1u << k)) && !e.eventsUav[k]) made = MakeStructured(device, kEventMax, kEventBytes, e.events[k], e.eventsUav[k], &e.eventsSrv[k]);
            }
            if (!made) {
                if (!e.toldEvents) problems_.push_back(std::format("パーティクル「{}」: GPU にサブエミッターの知らせの場所を作れません", e.data->name));
                e.toldEvents = true;
                e.eventMask = 0;
            }
        }
        const bool fromEvents = e.parent >= 0 && FromParentEvents(*e.data);
        const bool fromLine = e.parent >= 0 && e.data->trigger == SpawnTrigger::ParentLineHit;
        if (fromEvents && !e.headUav && !MakeRaw(device, 1, e.head_, e.headUav, nullptr)) continue;
        if (!e.emitterCb) e.emitterCb = ConstantBuffer(device, sizeof(EmitterConstants));
        if (!e.viewCb) e.viewCb = ConstantBuffer(device, sizeof(ViewConstants));
        if (!e.paramsCb || e.paramsCbSlots != e.shader.paramSlots) {
            e.paramsCb = ConstantBuffer(device, e.shader.paramSlots * 16u);
            e.paramsCbSlots = e.shader.paramSlots;
        }
        if (!e.emitterCb || !e.viewCb || !e.paramsCb) continue;
        if (!e.cleared) {
            const UINT zero[4] = {};
            ctx->ClearUnorderedAccessViewUint(e.uav.Get(), zero);
            if (e.headUav) ctx->ClearUnorderedAccessViewUint(e.headUav.Get(), zero);
            e.cleared = true;
        }
        // 出す数と、出す所。子: 親の粒の知らせからは GPU が出す (ここでは 0)。親の線が当たっている所からは
        // 自分の「1 秒に出す数」で、当たった所に置いて出す。
        const float* at = world;
        float hitWorld[16];
        uint32_t born = 0;
        if (e.data->trigger == SpawnTrigger::Self) {
            born = EmitterBirths(e.clock, *e.data, dt, emitting_, pending_);
        } else if (fromLine) {
            const Emitter& p = *emitters_[static_cast<size_t>(e.parent)];
            const bool hitting = p.lineOn && p.line.hit;
            if (hitting) {
                HitFrame(p.line.to, p.line.normal, hitWorld);
                at = hitWorld;
            }
            born = EmitterBirths(e.clock, *e.data, dt, emitting_ && hitting, 0);
        }
        if (e.data->trigger != SpawnTrigger::Self) {
            // 子: 親が出し終わる (親の粒も消える) まで待ち、そのあと自分の粒が消えるまで。
            const bool parentDone = e.parent < 0 || EmitterDone(*emitters_[static_cast<size_t>(e.parent)]) || !emitting_;
            e.sinceFinished = born > 0 || !parentDone ? 0.f : e.sinceFinished + dt;
        } else if (born > 0) {
            e.sinceFinished = 0;  // (止めた後に Emit で出した粒も、消えるまで待つ)
        } else if (e.clock.finished || !emitting_) {
            e.sinceFinished += dt;  // (スクリプトが止めた: 消えていく)
        }

        EmitterConstants ec{};
        std::copy(at, at + 16, ec.world);
        ec.position[0] = at[12];
        ec.position[1] = at[13];
        ec.position[2] = at[14];
        ec.time = time_;
        ec.dt = dt;
        ec.spawnStart = e.head;
        ec.spawnCount = born;
        ec.capacity = e.capacity;
        ec.spawnSerial = e.serial;
        ec.age = e.clock.age;
        ec.shape = static_cast<uint32_t>(e.data->shape);
        ec.trailPoints = e.trailPoints;
        ec.trailInterval = e.trailPoints > 1 ? std::max(e.data->trailTime, 0.01f) / static_cast<float>(e.trailPoints) : 1.f;
        ec.trailWidth = std::max(e.data->trailWidth, 0.f);
        ec.stretch = std::max(e.data->stretch, 0.f);
        ec.hasImage = e.data->image.Empty() ? 0u : 1u;
        ec.sheetCols = static_cast<uint32_t>(std::clamp(e.data->sheetColumns, 1, 64));
        ec.sheetRows = static_cast<uint32_t>(std::clamp(e.data->sheetRows, 1, 64));
        ec.sheetMode = static_cast<uint32_t>(e.data->sheet);
        ec.eventMask = e.eventMask;
        ec.eventMax = kEventMax;
        ec.perEvent = static_cast<uint32_t>(std::clamp(e.data->perEvent, 1, 1000));
        ec.eventKind = EventKindOf(e.data->trigger);
        ec.inheritVelocity = std::max(e.data->inheritVelocity, 0.f);
        ec.inheritColor = e.data->inheritColor ? 1u : 0u;
        e.constants = ec;
        ctx->UpdateSubresource(e.emitterCb.Get(), 0, nullptr, &ec, 0, 0);
        std::vector<float> params(static_cast<size_t>(e.shader.paramSlots) * 4, 0.f);
        std::copy_n(e.params.begin(), std::min(e.params.size(), params.size()), params.begin());
        ctx->UpdateSubresource(e.paramsCb.Get(), 0, nullptr, params.data(), 0, 0);

        ID3D11Buffer* cbs[2] = {e.emitterCb.Get(), e.paramsCb.Get()};
        ctx->CSSetConstantBuffers(0, 2, cbs);
        const bool counting = CountingAlive() && MakeCounter(device, e);
        if (counting) {
            const UINT zero[4] = {};
            ctx->ClearUnorderedAccessViewUint(e.countUav.Get(), zero);
        } else {
            e.aliveKnown = false;
        }
        if (e.eventMask != 0) {
            const UINT zero[4] = {};
            ctx->ClearUnorderedAccessViewUint(e.eventCountsUav.Get(), zero);  // (このフレームの知らせ)
        }
        ID3D11UnorderedAccessView* uavs[8] = {e.uav.Get(),          e.trailsUav.Get(),     counting ? e.countUav.Get() : nullptr,
                                              e.eventsUav[0].Get(), e.eventsUav[1].Get(), e.eventsUav[2].Get(),
                                              e.eventMask != 0 ? e.eventCountsUav.Get() : nullptr, e.headUav.Get()};
        ctx->CSSetUnorderedAccessViews(0, 8, uavs, nullptr);
        if (born > 0) {
            ctx->CSSetShader(e.programs->spawn.Get(), nullptr, 0);
            ctx->Dispatch((born + kThreads - 1) / kThreads, 1, 1);
        }
        // 子: 親の、まだ読んでいない知らせから出す (親がこのフレームにまだ動いていなければ、前のフレームの分)。
        if (fromEvents) {
            const Emitter& p = *emitters_[static_cast<size_t>(e.parent)];
            const uint32_t kind = EventKindOf(e.data->trigger);
            if (p.eventsStamp != e.consumedStamp && p.eventsSrv[kind] && p.eventCountsSrv) {
                e.consumedStamp = p.eventsStamp;
                ID3D11ShaderResourceView* in[2] = {p.eventsSrv[kind].Get(), p.eventCountsSrv.Get()};
                ctx->CSSetShaderResources(6, 2, in);
                const uint64_t most = std::min<uint64_t>(static_cast<uint64_t>(kEventMax) * ec.perEvent, e.capacity);
                ctx->CSSetShader(e.programs->eventSpawn.Get(), nullptr, 0);
                ctx->Dispatch(static_cast<UINT>((most + kThreads - 1) / kThreads), 1, 1);
                ctx->CSSetShader(e.programs->eventHead.Get(), nullptr, 0);
                ctx->Dispatch(1, 1, 1);
                ID3D11ShaderResourceView* none[2] = {};
                ctx->CSSetShaderResources(6, 2, none);
            }
        }
        ctx->CSSetShader(e.programs->update.Get(), nullptr, 0);
        ctx->Dispatch((e.capacity + kThreads - 1) / kThreads, 1, 1);
        ID3D11UnorderedAccessView* noUavs[8] = {};
        ctx->CSSetUnorderedAccessViews(0, 8, noUavs, nullptr);
        if (e.eventMask != 0) ++e.eventsStamp;
        if (counting) ReadBackCount(ctx, e);
        ctx->CSSetShader(nullptr, nullptr, 0);
        e.head = (e.head + born) % e.capacity;
        e.serial += born;
    }
    // (うちのものは何もコンピュート段に結びつけたままにしない: 深度は次のフレームのレンダラーのもの)
    ID3D11ShaderResourceView* noViews[3] = {};
    ctx->CSSetShaderResources(1, 3, noViews);
    ctx->CSSetShaderResources(8, 1, noViews);
}

void EffectPlayer::Draw(ID3D11DeviceContext* ctx, const ViewConstants& view, const ImageLookup& images) {
    if (!ctx) return;
    // いま設定されているものは、終わったあとで元に戻す (ExtraDraw は変えたものを戻す: 次に描くもの -
    // 天候の雨 - は、光るエミッターのように足し合わせて描かれはしない)。
    Microsoft::WRL::ComPtr<ID3D11BlendState> blendBefore;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> rasterBefore;
    float factorBefore[4] = {};
    UINT maskBefore = 0xFFFFFFFF;
    ctx->OMGetBlendState(&blendBefore, factorBefore, &maskBefore);
    ctx->RSGetState(&rasterBefore);
    struct SetBack {
        ID3D11DeviceContext* ctx;
        ID3D11BlendState* blend;
        ID3D11RasterizerState* raster;
        const float* factor;
        UINT mask;
        ~SetBack() {
            ctx->OMSetBlendState(blend, factor, mask);
            ctx->RSSetState(raster);
        }
    } setBack{ctx, blendBefore.Get(), rasterBefore.Get(), factorBefore, maskBefore};
    for (auto& ptr : emitters_) {
        Emitter& e = *ptr;
        if (e.data->enabled && IsLine(*e.data)) {
            DrawLine(ctx, e, view);
            continue;
        }
        if (!e.data->enabled || e.broken || !e.programs || !e.srv || !e.cleared || !e.states) continue;
        // エミッターの絵 (まだ無い - 読み込み中 - か、もう無い: 代わりに点の形)。
        ID3D11ShaderResourceView* image = !e.data->image.Empty() && images ? images(e.data->image) : nullptr;
        if ((image ? 1u : 0u) != e.constants.hasImage) {
            e.constants.hasImage = image ? 1u : 0u;
            ctx->UpdateSubresource(e.emitterCb.Get(), 0, nullptr, &e.constants, 0, 0);
        }
        ctx->PSSetShaderResources(5, 1, &image);
        ID3D11SamplerState* sampler = e.states->sampler.Get();
        ctx->PSSetSamplers(0, 1, &sampler);
        ctx->UpdateSubresource(e.viewCb.Get(), 0, nullptr, &view, 0, 0);
        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(e.programs->vs.Get(), nullptr, 0);
        ctx->PSSetShader(e.programs->ps.Get(), nullptr, 0);
        ID3D11ShaderResourceView* srv = e.srv.Get();
        ctx->VSSetShaderResources(0, 1, &srv);
        ID3D11Buffer* viewCb = e.viewCb.Get();
        ID3D11Buffer* emitterCb = e.emitterCb.Get();
        ctx->VSSetConstantBuffers(2, 1, &viewCb);
        ctx->VSSetConstantBuffers(0, 1, &emitterCb);  // (Stretch、トレイルの数値)
        ctx->PSSetConstantBuffers(0, 1, &emitterCb);
        const float factor[4] = {};
        ctx->OMSetBlendState(e.data->blend == ParticleBlend::Add ? e.states->add.Get() : e.states->alpha.Get(), factor, 0xFFFFFFFF);
        ctx->RSSetState(e.states->raster.Get());
        if (e.data->dots) ctx->DrawInstanced(6, e.capacity, 0, 0);
        // トレイル: 粒ごとに TrailPoints 個の部分でできた帯。
        if (e.trailPoints > 0 && e.trailsSrv) {
            ID3D11ShaderResourceView* trails = e.trailsSrv.Get();
            ctx->VSSetShaderResources(4, 1, &trails);
            ctx->VSSetConstantBuffers(0, 1, &emitterCb);
            ctx->VSSetShader(e.programs->trailVs.Get(), nullptr, 0);
            ctx->PSSetShader(e.programs->trailPs.Get(), nullptr, 0);
            ctx->DrawInstanced(6 * e.trailPoints, e.capacity, 0, 0);
        }
        ID3D11ShaderResourceView* noSrv = nullptr;
        ID3D11Buffer* noCb = nullptr;
        ctx->VSSetShaderResources(0, 1, &noSrv);
        ctx->VSSetShaderResources(4, 1, &noSrv);
        ctx->PSSetShaderResources(5, 1, &noSrv);
        ID3D11SamplerState* noSampler = nullptr;
        ctx->PSSetSamplers(0, 1, &noSampler);
        ctx->VSSetConstantBuffers(0, 1, &noCb);
        ctx->VSSetConstantBuffers(2, 1, &noCb);
    }
}

void EffectPlayer::AdvanceLine(Emitter& e, const float world[16], float dt, const CollisionWorld* collide) {
    const ParticleEmitter& d = *e.data;
    AdvanceClock(e.clock, d, dt);  // (出す数は使わない: 1 回の長さとくり返しだけ)
    e.lineOn = emitting_ && !e.clock.finished;
    const std::span<const CollisionShape> shapes = collide ? collide->shapes : std::span<const CollisionShape>();
    e.line = AimLine(d, world, target_ ? &*target_ : nullptr, shapes);
    // ちらつき (時間が進んだ時だけ変わる: 一時停止で止まる)。
    if (dt > 0) {
        uint32_t x = ++e.flickerSeed * 0x9e3779b9u;
        x ^= x >> 15;
        x *= 0x846ca68bu;
        x ^= x >> 16;
        e.flicker = 1 - std::clamp(d.lineFlicker, 0.f, 1.f) * static_cast<float>(x & 0xFFFF) / 65535.f;
    }
    if (d.kind == EmitterKind::Lightning) {
        e.boltTimer -= dt;
        if (e.boltTimer <= 0) {
            ++e.boltSeed;
            e.boltTimer = std::max(d.boltInterval, 0.01f);
        }
        e.lines = MakeBolt(e.line.from, e.line.to, {d.boltJagged, d.boltDetail, d.boltBranches}, e.boltSeed);
    } else {
        LinePath beam;
        beam.points = {e.line.from, e.line.to};
        e.lines = {std::move(beam)};
    }
}

void EffectPlayer::DrawLine(ID3D11DeviceContext* ctx, Emitter& e, const ViewConstants& view) {
    if (!e.lineOn || e.lines.empty()) return;
    ComPtr<ID3D11Device> device;
    ctx->GetDevice(&device);
    if (!device) return;
    const auto programs = LineProgramsFor(device.Get());
    if (!programs->error.empty()) {
        if (!e.toldLine) problems_.push_back(std::format("パーティクル「{}」の線のシェーダーを作れません: {}", e.data->name, programs->error));
        e.toldLine = true;
        return;
    }
    if (!e.states) e.states = StatesFor(device.Get());
    const ParticleEmitter& d = *e.data;
    std::vector<LineVertex> vertices;
    const Vec3 eye{view.eye[0], view.eye[1], view.eye[2]};
    const float width = std::max(d.lineWidth, 0.f) * (0.8f + 0.2f * e.flicker);
    for (const LinePath& l : e.lines) AppendRibbon(l, width, eye, vertices);
    if (vertices.empty()) return;
    // 頂点: 書き換えるバッファー (足りなければ大きく作り直す)。
    if (!e.lineVb || e.lineVbCount < vertices.size()) {
        e.lineVb.Reset();
        e.lineSrv.Reset();
        const size_t count = std::max<size_t>(vertices.size() * 2, 256);
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = static_cast<UINT>(count * sizeof(LineVertex));
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        bd.StructureByteStride = sizeof(LineVertex);
        if (FAILED(device->CreateBuffer(&bd, nullptr, &e.lineVb)) || FAILED(device->CreateShaderResourceView(e.lineVb.Get(), nullptr, &e.lineSrv))) {
            e.lineVb.Reset();
            e.lineSrv.Reset();
            e.lineVbCount = 0;
            return;
        }
        e.lineVbCount = count;
    }
    D3D11_MAPPED_SUBRESOURCE m{};
    if (FAILED(ctx->Map(e.lineVb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return;
    std::memcpy(m.pData, vertices.data(), vertices.size() * sizeof(LineVertex));
    ctx->Unmap(e.lineVb.Get(), 0);
    if (!e.lineCb) e.lineCb = ConstantBuffer(device.Get(), sizeof(LineConstants));
    if (!e.lineCb) return;
    LineConstants lc{};
    std::copy(std::begin(view.viewProj), std::end(view.viewProj), lc.viewProj);
    const Color glow = d.lineColor, core = d.lineCoreColor;
    const float glowRgba[4] = {glow.r, glow.g, glow.b, glow.a}, coreRgba[4] = {core.r, core.g, core.b, core.a};
    std::copy(glowRgba, glowRgba + 4, lc.glow);
    std::copy(coreRgba, coreRgba + 4, lc.core);
    lc.coreWidth = std::clamp(d.lineCore, 0.f, 1.f);
    lc.brightness = e.flicker;
    ctx->UpdateSubresource(e.lineCb.Get(), 0, nullptr, &lc, 0, 0);
    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(programs->vs.Get(), nullptr, 0);
    ctx->PSSetShader(programs->ps.Get(), nullptr, 0);
    ID3D11ShaderResourceView* srv = e.lineSrv.Get();
    ctx->VSSetShaderResources(0, 1, &srv);
    ID3D11Buffer* cb = e.lineCb.Get();
    ctx->VSSetConstantBuffers(0, 1, &cb);
    ctx->PSSetConstantBuffers(0, 1, &cb);
    const float factor[4] = {};
    ctx->OMSetBlendState(d.blend == ParticleBlend::Add ? e.states->add.Get() : e.states->alpha.Get(), factor, 0xFFFFFFFF);
    ctx->RSSetState(e.states->raster.Get());
    ctx->Draw(static_cast<UINT>(vertices.size()), 0);
    ID3D11ShaderResourceView* noSrv = nullptr;
    ID3D11Buffer* noCb = nullptr;
    ctx->VSSetShaderResources(0, 1, &noSrv);
    ctx->VSSetConstantBuffers(0, 1, &noCb);
    ctx->PSSetConstantBuffers(0, 1, &noCb);
}

std::optional<LineEnds> EffectPlayer::Line(size_t emitter) const {
    if (emitter >= emitters_.size() || !IsLine(*emitters_[emitter]->data) || !emitters_[emitter]->lineOn) return std::nullopt;
    return emitters_[emitter]->line;
}

bool EffectPlayer::EmitterDone(const Emitter& e) const {
    if (!e.data->enabled || e.broken) return true;
    if (IsLine(*e.data)) return e.clock.finished || !emitting_;
    // (子: sinceFinished は親が出し終わってから数えている。)
    if (e.data->trigger != SpawnTrigger::Self) return e.sinceFinished > ForgetDeadAfter(e.inputs);
    return (e.clock.finished || !emitting_) && e.sinceFinished > ForgetDeadAfter(e.inputs);
}

std::string EffectPlayer::Error(size_t emitter) const { return emitter < emitters_.size() ? emitters_[emitter]->error : std::string(); }

EffectPlayer::Census EffectPlayer::Count() const {
    Census c;
    for (const auto& e : emitters_) {
        if (!e->data->enabled || e->broken || !e->particles) continue;
        ++c.emitters;
        c.capacity += e->capacity;
        c.alive += e->alive;
        c.aliveKnown = c.aliveKnown && e->aliveKnown;
    }
    return c;
}

bool EffectPlayer::Finished() const {
    for (const auto& e : emitters_) {
        if (!EmitterDone(*e)) return false;
    }
    return true;
}

std::vector<std::string> EffectPlayer::TakeProblems() { return std::exchange(problems_, {}); }

}  // namespace rm::particles
