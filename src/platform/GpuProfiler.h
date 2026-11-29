#pragma once
// GPU の時間: Direct3D 11 のタイムスタンプ クエリ。結果は何フレームか遅れて読み (GPU を待たない)、
// base/Profiler のそのフレームに付ける。記録していないとき、フレームを開いていないときは何もしない。
//
//   BeginFrame(device, context, profile::NewFrame())   エディターの主なウィンドウのフレームの始め
//     { GpuScope s(name);  ... 描く ... }              3D の描画のパス
//   EndFrame()                                         Direct2D を流した後 (Present の前)

#include "base/Profiler.h"
#include "platform/Win.h"

#include <cstdint>
#include <d3d11.h>
#include <wrl/client.h>

#include <vector>

namespace rm::platform {

class GpuProfiler {
public:
    static GpuProfiler& Get();

    // `frame`: base/Profiler のフレームの番号 (0: 何もしない)。デバイスが変われば作り直す。
    void BeginFrame(ID3D11Device* device, ID3D11DeviceContext* context, uint64_t frame);
    void EndFrame();
    // 開いているフレームの中の区切り。返り値を End に渡す (-1: 記録していない)。
    int Begin(uint32_t name);
    void End(int section);
    // デバイスが失われた / 終わる: クエリをすべて手放す。
    void Release();

private:
    using Query = Microsoft::WRL::ComPtr<ID3D11Query>;
    struct Section {
        uint32_t name = 0;
        Query begin, end;
        bool ended = false;
    };
    struct Slot {
        Query disjoint, begin, end;
        std::vector<Section> sections;
        size_t used = 0;  // このフレームで使った sections の数
        uint64_t frame = 0;
        bool pending = false;  // GPU の結果を待っている
    };
    static constexpr size_t kSlots = 8;

    Query Make(D3D11_QUERY kind);
    bool Stamp(Query& q);
    void Collect();

    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
    Slot slots_[kSlots];
    size_t next_ = 0;
    Slot* open_ = nullptr;
};

class GpuScope {
public:
    explicit GpuScope(uint32_t name) : section_(GpuProfiler::Get().Begin(name)) {}
    ~GpuScope() { GpuProfiler::Get().End(section_); }
    GpuScope(const GpuScope&) = delete;
    GpuScope& operator=(const GpuScope&) = delete;

private:
    int section_;
};

// 描画の 1 パス: CPU の区切りと GPU の区切りを同じ名前で。
class PassScope {
public:
    explicit PassScope(uint32_t name) : cpu_(name), gpu_(name) {}

private:
    profile::Scope cpu_;
    GpuScope gpu_;
};

}  // namespace rm::platform
