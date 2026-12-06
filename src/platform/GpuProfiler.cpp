#include "platform/GpuProfiler.h"

#include "base/Profiler.h"

namespace rm::platform {

GpuProfiler& GpuProfiler::Get() {
    static GpuProfiler p;
    return p;
}

GpuProfiler::Query GpuProfiler::Make(D3D11_QUERY kind) {
    Query q;
    const D3D11_QUERY_DESC desc{kind, 0};
    if (device_) device_->CreateQuery(&desc, &q);
    return q;
}

bool GpuProfiler::Stamp(Query& q) {
    if (!q) q = Make(D3D11_QUERY_TIMESTAMP);
    if (!q) return false;
    context_->End(q.Get());  // (タイムスタンプは End だけ)
    return true;
}

void GpuProfiler::Release() {
    for (Slot& s : slots_) s = Slot{};
    open_ = nullptr;
    context_.Reset();
    device_.Reset();
    next_ = 0;
}

// 古い順に、結果が出ているフレームを読む (出ていなければそこで止める)。
void GpuProfiler::Collect() {
    for (size_t k = 0; k < kSlots; ++k) {
        Slot& s = slots_[(next_ + k) % kSlots];
        if (!s.pending) continue;
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT info{};
        if (context_->GetData(s.disjoint.Get(), &info, sizeof(info), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) return;
        UINT64 begin = 0, end = 0;
        const bool good = context_->GetData(s.begin.Get(), &begin, sizeof(begin), D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK &&
                          context_->GetData(s.end.Get(), &end, sizeof(end), D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK;
        s.pending = false;
        if (!good || info.Disjoint || info.Frequency == 0) continue;  // (クロックが変わった: このフレームは捨てる)
        const double toMs = 1000.0 / static_cast<double>(info.Frequency);
        std::vector<profile::GpuSample> out;
        out.reserve(s.used);
        for (size_t i = 0; i < s.used; ++i) {
            const Section& sec = s.sections[i];
            UINT64 a = 0, b = 0;
            if (!sec.ended || context_->GetData(sec.begin.Get(), &a, sizeof(a), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK ||
                context_->GetData(sec.end.Get(), &b, sizeof(b), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK || b < a || a < begin) {
                continue;
            }
            out.push_back({sec.name, static_cast<float>(static_cast<double>(a - begin) * toMs), static_cast<float>(static_cast<double>(b - a) * toMs)});
        }
        profile::AttachGpu(s.frame, end >= begin ? static_cast<float>(static_cast<double>(end - begin) * toMs) : -1.f, std::move(out));
    }
}

void GpuProfiler::BeginFrame(ID3D11Device* device, ID3D11DeviceContext* context, uint64_t frame) {
    if (open_) EndFrame();
    if (!device || !context) return;
    if (device_.Get() != device) {
        Release();
        device_ = device;
        context_ = context;
    }
    Collect();
    if (frame == 0) return;
    Slot& s = slots_[next_];
    if (s.pending) return;  // (GPU がずっと遅れている: このフレームは測らない)
    if (!s.disjoint) s.disjoint = Make(D3D11_QUERY_TIMESTAMP_DISJOINT);
    if (!s.disjoint) return;
    context_->Begin(s.disjoint.Get());
    if (!Stamp(s.begin)) {
        context_->End(s.disjoint.Get());
        return;
    }
    s.used = 0;
    s.frame = frame;
    open_ = &s;
}

void GpuProfiler::EndFrame() {
    if (!open_) return;
    Slot& s = *open_;
    open_ = nullptr;
    const bool stamped = Stamp(s.end);
    context_->End(s.disjoint.Get());
    s.pending = stamped;
    next_ = (next_ + 1) % kSlots;
}

int GpuProfiler::Begin(uint32_t name) {
    if (!open_) return -1;
    Slot& s = *open_;
    if (s.used >= 256) return -1;
    if (s.used == s.sections.size()) s.sections.emplace_back();
    Section& sec = s.sections[s.used];
    sec.name = name;
    sec.ended = false;
    if (!Stamp(sec.begin)) return -1;
    return static_cast<int>(s.used++);
}

void GpuProfiler::End(int section) {
    if (!open_ || section < 0 || static_cast<size_t>(section) >= open_->used) return;
    Section& sec = open_->sections[static_cast<size_t>(section)];
    sec.ended = Stamp(sec.end);
}

}  // namespace rm::platform
