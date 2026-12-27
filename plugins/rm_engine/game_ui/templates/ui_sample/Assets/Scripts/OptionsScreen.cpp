#include "OptionsScreen.h"

#include "OptionsRow.h"
#include "RMUI.h"

#include <algorithm>
#include <cstdio>
#include <vector>

namespace {

constexpr char kSound[] = "accessibility";  // 音量の組 (プラグイン「アクセシビリティ」)
constexpr int kFps[] = {30, 60, 120, 144, 240};
constexpr int kScales[] = {50, 67, 75, 100};

// 表の中で、now 以下で一番大きい値から step 個となりの値 (端で止まる)。
template <int N>
int Neighbor(const int (&list)[N], int now, int step) {
    int at = 0;
    while (at + 1 < N && list[at + 1] <= now) ++at;
    return list[std::clamp(at + step, 0, N - 1)];
}

const char* VolumeField(OptionsItem item) {
    return item == OptionsItem::VolumeMaster ? "volumeMaster" : item == OptionsItem::VolumeMusic ? "volumeMusic" : "volumeEffects";
}

const char* ModeName(rm::WindowMode mode) {
    return mode == rm::WindowMode::Fullscreen ? "フルスクリーン" : mode == rm::WindowMode::Borderless ? "枠なしの全画面" : "ウィンドウ";
}

// 行に出す今の値。
std::string ValueText(OptionsItem item) {
    char buf[64];
    switch (item) {
        case OptionsItem::Mode: return ModeName(rm::Options::GetWindowMode());
        case OptionsItem::Size: {
            if (rm::Options::GetWindowMode() != rm::WindowMode::Windowed) return "画面いっぱい";
            const rm::ScreenSize s = rm::Options::Resolution();
            std::snprintf(buf, sizeof(buf), "%d × %d", s.width, s.height);
            return buf;
        }
        case OptionsItem::VSync: return rm::Options::VSync() ? "オン" : "オフ";
        case OptionsItem::TargetFps:
            if (rm::Options::VSync()) return "画面に合わせる";
            std::snprintf(buf, sizeof(buf), "%d", rm::Options::TargetFps());
            return buf;
        case OptionsItem::RenderScale: {
            const int scale = rm::Options::RenderScale();
            if (scale < 0) return "3D のゲームだけ";
            std::snprintf(buf, sizeof(buf), "%d%%", scale);
            return buf;
        }
        default: {
            const double v = rm::Options::Number(kSound, VolumeField(item), -1);
            if (v < 0) return "—";  // (プラグイン「アクセシビリティ」が無い)
            std::snprintf(buf, sizeof(buf), "%.0f%%", v);
            return buf;
        }
    }
}

void ShowRows(rm::Entity e) {
    for (const rm::Entity& c : e.Children()) {
        if (const OptionsRow* row = c.Get<OptionsRow>()) {
            const rm::Entity value = c.FindChild("値");
            const std::string text = ValueText(row->item);
            if (value.Valid() && rm::UI::Text(value) != text) rm::UI::SetText(value, text);
        }
        ShowRows(c);
    }
}

void SetShape(rm::WindowMode mode, rm::ScreenSize size) {
    rm::Options::SetWindowMode(mode);
    rm::Options::SetResolution(size.width, size.height);
}

}  // namespace

void OptionsScreen::BeginPlay(rm::Entity self) {
    left = 0;
    testStep = 0;
    ShowRows(self);
}

void OptionsScreen::EndPlay(rm::Entity self) {
    (void)self;
    if (left > 0) Revert();  // (答える前に画面を出た)
}

void OptionsScreen::Tick(rm::Entity self, float dt) {
    (void)dt;
    if (selfTest) SelfTest();
    if (left > 0) {
        left -= rm::UnscaledDeltaTime();  // (ポーズで時間の倍率が 0 でも数える)
        if (left <= 0) {
            Revert();
        } else if (const rm::Entity t(confirmText); t.Valid()) {
            char buf[128];
            std::snprintf(buf, sizeof(buf), "この表示のままにしますか？\nあと %d 秒で元に戻します", static_cast<int>(left + 0.99f));
            rm::UI::SetText(t, buf);
        }
    }
    ShowRows(self);
}

void OptionsScreen::Change(OptionsItem item, int step, rm::Entity button) {
    if (left > 0) return;  // (先に答える)
    const rm::WindowMode mode = rm::Options::GetWindowMode();
    const rm::ScreenSize size = rm::Options::Resolution();
    switch (item) {
        case OptionsItem::Mode: Ask(static_cast<rm::WindowMode>((static_cast<int>(mode) + step + 3) % 3), size, button); break;
        case OptionsItem::Size: {
            if (mode != rm::WindowMode::Windowed) return;
            const std::vector<rm::ScreenSize> sizes = rm::Options::Resolutions();
            if (sizes.empty()) return;
            const auto at = std::find(sizes.begin(), sizes.end(), size);
            const int now = at == sizes.end() ? 0 : static_cast<int>(at - sizes.begin());
            const int next = std::clamp(now + step, 0, static_cast<int>(sizes.size()) - 1);
            if (sizes[static_cast<size_t>(next)] != size) Ask(mode, sizes[static_cast<size_t>(next)], button);
            break;
        }
        case OptionsItem::VSync: rm::Options::SetVSync(!rm::Options::VSync()); break;
        case OptionsItem::TargetFps: {
            if (rm::Options::VSync()) return;
            rm::Options::SetTargetFps(Neighbor(kFps, rm::Options::TargetFps(), step));
            break;
        }
        case OptionsItem::RenderScale:
            if (const int scale = rm::Options::RenderScale(); scale >= 0) rm::Options::SetRenderScale(Neighbor(kScales, scale, step));
            break;
        default: {
            const double v = rm::Options::Number(kSound, VolumeField(item), -1);
            if (v >= 0) rm::Options::SetNumber(kSound, VolumeField(item), std::clamp(v + step * 10, 0.0, 100.0));
            break;
        }
    }
}

// 表示を変えて「このままにしますか？」を出す。
void OptionsScreen::Ask(rm::WindowMode mode, rm::ScreenSize size, rm::Entity button) {
    const rm::ScreenSize before = rm::Options::Resolution();
    beforeMode = static_cast<int>(rm::Options::GetWindowMode());
    beforeWidth = before.width;
    beforeHeight = before.height;
    chosen = button.id;
    left = revertSeconds;
    SetShape(mode, size);
    if (const rm::Entity c(confirm); c.Valid()) c.SetActive(true);
    if (const rm::Entity b(confirmButton); b.Valid()) rm::UI::Focus(b);
}

void OptionsScreen::CloseAsk() {
    left = 0;
    if (const rm::Entity c(confirm); c.Valid()) c.SetActive(false);
    if (const rm::Entity b(chosen); b.Valid()) rm::UI::Focus(b);
}

void OptionsScreen::Keep() {
    if (left <= 0) return;
    CloseAsk();
    rm::Options::Save();
}

void OptionsScreen::Revert() {
    SetShape(static_cast<rm::WindowMode>(beforeMode), {beforeWidth, beforeHeight});
    CloseAsk();
    if (const rm::Entity h(hint); h.Valid()) rm::UI::SetText(h, "元の表示に戻しました");
}

void OptionsScreen::Defaults(rm::Entity button) {
    if (left > 0) return;
    const rm::WindowMode mode = rm::Options::GetWindowMode();
    const rm::ScreenSize size = rm::Options::Resolution();
    rm::Options::Reset();  // (この画面に無い設定も、全部ゲームの既定に)
    const rm::WindowMode newMode = rm::Options::GetWindowMode();
    const rm::ScreenSize newSize = rm::Options::Resolution();
    if (newMode != mode || newSize != size) {
        SetShape(mode, size);  // (前の形を覚えさせてから変える)
        Ask(newMode, newSize, button);
    }
    if (const rm::Entity h(hint); h.Valid()) rm::UI::SetText(h, "全部の設定をゲームの既定に戻しました");
}

void OptionsScreen::Back() {
    if (left > 0) return;
    if (!rm::Options::Save()) rm::Log::Warn("設定の画面の見本: 設定を保存できませんでした");
    rm::Game::LoadScene(back);
}

// 書き出しの確かめ (自動で試す): 表示のしかたを次に変える → 答えないまま時間が来た → 元に戻る → 垂直同期・大きさの一覧も見る。
void OptionsScreen::SelfTest() {
    ++testStep;
    if (testStep == 1) {
        Change(OptionsItem::Mode, 1, rm::Entity());
        rm::Log::Info(std::string("設定の画面の見本: ") + ModeName(static_cast<rm::WindowMode>(beforeMode)) + " → " + ModeName(rm::Options::GetWindowMode()));
    } else if (testStep == 2) {
        left = 0.000001f;  // (このフレームで時間が来る)
    } else if (testStep == 3) {
        const bool back2 = left == 0 && static_cast<int>(rm::Options::GetWindowMode()) == beforeMode;
        const bool sizes = !rm::Options::Resolutions().empty();
        rm::Log::Info(back2 && sizes ? "設定の画面の見本: 試しました (OK)" : "設定の画面の見本: 試したら違いました");
    }
}
