#include "rm_engine/game_production/runtime/DisplayOptions.h"

#include "rm_engine/game_production/runtime/PlayerOptions.h"

#include <algorithm>

namespace rm::game_production {

const PlayerOptionGroup& DisplayPlayerOptions() {
    static const PlayerOptionGroup kGroup{kDisplayOptionGroup, &reflect::TypeOf<DisplayOptions>, [](const GameSettings& s) -> const void* {
        thread_local DisplayOptions d;  // (PlayerOptions がすぐ写す)
        d = DisplayDefaultsOf(s);
        return &d;
    }};
    return kGroup;
}

DisplayOptions DisplayDefaultsOf(const GameSettings& settings) {
    DisplayOptions o;
    o.mode = settings.display.mode;
    o.width = settings.display.width;
    o.height = settings.display.height;
    o.vsync = settings.display.vsync;
    o.targetFps = settings.targetFps;
    return o;
}

DisplayOptions DisplayOf(const GameSettings& settings, const PlayerOptions* options) {
    const DisplayOptions* o = options ? options->Get<DisplayOptions>() : nullptr;
    return o ? *o : DisplayDefaultsOf(settings);
}

ScreenMode ToggledMode(ScreenMode now, ScreenMode cover) {
    if (now != ScreenMode::Windowed) return ScreenMode::Windowed;
    return cover == ScreenMode::Windowed ? ScreenMode::Fullscreen : cover;
}

std::vector<ScreenSize> WindowSizes(Vec2 room, const DisplaySettings& game) {
    constexpr ScreenSize kCommon[] = {{640, 360},   {960, 540},   {1280, 720},  {1366, 768}, {1600, 900},
                                      {1920, 1080}, {2560, 1440}, {3200, 1800}, {3840, 2160}};
    std::vector<ScreenSize> out{{game.width, game.height}};
    for (const ScreenSize& s : kCommon) {
        if (static_cast<float>(s.width) <= room.x && static_cast<float>(s.height) <= room.y && s != out.front()) out.push_back(s);
    }
    std::sort(out.begin(), out.end(), [](const ScreenSize& a, const ScreenSize& b) {
        return a.width != b.width ? a.width < b.width : a.height < b.height;
    });
    return out;
}

}  // namespace rm::game_production
