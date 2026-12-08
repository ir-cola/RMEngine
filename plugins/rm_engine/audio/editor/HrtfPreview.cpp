#include "rm_engine/audio/editor/HrtfPreview.h"

#include "base/Log.h"
#include "base/Utf.h"
#include "core/reflect/Data.h"
#include "editor/inspector/Inspector.h"
#include "editor/lang/Lang.h"
#include "editor/project/Project.h"
#include "editor/widgets/Theme.h"
#include "editor/widgets/Widgets.h"
#include "rm_engine/audio/editor/HrtfPad.h"
#include "rm_engine/audio/editor/Preview.h"
#include "rm_engine/audio/runtime/AudioEngine.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rm::audio {

namespace {

namespace w = editor::w;
namespace theme = editor::theme;
using editor::Tr;
using editor::TrF;
using ui::Rect;

constexpr float kRow = 26;
constexpr float kFaderW = 30;
// 試しの音の距離の小さくなり方: 1 m まではそのまま、30 m で 0 へ (対数)。円の縁 (10 m) で約 -10 dB: 動かしても急に消えない。
constexpr float kMinDistance = 1.f, kMaxDistance = 30.f;

// 方位の 8 つの言葉 (AzimuthOctant の順)。
std::wstring AzimuthWord(float azimuth) {
    static constexpr std::array<const wchar_t*, 8> kWords{editor::TrKey(L"前"),    editor::TrKey(L"右前"), editor::TrKey(L"右"),
                                                          editor::TrKey(L"右後ろ"), editor::TrKey(L"後ろ"), editor::TrKey(L"左後ろ"),
                                                          editor::TrKey(L"左"),    editor::TrKey(L"左前")};
    return Tr(kWords[static_cast<size_t>(AzimuthOctant(azimuth))]);
}

std::wstring ElevationWord(float elevation) {
    const int e = static_cast<int>(std::lround(elevation));
    if (e == 0) return Tr(L"水平");
    return e > 0 ? TrF(L"上 {}°", e) : TrF(L"下 {}°", -e);
}

}  // namespace

struct HrtfPreview::Impl {
    HrtfPreviewChoice choice;
    editor::inspector::State inspector;
    std::filesystem::path project;  // 最後に描いたプロジェクト (変わったら止めて、選んだ音を忘れる)
    Vec2 pad = DirectionToPad(0.f, kPadStartDistance);
    float elevation = 0;
    bool hrtf = true;          // 「立体音響」(false: 左右だけ)
    bool want = false;         // ▶ を押した (■ まで、終わるたびにまた鳴らす)
    AudioEngine::VoiceId voice = 0;
    // 鳴らし始める前のエンジンの立体音響の設定 (止めると戻す)。
    bool saved = false;
    HrtfMode savedMode = HrtfMode::Auto;
    int savedMax = 32;

    Vec3 Position() const {
        const PadDirection d = PadToDirection(pad);
        return PreviewSourcePosition(d.azimuth, elevation, d.distance);
    }

    void ApplyMode(AudioEngine& engine) {
        if (!saved) {
            const AudioEngine::HrtfStatus now = engine.Hrtf();
            savedMode = now.mode;
            savedMax = now.maxVoices;
            saved = true;
        }
        engine.SetHrtf(hrtf ? HrtfMode::On : HrtfMode::Off, savedMax);
    }

    // 選んだ音を 1 回鳴らす (終わったら Draw がまた鳴らす)。鳴らせない: false。
    bool PlayOnce(editor::SoftwareHost& host) {
        const std::filesystem::path file = choice.sound.Empty() ? std::filesystem::path() : host.AssetFile(choice.sound);
        if (file.empty()) return false;
        const std::optional<SoundSource> sound = PreviewSoundOf(file);
        if (!sound) return false;
        AudioEngine& engine = PreviewEngine();
        ApplyMode(engine);
        engine.SetListener({0, 0, 0}, {0, 0, 1}, {0, 1, 0});
        PlayParams params;
        params.spatial = true;
        params.hrtf = true;
        params.position = Position();
        params.minDistance = kMinDistance;
        params.maxDistance = kMaxDistance;
        params.rolloff = Rolloff::Logarithmic;
        params.loop = false;  // (ループは Draw が鳴らし直す: パネルが見えない間は続けない)
        voice = engine.Play(*sound, params);
        return voice != 0;
    }

    void Stop() {
        want = false;
        AudioEngine* engine = voice != 0 || saved ? &PreviewEngine() : nullptr;
        if (engine && voice != 0) engine->Stop(voice);
        voice = 0;
        if (engine && saved) engine->SetHrtf(savedMode, savedMax);  // (比べるために変えた設定を戻す)
        saved = false;
    }
};

HrtfPreview::HrtfPreview() : impl_(std::make_unique<Impl>()) {}

HrtfPreview::~HrtfPreview() { Stop(); }

void HrtfPreview::Stop() { impl_->Stop(); }

bool HrtfPreview::Playing() const { return impl_->want; }

bool HrtfPreview::Draw(ui::Context& c, const Rect& r, editor::SoftwareHost& host, bool gamePlaying) {
    Impl& m = *impl_;
    // プロジェクトが変わった: 止めて、選んだ音 (前のプロジェクトのアセット) を忘れる。
    if (const std::filesystem::path now = host.GetProject().file; now != m.project) {
        m.Stop();
        m.choice = {};
        m.project = now;
    }
    if (gamePlaying && m.want) m.Stop();

    AudioEngine& engine = PreviewEngine();
    StepPreviewEngine();
    if (m.want) {
        if (m.voice != 0 && !engine.IsPlaying(m.voice)) {
            if (engine.Voices() > 0) {
                m.Stop();  // (アセット パネルで別の音を試した: そちらに譲る)
            } else {
                m.voice = 0;  // (1 回鳴り終わった: また鳴らす)
            }
        }
        if (m.want && m.voice == 0 && !m.PlayOnce(host)) m.Stop();
        if (m.want) c.RequestAnimation();
    }

    bool close = false;
    // 見出しと ×。
    ui::TextStyle head;
    head.color = theme::Text;
    head.bold = true;
    head.v = ui::VAlign::Center;
    c.P().Text({r.x, r.y, std::max(0.f, r.w - kRow - 4), kRow}, Tr(L"立体音響の試し聞き"), head);
    const Rect closeR{r.Right() - kRow, r.y, kRow, kRow};
    if (w::IconButton(c, "hrtf_preview.close", closeR, w::Icon::Close)) close = true;
    if (c.IsHovered(closeR)) w::Tooltip(c, Tr(L"試し聞きを閉じる (鳴っていれば止めます)"));

    // 円と上下のつまみ。
    const float bodyY = r.y + kRow + 4;
    const float bodyH = std::max(0.f, r.Bottom() - bodyY);
    const float padSize = std::min(bodyH, std::min(180.f, std::max(0.f, r.w * 0.45f)));
    const Rect padR{r.x, bodyY, padSize, padSize};
    static constexpr std::array<float, 3> kRings{0.25f, 0.5f, 0.75f};
    const w::DirectionPadResult pr = w::DirectionPad(c, "hrtf_preview.pad", padR, m.pad, kRings);
    bool moved = pr.changed;
    if (pr.reset) {
        m.pad = DirectionToPad(0.f, PadToDirection(m.pad).distance);
        moved = true;
    }
    if (c.IsHovered(padR) && !pr.held) {
        w::Tooltip(c, Tr(L"上から見た頭のまわり (上が前)。点をドラッグ: 音の向きと距離 (輪は 2.5 m ごと、縁が 10 m)。ダブルクリック: 前へ"));
    }
    const Rect faderR{padR.Right() + 4, bodyY, kFaderW, padSize};
    if (faderR.h >= 40) {
        float pos = ElevationToPosition(m.elevation);
        std::vector<float> ticks;
        for (const float e : {kElevationMin, kElevationMeasuredMin, 0.f, 45.f, kElevationMax}) ticks.push_back(ElevationToPosition(e));
        const w::FaderResult fr = w::VFader(c, "hrtf_preview.elevation", faderR, pos, ticks, ElevationToPosition(0.f));
        if (fr.reset) {
            m.elevation = 0;
            moved = true;
        } else if (fr.changed) {
            m.elevation = PositionToElevation(pos);
            moved = true;
        }
        if (faderR.Contains(c.In().mouseX, c.In().mouseY) && !fr.held) {
            w::Tooltip(c, Tr(L"上下 (仰角)。上へドラッグで頭の上、下へで足もと。測ってあるのは -40° から真上まで (それより下は -40° の音)。ダブルクリック: 水平"));
        }
    }
    if (moved && m.voice != 0) engine.SetPosition(m.voice, m.Position());

    // 右の列: 音・▶ ■・比べる・向き・状態・使い方。
    const float x = faderR.Right() + 12;
    const float colW = std::max(0.f, r.Right() - x);
    if (colW < 120) return close;
    float y = bodyY;
    {
        editor::inspector::Block b;
        b.type = &reflect::TypeOf<HrtfPreviewChoice>();
        b.object = &m.choice;
        std::vector<editor::inspector::Block> blocks;
        blocks.push_back(std::move(b));
        editor::inspector::Refs refs;
        host.FillInspectorRefs(refs);
        const float h = std::max(kRow + 4, m.inspector.contentHeight + 4);
        if (const auto edit = editor::inspector::Draw(c, m.inspector, {x, y, colW, h}, blocks, {}, {}, &refs)) {
            // (選んだ音はこの道具の中だけ: ファイルにも Undo にも入れない)
            const reflect::PathTarget pt = reflect::Resolve(reflect::TypeOf<HrtfPreviewChoice>(), &m.choice, nullptr, edit->path);
            if (pt.field) reflect::LoadField(*pt.field, pt.owner, edit->after, nullptr, nullptr);
            if (m.want) {  // (鳴っている間に変えた: 新しい音で)
                engine.Stop(m.voice);
                m.voice = 0;
            }
            c.RequestRedraw();
        }
        y += h + 4;
    }
    {
        const bool canPlay = !gamePlaying && !m.choice.sound.Empty();
        const Rect playR{x, y, kRow, kRow};
        if (w::IconToggle(c, "hrtf_preview.play", playR, w::Icon::Play, m.want, canPlay,
                          gamePlaying ? Tr(L"Play 中は使えません (ゲームの音と混ざるため)") : canPlay ? Tr(L"鳴らす (くり返し)") : Tr(L"先に音を選びます"))) {
            if (!m.want) {
                m.want = true;
                if (!m.PlayOnce(host)) m.Stop();
            }
        }
        const Rect stopR{x + kRow + 2, y, kRow, kRow};
        if (w::IconToggle(c, "hrtf_preview.stop", stopR, w::Icon::Stop, false, m.want, Tr(L"止める"))) m.Stop();
        const std::array<std::wstring, 2> labelText{Tr(L"立体音響"), Tr(L"左右だけ")};
        const std::array<std::wstring_view, 2> labels{labelText[0], labelText[1]};
        const std::array<std::wstring, 2> tipText{Tr(L"HRTF を掛けます (上下・前後も分かる)"), Tr(L"左右に振るだけ (立体音響を使わないときの音)")};
        const std::array<std::wstring_view, 2> tips{tipText[0], tipText[1]};
        const float segW = w::SegmentedWidth(c, labels);
        const float segX = stopR.Right() + 10;
        if (segX + segW <= r.Right() + 0.5f) {
            const int picked = w::Segmented(c, "hrtf_preview.mode", {segX, y, segW, kRow}, labels, m.hrtf ? 0 : 1, tips);
            if (picked >= 0 && (picked == 0) != m.hrtf) {
                m.hrtf = picked == 0;
                if (m.want) m.ApplyMode(engine);
            }
        }
        y += kRow + 6;
    }
    ui::TextStyle ts;
    ts.color = theme::TextDim;
    ts.v = ui::VAlign::Center;
    {
        const PadDirection d = PadToDirection(m.pad);
        const int az = static_cast<int>(std::lround(std::fabs(d.azimuth)));
        std::wstring line = TrF(L"{} {}° ・ {} ・ {:.1f} m", AzimuthWord(d.azimuth), az, ElevationWord(m.elevation), d.distance);
        if (m.elevation < kElevationMeasuredMin) line += L" " + Tr(L"(-40° より下は -40° の音)");
        c.P().Text({x, y, colW, 20}, line, ts);
        y += 22;
    }
    {
        const AudioEngine::HrtfStatus st = engine.Hrtf();
        const auto yes = [](bool v) { return v ? Tr(L"はい") : Tr(L"いいえ"); };
        std::wstring line;
        if (!engine.HasDevice()) {
            line = Tr(L"音を出す装置がありません (音は出ません)");
        } else {
            line = TrF(L"ヘッドホン: {} ・ 掛けている: {}", yes(st.headphones), yes(st.active));
            if (st.outChannels != 2) line += L" " + TrF(L"(出す先が {} チャンネル: 立体音響は 2 チャンネルのときだけ)", st.outChannels);
        }
        ui::TextStyle status = ts;
        status.color = !engine.HasDevice() ? theme::Warn : theme::TextDim;
        c.P().Text({x, y, colW, 20}, line, status);
        y += 24;
    }
    if (r.Bottom() - y >= 16) {
        ui::TextStyle note;
        note.color = theme::TextFaint;
        note.size = 11;
        note.wrap = true;
        note.v = ui::VAlign::Top;
        c.P().Text({x, y, colW, r.Bottom() - y},
                   Tr(L"ヘッドホンで聞きます (スピーカーでは前後・上下は分かりません)。Play しなくても鳴ります (エディターの音。ゲームの設定は変えません)。聞く人は真ん中で前を向いています"),
                   note);
    }
    return close;
}

}  // namespace rm::audio
