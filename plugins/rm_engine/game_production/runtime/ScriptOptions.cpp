// スクリプトの API (RMOptions.h / RMOptionsAbi.h): 遊ぶ人の設定。RmApi::ctx はゲーム制作の ScriptWorld。

#include "rm_engine/game_production/runtime/ScriptOptions.h"

#include "rm_engine/game_production/runtime/sdk/RMOptionsAbi.h"

#include <algorithm>
#include <cstring>
#include <format>

namespace rm::game_production {

namespace {

ScriptWorld& World(void* ctx) { return *static_cast<ScriptWorld*>(ctx); }

uint32_t Copy(const std::string& s, char* buf, uint32_t cap) {
    if (buf && cap > 0) {
        const size_t n = std::min<size_t>(s.size(), cap - 1);
        std::memcpy(buf, s.data(), n);
        buf[n] = 0;
    }
    return static_cast<uint32_t>(s.size());
}

uint32_t Get(void* ctx, const char* group, const char* field, char* buf, uint32_t cap) {
    const auto v = World(ctx).options.Field(group ? group : "", field ? field : "");
    return Copy(v ? json::Write(*v, false) : std::string(), buf, cap);
}

int Set(void* ctx, const char* group, const char* field, const char* text) {
    ScriptWorld& w = World(ctx);
    const std::string g = group ? group : "", f = field ? field : "";
    const auto value = json::Parse(text ? text : "");
    const uint64_t before = w.options.Version();
    if (!value || !w.options.SetField(g, f, *value)) {
        w.TellOnce("options:" + g + "." + f, std::format("rm::Options: 遊ぶ人の設定に「{}」の「{}」がありません (プラグインが入っていないか、欄の名前が違います)", g, f));
        return 0;
    }
    if (w.options.Version() != before) TellOptionsChanged(w);
    return 1;
}

int Save(void* ctx) {
    ScriptWorld& w = World(ctx);
    std::string why;
    if (w.SaveOptions(&why)) return 1;
    if (w.log) w.log(1, std::format("rm::Options::Save: options.json を書けませんでした: {}", why));
    return 0;
}

int Reset(void* ctx, const char* group) {
    ScriptWorld& w = World(ctx);
    if (!w.options.Reset(group ? group : "")) return 0;
    TellOptionsChanged(w);
    return 1;
}

uint32_t ScreenSizes(void* ctx, int32_t* widths, int32_t* heights, uint32_t cap) {
    const ScriptWorld& w = World(ctx);
    const std::vector<ScreenSize> sizes = w.screenSizes ? w.screenSizes() : std::vector<ScreenSize>();
    for (uint32_t i = 0; widths && heights && i < cap && i < sizes.size(); ++i) {
        widths[i] = sizes[i].width;
        heights[i] = sizes[i].height;
    }
    return static_cast<uint32_t>(sizes.size());
}

constexpr RmOptionsApi kTable{&Get, &Set, &Save, &Reset, &ScreenSizes};

}  // namespace

const ScriptApiPart& ScriptOptionsPart() {
    static const ScriptApiPart part{RM_PART_OPTIONS, RM_PART_OPTIONS_VERSION, &kTable};
    return part;
}

void TellOptionsChanged(ScriptWorld& world) {
    for (const QueuedEvent& e : world.events) {
        if (e.name == "OptionsChanged") return;  // (1 フレームに 1 回)
    }
    QueuedEvent q;
    q.name = "OptionsChanged";
    world.events.push_back(std::move(q));
}

}  // namespace rm::game_production
