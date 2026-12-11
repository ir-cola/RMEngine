#include "rm_engine/game_x_audio/editor/AudioInspector.h"

#include "base/Utf.h"
#include "editor/lang/Lang.h"
#include "editor/widgets/Theme.h"
#include "editor/widgets/Widgets.h"
#include "rm_engine/audio/editor/CurveEdit.h"
#include "rm_engine/audio/runtime/Mixer.h"
#include "rm_engine/game_x_audio/editor/MixerPanel.h"
#include "rm_engine/game_x_audio/runtime/AudioSource.h"
#include "rm_engine/game_x_audio/runtime/AudioZone.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <span>
#include <vector>

namespace rm::game_x_audio {

namespace {

namespace w = editor::w;
namespace theme = editor::theme;
using editor::Tr;
using editor::TrF;
using ui::Rect;

constexpr float kRow = 26;          // 1 行 (ミキサーのパネルと同じ)
constexpr float kRowBlock = kRow + 4;
constexpr float kCaptionH = 24;     // 曲線の上の行 (見出しと「形を戻す」)
constexpr float kCurveH = 150;      // 曲線の図
constexpr float kAxisH = 16;        // 図の下の距離の数
constexpr float kCurveBlock = 6 + kCaptionH + kCurveH + kAxisH;

// 最後に描いた音源の段が曲線を見せたか (段の高さは部品を知らずに聞かれる: 前のフレームのもので答え、変わったら描き直す)。
bool& CurveShown() {
    static bool shown = false;
    return shown;
}

bool WantsCurve(const AudioSource& s) { return s.spatial && s.rolloff == audio::Rolloff::Custom; }

// 曲線 `curve` を持つ音源の、欄 curve の JSON (Undo の値)。
json::Value CurveJson(const AudioSource& src, std::vector<audio::CurvePoint> curve) {
    const reflect::TypeDesc& type = reflect::TypeOf<AudioSource>();
    const auto f = FieldIndexOf(type, "curve");
    if (!f) return {};
    AudioSource copy = src;
    copy.curve = std::move(curve);
    return reflect::SaveField(type.fields[*f], &copy, nullptr);
}

void SetCurve(const game_production::ComponentPanelHost& h, int entity, const AudioSource& src, std::vector<audio::CurvePoint> curve,
              std::string label, uint64_t merge) {
    json::Value before = CurveJson(src, src.curve);
    json::Value after = CurveJson(src, std::move(curve));
    SetComponentField<AudioSource>(h, entity, h.nth, "curve", std::move(before), std::move(after), std::move(label), merge);
}

// 距離の曲線の欄 (r: 見出しの行から距離の数の行まで)。
void DrawCurve(ui::Context& c, const Rect& r, const game_production::ComponentPanelHost& h, int entity, const AudioSource& src) {
    ui::TextStyle ts;
    ts.color = theme::TextDim;
    ts.v = ui::VAlign::Center;
    const Rect caption{r.x, r.y, r.w, kCaptionH};
    const std::wstring reset = Tr(L"形を戻す");
    const float resetW = w::ButtonWidth(c, reset);
    const Rect headR{caption.x, caption.y, caption.w - resetW - 8, caption.h};
    c.P().Text(headR, Tr(L"距離の曲線"), ts);
    if (c.IsHovered(headR)) {
        w::Tooltip(c, Tr(L"横が距離 (0 から聞こえなくなる距離まで)、縦が音の大きさ。点をドラッグ・何も無い所をダブルクリックで足す・点を右クリックで消す。薄い線は「現実」の形、縦の線はそのままの大きさの距離"));
    }
    if (w::Button(c, "audio_source.curve.reset", {caption.Right() - resetW, caption.y, resetW, caption.h - 2}, reset, w::ButtonKind::Secondary,
                  !src.curve.empty())) {
        SetCurve(h, entity, src, {}, "距離の曲線を戻す", 0);
    }
    if (c.IsHovered({caption.Right() - resetW, caption.y, resetW, caption.h})) w::Tooltip(c, Tr(L"曲線を「現実」と同じ形に戻します"));

    const float minD = src.minDistance, maxD = src.maxDistance;
    const std::vector<audio::CurvePoint> points = audio::EditableCurve(src.curve, minD, maxD);
    std::vector<Vec2> dots;
    for (const audio::CurvePoint& p : points) dots.push_back({p.distance, p.volume});
    const std::vector<Vec2> line = audio::RolloffLine(audio::Rolloff::Custom, minD, maxD, src.curve);
    const std::vector<Vec2> real = audio::RolloffLine(audio::Rolloff::Inverse, minD, maxD, {});
    std::vector<float> guides;
    if (maxD > 0 && minD > 0 && minD < maxD) guides.push_back(minD / maxD);
    const Rect plot{r.x, caption.Bottom(), r.w, kCurveH};
    const std::string key = std::format("audio_source.curve.{}", h.nth);
    const w::CurveEditResult res = w::CurveEditor(c, key, plot, dots, line, real, guides);
    // ドラッグ 1 回 = Undo の 1 件 (押し始めるたびに新しい鍵)。
    static uint64_t gesture = 0;
    if (res.pressed) ++gesture;
    if (res.dragged >= 0) {
        std::vector<audio::CurvePoint> next = points;
        if (audio::MoveCurvePoint(next, static_cast<size_t>(res.dragged), {res.to.x, res.to.y})) {
            const uint64_t merge = 0xC0C0A11D00000000ull ^ (gesture * 0x9E3779B97F4A7C15ull);
            SetCurve(h, entity, src, std::move(next), "距離の曲線の点を動かす", merge == 0 ? 1 : merge);
        }
    } else if (res.removed >= 0) {
        std::vector<audio::CurvePoint> next = points;
        if (audio::RemoveCurvePoint(next, static_cast<size_t>(res.removed))) SetCurve(h, entity, src, std::move(next), "距離の曲線の点を消す", 0);
    } else if (res.added) {
        std::vector<audio::CurvePoint> next = points;
        audio::InsertCurvePoint(next, {res.at.x, res.at.y});
        SetCurve(h, entity, src, std::move(next), "距離の曲線に点を足す", 0);
    }
    // 図の下: 距離の数 (0 と聞こえなくなる距離)。数だけなので訳さない。
    ui::TextStyle axis;
    axis.size = 11;
    axis.color = theme::TextFaint;
    axis.v = ui::VAlign::Center;
    const Rect axisR{plot.x + 8, plot.Bottom(), plot.w - 16, kAxisH};
    c.P().Text(axisR, L"0", axis);
    axis.h = ui::HAlign::Right;
    c.P().Text(axisR, std::format(L"{:g}", std::isfinite(maxD) ? maxD : 0.f), axis);
}

// 音の環境の「スナップショット」の選び。
struct ZonePicker {
    w::Popup menu;
    std::vector<w::Action> actions;
};
ZonePicker& Zones() {
    static ZonePicker p;
    return p;
}

void SetZoneSnapshot(const game_production::ComponentPanelHost& h, int entity, size_t nth, const std::string& id) {
    const AudioZone* zone = h.scene ? ComponentOn<AudioZone>(*h.scene, entity, nth) : nullptr;
    if (!zone) return;
    SetComponentField<AudioZone>(h, entity, nth, "snapshot", json::Value(zone->snapshot), json::Value(id), "音の環境のスナップショットを変える");
}

}  // namespace

std::optional<size_t> FieldIndexOf(const reflect::TypeDesc& type, std::string_view name) {
    for (size_t i = 0; i < type.fields.size(); ++i) {
        if (std::string_view(type.fields[i].name) == name) return i;
    }
    return std::nullopt;
}

float SourcePanelHeight(ui::Context& c, float width) { return SourceBusPanelHeight(c, width) + (CurveShown() ? kCurveBlock : 0.f); }

void DrawSourcePanel(ui::Context& c, const ui::Rect& r, const game_production::ComponentPanelHost& h, int entity) {
    if (!h.host || !h.scene) return;
    const AudioSource* src = ComponentOn<AudioSource>(*h.scene, entity, h.nth);
    if (!src) return;
    const bool want = WantsCurve(*src);
    if (want != CurveShown()) {
        CurveShown() = want;
        h.host->Redraw();  // (段の高さが変わる: 次のフレームで)
    }
    const float busH = SourceBusPanelHeight(c, r.w);
    // 曲線を先に描く: バスの選び (上の行) のメニューは下へ開くので、後に描いてその上に出す。
    if (want && r.h >= busH + kCurveBlock - 0.5f) DrawCurve(c, {r.x, r.y + busH + 6, r.w, kCaptionH + kCurveH + kAxisH}, h, entity, *src);
    DrawSourceBusPanel(c, {r.x, r.y, r.w, busH}, h, entity);
}

float ZonePanelHeight(ui::Context& c, float width) {
    (void)c, (void)width;
    return kRowBlock;
}

void DrawZonePanel(ui::Context& c, const ui::Rect& r, const game_production::ComponentPanelHost& h, int entity) {
    if (!h.host || !h.scene) return;
    const AudioZone* zone = ComponentOn<AudioZone>(*h.scene, entity, h.nth);
    if (!zone) return;
    const audio::Mixer& mixer = CurrentMixer(*h.host);
    ui::TextStyle ts;
    ts.color = theme::TextDim;
    ts.v = ui::VAlign::Center;
    const float labelW = std::floor(std::min(160.f, r.w * 0.4f));
    const Rect labelR{r.x, r.y, labelW - 6, kRow};
    c.P().Text(labelR, Tr(L"スナップショット"), ts);
    if (c.IsHovered(labelR)) {
        w::Tooltip(c, Tr(L"ゲームのカメラがこの範囲の中にいる間に掛ける、ミキサーのスナップショット (ゲームの設定の「ミキサー」のもの。ミキサーのパネルで作ります)"));
    }
    const audio::MixerSnapshot* now = audio::FindSnapshot(mixer, zone->snapshot);
    const std::wstring shown = zone->snapshot.empty() ? Tr(L"(なし)")
                               : now                  ? Utf8ToWide(now->name)
                                                      : TrF(L"{} (ミキサーにありません)", Utf8ToWide(zone->snapshot));
    const Rect box{r.x + labelW, r.y + 1, r.w - labelW, kRow - 2};
    ZonePicker& pick = Zones();
    if (w::ComboBox(c, std::format("audio_zone.snapshot.{}", h.nth), box, shown).clicked) {
        pick.actions.clear();
        const std::string current = zone->snapshot;
        const size_t nth = h.nth;
        w::Action none;
        none.label = (current.empty() ? L"✓ " : L"") + Tr(L"(なし)");
        none.run = [h, entity, nth] { SetZoneSnapshot(h, entity, nth, {}); };
        pick.actions.push_back(none);
        w::Action sep;
        sep.separator = true;
        pick.actions.push_back(sep);
        for (const audio::MixerSnapshot& s : mixer.snapshots) {
            w::Action a;
            a.label = (now && now->id == s.id ? L"✓ " : L"") + Utf8ToWide(s.name);
            a.run = [h, entity, nth, id = s.id] { SetZoneSnapshot(h, entity, nth, id); };
            pick.actions.push_back(a);
        }
        if (mixer.snapshots.empty()) {
            w::Action empty;
            empty.label = Tr(L"(ミキサーにスナップショットがありません。ミキサーのパネルで足します)");
            empty.enabled = false;
            empty.run = [] {};
            pick.actions.push_back(empty);
        }
        pick.menu.OpenAt(box.x, box.Bottom());
    }
    w::ActionMenu(c, pick.menu, pick.actions);
}

}  // namespace rm::game_x_audio
