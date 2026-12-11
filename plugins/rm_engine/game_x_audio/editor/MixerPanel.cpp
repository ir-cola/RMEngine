#include "rm_engine/game_x_audio/editor/MixerPanel.h"

#include "base/Log.h"
#include "base/Utf.h"
#include "core/reflect/Data.h"
#include "core/reflect/FieldCommand.h"
#include "editor/assets/AssetContentCommand.h"
#include "editor/lang/Lang.h"
#include "editor/project/Project.h"
#include "editor/widgets/Theme.h"
#include "editor/widgets/Widgets.h"
#include "platform/Shell.h"
#include "rm_engine/audio/editor/HrtfPreview.h"
#include "rm_engine/audio/editor/MixerEdit.h"
#include "rm_engine/audio/editor/MixerFileType.h"
#include "rm_engine/audio/runtime/Effect.h"
#include "rm_engine/audio/runtime/dsp/Pitch.h"
#include "rm_engine/game_production/runtime/GameSettings.h"
#include "rm_engine/game_x_audio/editor/AudioInspector.h"
#include "rm_engine/game_x_audio/runtime/AudioSource.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <format>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rm::game_x_audio {

namespace {

namespace fs = std::filesystem;
namespace w = editor::w;
namespace theme = editor::theme;
using audio::EffectKind;
using audio::EffectParam;
using audio::EffectParamType;
using audio::EffectSlot;
using audio::Mixer;
using audio::MixerBus;
using editor::Tr;
using editor::TrF;
using editor::TrU8;
using game_production::SceneViewHost;
using ui::Rect;

constexpr float kPad = 8, kRow = 26, kBar = 28;
constexpr float kColumnW = 88, kColumnMinW = 70, kColumnGap = 6;
constexpr float kMeterW = 8;

MixerPlayLink& Link() {
    static MixerPlayLink link;
    return link;
}

// ゲームの設定の「ミキサー」の、最後に分かった値 (ミキサーのパネルが描くたびに書く。音源の「バス」の選択が読む)。
struct KnownMixer {
    bool known = false;
    AssetRef ref;
};
KnownMixer& Known() {
    static KnownMixer k;
    return k;
}

// パネルがまだ描かれていないとき: 最後に保存したプロジェクトのゲームの設定の「ミキサー」。
AssetRef SavedMixerRef(const editor::SoftwareHost& host) {
    for (const json::Value& e : host.GetProject().doc.Get("softwareData").Items()) {
        if (e.Get("author").AsString() != "rm_engine" || e.Get("plugin").AsString() != "game_production") continue;
        const json::Value& m = e.Get("data").Get("settings").Get("mixer");
        if (m.IsString()) return AssetRef{m.AsString()};
    }
    return {};
}

MixerBus* BusMut(Mixer& m, std::string_view id) {
    for (MixerBus& b : m.buses) {
        if (b.id == id) return &b;
    }
    return nullptr;
}

std::wstring BusName(const MixerBus& b) { return b.name.empty() ? Tr(L"(名前なし)") : Utf8ToWide(b.name); }
std::wstring BusName(const Mixer& m, std::string_view id) {
    const MixerBus* b = audio::FindBus(m, id);
    return b ? BusName(*b) : Utf8ToWide(std::string(id));
}

// 「-6.0 dB」(-80 以下は -∞)。数と単位だけなので訳さない。
std::wstring DbText(float db) { return db <= audio::kFaderMinDb ? std::wstring(L"-∞ dB") : std::format(L"{:+.1f} dB", db); }

// 効果の種類: 組み込みの後に、プラグインが差し出したもの (kAudioEffectPoint)。
std::vector<const EffectKind*> Kinds(const editor::SoftwareHost& host) {
    std::vector<const EffectKind*> out;
    for (const EffectKind& k : audio::BuiltinEffects()) out.push_back(&k);
    for (const auto& c : host.Registry().Contributions<EffectKind>(audio::kAudioEffectPoint)) {
        if (c.item) out.push_back(c.item);
    }
    return out;
}
const EffectKind* FindKind(const editor::SoftwareHost& host, std::string_view id) {
    for (const EffectKind* k : Kinds(host)) {
        if (k->id == id) return k;
    }
    return nullptr;
}

void Note(ui::Context& c, const Rect& r, const std::wstring& text) {
    ui::TextStyle ts;
    ts.wrap = true;
    ts.color = theme::TextDim;
    ts.v = ui::VAlign::Top;
    c.P().Text(r, text, ts);
}

// ファイル名に使えない文字を _ に。
std::wstring SafeFileName(std::wstring s) {
    for (wchar_t& ch : s) {
        if (ch < 32 || std::wstring_view(L"\\/:*?\"<>|").find(ch) != std::wstring_view::npos) ch = L'_';
    }
    return s.empty() ? std::wstring(L"Mixer") : s;
}

class MixerPanel final : public game_production::SceneView {
public:
    ~MixerPanel() override {
        if (!previewSent_.empty() && Link().preview) Link().preview({});  // (パネルを閉じた: 試し聞きをやめる)
    }

    void Draw(ui::Context& c, const Rect& r, SceneViewHost& host) override {
        if (r.w < 60 || r.h < 60) return;
        host_ = &host.host;
        if (host.playing) hrtf_.Stop();  // (Play が始まった: 立体音響の試し聞きを止める)
        if (held_ != 0 && c.Active() != held_ && c.Focused() != held_) held_ = 0;  // (押していた所を離した: 次は別の 1 件)
        const AssetRef ref = host.settings ? host.settings->mixer : AssetRef{};
        if (host.settings) Known() = {true, ref};
        if (ref != ref_) {
            ref_ = ref;
            bytes_.clear();
            mixer_.reset();
            meters_.clear();
            renaming_.clear();
            snapshot_.clear();
            firstColumn_ = 0;
        }
        if (ref_.Empty()) {
            Preview(false);
            Rect empty = r.Inset(24);
            if (hrtfOpen_ && empty.h >= audio::HrtfPreview::kHeight + 150) {  // (ミキサーが無くても試し聞きはできる)
                const Rect hr{empty.x, empty.Bottom() - audio::HrtfPreview::kHeight, empty.w, audio::HrtfPreview::kHeight};
                w::Separator(c, empty.x, hr.y - kPad, empty.w);
                if (hrtf_.Draw(c, hr, host.host, host.playing)) CloseHrtf();
                empty.h = hr.y - 2 * kPad - empty.y;
            } else {
                hrtf_.Stop();
            }
            DrawEmpty(c, empty, host);
            Menus(c);
            return;
        }
        Load(host.host);
        if (!mixer_) {
            Preview(false);
            hrtf_.Stop();
            Note(c, r.Inset(24), TrF(L"ミキサーのファイルを読めません: {}", Utf8ToWide(loadError_)));
            return;
        }
        if (!audio::FindBus(*mixer_, selected_)) selected_ = std::string(audio::kMasterBusId);
        if (!snapshot_.empty() && !audio::FindSnapshotMut(*mixer_, snapshot_)) snapshot_.clear();  // (Undo で無くなった)
        // 見せる値: スナップショットを選んでいれば、重み 1 で重ねた物 (形は同じ: 列と効果の番号はそのまま使える)。
        const audio::EffectLookup lookup = [this](std::string_view id) { return FindKind(*host_, id); };
        view_ = audio::ComposedMixer(*mixer_, snapshot_, &lookup);
        Live(host);
        Preview(host.playing);
        Meters(c, host.playing);
        playing_ = host.playing;

        // 帯: ファイルの名前、列を送る、バスを足す。
        const Rect top{r.x + kPad, r.y + kPad, r.w - 2 * kPad, kBar};
        const std::wstring addLabel = Tr(L"＋ バス");
        const float addW = w::ButtonWidth(c, addLabel);
        if (w::Button(c, "mixer.add_bus", {top.Right() - addW, top.y, addW, top.h}, addLabel)) AddBusUnder(selected_);
        float right = top.Right() - addW - 6;
        right -= HrtfButton(c, {right, top.y, 0, top.h}) + 6;
        const std::vector<audio::BusColumn> columns = audio::BusColumns(view_);
        const float areaW = top.w;
        const float colW = std::clamp(areaW / static_cast<float>(std::max<size_t>(1, columns.size())), kColumnMinW, kColumnW);
        const size_t fits = std::max<size_t>(1, static_cast<size_t>((areaW + kColumnGap) / colW));
        const size_t maxFirst = columns.size() > fits ? columns.size() - fits : 0;
        firstColumn_ = std::min(firstColumn_, maxFirst);
        if (maxFirst > 0) {
            if (w::IconButton(c, "mixer.next", {right - kBar, top.y, kBar, kBar}, w::Icon::ChevronRight, firstColumn_ < maxFirst)) ++firstColumn_;
            if (w::IconButton(c, "mixer.prev", {right - 2 * kBar, top.y, kBar, kBar}, w::Icon::ChevronLeft, firstColumn_ > 0)) --firstColumn_;
            right -= 2 * kBar + 6;
        }
        ui::TextStyle title;
        title.color = theme::Text;
        title.bold = true;
        title.v = ui::VAlign::Center;
        c.P().Text({top.x, top.y, std::max(0.f, right - top.x - 6), top.h}, host.host.AssetFile(ref_).filename().wstring(), title);

        // スナップショットの帯。
        const Rect snapBar{top.x, top.Bottom() + 6, top.w, kBar};
        DrawSnapshotBar(c, snapBar, host.playing);

        // 列 (上) と効果 (下)。
        const float bodyY = snapBar.Bottom() + 6;
        const float bodyH = r.Bottom() - kPad - bodyY;
        float upperH = std::clamp(bodyH * 0.55f, std::min(bodyH, 200.f), 360.f);
        if (hrtfOpen_ && bodyH - upperH - kPad < audio::HrtfPreview::kHeight + kPad) {  // (試し聞きの分を下に空ける)
            upperH = std::max(std::min(bodyH, 160.f), bodyH - audio::HrtfPreview::kHeight - 2 * kPad);
        }
        const Rect area{top.x, bodyY, top.w, upperH};
        if (c.IsHovered(area) && c.In().wheel != 0.f && maxFirst > 0) {
            firstColumn_ = c.In().wheel > 0 ? (firstColumn_ > 0 ? firstColumn_ - 1 : 0) : std::min(maxFirst, firstColumn_ + 1);
        }
        c.PushClip(area);
        float x = area.x;
        for (size_t i = firstColumn_; i < columns.size() && x + colW - kColumnGap <= area.Right() + 0.5f; ++i) {
            DrawColumn(c, {x, area.y, colW - kColumnGap, area.h}, columns[i]);
            x += colW;
        }
        c.PopClip();
        const float lowerY = area.Bottom() + kPad;
        float lowerBottom = r.Bottom() - kPad;
        // 立体音響の試し聞き (開いているとき: 一番下)。
        if (hrtfOpen_) {
            const float h = std::min(audio::HrtfPreview::kHeight, lowerBottom - lowerY);
            if (h >= 120) {
                const Rect hr{r.x + kPad, lowerBottom - h, r.w - 2 * kPad, h};
                w::Separator(c, r.x + kPad, hr.y - kPad * 0.5f, r.w - 2 * kPad);
                if (hrtf_.Draw(c, hr, host.host, host.playing)) CloseHrtf();
                lowerBottom = hr.y - kPad;
            } else {
                hrtf_.Stop();  // (描けない間は鳴らさない)
            }
        }
        if (lowerBottom - lowerY >= kBar) {
            w::Separator(c, r.x + kPad, lowerY - kPad * 0.5f, r.w - 2 * kPad);
            DrawEffects(c, {r.x + kPad, lowerY, r.w - 2 * kPad, lowerBottom - lowerY});
        }
        Menus(c);
    }

private:
    // --- 読む・書く ------------------------------------------------------------------------------

    // エディターが今持っているミキサー (中身が変わったときだけ読み直す)。
    void Load(editor::SoftwareHost& host) {
        const auto bytes = host.AssetContent(ref_);
        if (!bytes) {
            mixer_.reset();
            loadError_ = TrU8("ファイルが見つかりません");
            return;
        }
        if (mixer_ && *bytes == bytes_) return;
        bytes_ = *bytes;
        std::string err;
        auto m = audio::ReadMixer(*bytes, &err);
        if (!m) {
            mixer_.reset();
            loadError_ = err;
            return;
        }
        mixer_ = std::move(*m);
        changed_ = true;
    }

    // Play 中: 変わったミキサー (編集・Undo・Redo。始めたときも 1 回) を動いているゲームの音へ。
    void Live(const SceneViewHost& host) {
        if (!host.playing) {
            wasPlaying_ = false;
            return;
        }
        if ((changed_ || !wasPlaying_) && Link().apply) Link().apply(*mixer_);
        changed_ = false;
        wasPlaying_ = true;
    }

    // ミキサーのファイルを変える (Undo の 1 件。`merge` != 0: 同じ鍵の間は 1 件)。`change` が false: 何もしない。
    void Edit(std::string label, uint64_t merge, const std::function<bool(Mixer&)>& change) {
        if (!host_ || ref_.Empty()) return;
        const auto bytes = host_->AssetContent(ref_);
        if (!bytes) return;
        reflect::Unknowns unknowns;
        std::string err;
        auto m = audio::ReadMixer(*bytes, &err, &unknowns);
        if (!m) {
            log::Warn("ミキサーのファイルを読めないので、変えられません: {}", err);
            return;
        }
        if (!change(*m)) return;
        std::string after = audio::WriteMixer(*m, &unknowns);
        if (after == *bytes) return;
        host_->History().Push(std::make_unique<editor::AssetContentCommand>(*host_, ref_, *bytes, std::move(after), std::move(label), merge), false);
    }

    // つまみ・欄 `key` の 1 回の操作の鍵 (押してから離すまで・打っている間は同じ。次の操作は別の 1 件)。
    uint64_t Gesture(ui::Context& c, const std::string& key) {
        const ui::Id id = c.MakeId(key);
        if (held_ != id) {
            held_ = id;
            ++gesture_;
        }
        const uint64_t k = editor::AssetContentCommand::MergeKey(key) ^ (gesture_ * 0x9E3779B97F4A7C15ull);
        return k == 0 ? 1 : k;
    }

    // --- スナップショット ------------------------------------------------------------------------

    // 選んでいるスナップショット (読んだミキサーの。選んでいない: null)。
    const audio::MixerSnapshot* Snap() const { return snapshot_.empty() || !mixer_ ? nullptr : audio::FindSnapshot(*mixer_, snapshot_); }
    std::wstring SnapName(std::string_view id) const {
        const audio::MixerSnapshot* s = mixer_ ? audio::FindSnapshot(*mixer_, id) : nullptr;
        return s ? Utf8ToWide(s->name) : Utf8ToWide(std::string(id));
    }
    // 選んでいるスナップショットが覚えている値か。
    bool Stored(std::string_view bus, audio::SnapshotTarget target, int slot = -1, std::string_view name = {}) const {
        const audio::MixerSnapshot* s = Snap();
        return s && audio::FindSnapshotValue(*s, bus, target, slot, name);
    }

    // 値の編集: スナップショットを選んでいれば、そこに覚える (的 = バス・何か・効果の番号と種類・欄)。いなければ元の
    // ミキサーを `base` で変える。どちらも Undo の 1 件。
    void EditValue(const std::string& label, uint64_t merge, const std::string& bus, audio::SnapshotTarget target, float value, int slot,
                   const std::string& kind, const std::string& name, const std::function<bool(Mixer&)>& base) {
        if (snapshot_.empty()) {
            Edit(label, merge, base);
            return;
        }
        const std::string snap = snapshot_;
        Edit(std::format("{} (スナップショット「{}」に覚える)", label, WideToUtf8(SnapName(snap))), merge, [&](Mixer& m) {
            audio::MixerSnapshot* s = audio::FindSnapshotMut(m, snap);
            if (!s || !audio::FindBus(m, bus)) return false;
            audio::RecordSnapshotValue(*s, bus, target, value, slot, kind, name);
            return true;
        });
    }

    // 覚えた値を外す (Undo の 1 件)。
    void Forget(const std::string& bus, audio::SnapshotTarget target, int slot = -1, const std::string& name = {}) {
        const std::string snap = snapshot_;
        Edit("覚えた値を外す", 0, [&](Mixer& m) {
            audio::MixerSnapshot* s = audio::FindSnapshotMut(m, snap);
            return s && audio::ForgetSnapshotValue(*s, bus, target, slot, name);
        });
    }

    // 試し聞き: Play 中で「試し聞き」がオンでスナップショットを選んでいる間、それをゲームの音に重ねる (変わったときだけ伝える)。
    void Preview(bool playing) {
        std::string want = playing && preview_ && !snapshot_.empty() ? snapshot_ : std::string();
        if (want == previewSent_) return;
        previewSent_ = std::move(want);
        if (Link().preview) Link().preview(previewSent_);
    }

    // 帯: スナップショット [選ぶ ▾] [＋] [⋯] 切り替えの秒数 [  ] ☐ 試し聞き  ゲーム: 水中 100% ・ …
    void DrawSnapshotBar(ui::Context& c, const Rect& r, bool playing) {
        c.PushClip(r);
        ui::TextStyle ts;
        ts.color = theme::TextDim;
        ts.v = ui::VAlign::Center;
        float x = r.x;
        const std::wstring head = Tr(L"スナップショット");
        const float headW = c.P().TextWidth(head, theme::FontSize) + 8;
        const Rect headR{x, r.y, headW, r.h};
        c.P().Text(headR, head, ts);
        if (c.IsHovered(headR)) {
            w::Tooltip(c, Tr(L"ミキサーの状態を名前で覚えた物 (「水中」「ポーズ」など)。選ぶと、フェーダー・消音・効果の使う・効果の値を動かしたとき、元のミキサーではなくそのスナップショットに覚えます。スクリプト (rm::Audio::SetSnapshot) と部品「音の環境」が掛けます"));
        }
        x += headW;
        const audio::MixerSnapshot* snap = Snap();
        const Rect box{x, r.y + 1, std::min(200.f, std::max(80.f, r.Right() - x)), r.h - 2};
        if (renaming_ == snapshot_ && renamingSnapshot_ && snap) {
            DrawRename(c, box);
        } else {
            const std::wstring shown = snap ? Utf8ToWide(snap->name) : Tr(L"なし (元のミキサー)");
            if (w::ComboBox(c, "mixer.snapshot", box, shown).clicked) OpenSnapshotChooser(box);
        }
        x = box.Right() + 4;
        if (w::IconButton(c, "mixer.snapshot.add", {x, r.y, r.h, r.h}, w::Icon::Plus)) AddSnapshotAndRename();
        if (c.IsHovered({x, r.y, r.h, r.h})) w::Tooltip(c, Tr(L"スナップショットを足す"));
        x += r.h;
        if (!snap) {
            c.PopClip();
            return;
        }
        const Rect more{x, r.y, r.h, r.h};
        if (w::IconButton(c, "mixer.snapshot.more", more, w::Icon::Dots)) OpenSnapshotMenu(more);
        x += r.h + 8;
        // 切り替えの秒数。
        const std::wstring fadeLabel = Tr(L"切り替えの秒数");
        const float fadeW = c.P().TextWidth(fadeLabel, theme::FontSize) + 6;
        const Rect fadeR{x, r.y, fadeW, r.h};
        c.P().Text(fadeR, fadeLabel, ts);
        if (c.IsHovered(fadeR)) w::Tooltip(c, Tr(L"スクリプトで秒数を決めずに切り替えたときのフェード"));
        x += fadeW;
        {
            std::string& text = texts_["mixer.snapshot.fade"];
            float fade = snap->fade;
            if (w::NumberField(c, "mixer.snapshot.fade", {x, r.y + 1, 56, r.h - 2}, fade, 0.f, 30.f, text)) {
                const std::string id = snapshot_;
                const float v = std::clamp(fade, 0.f, 30.f);
                Edit(std::format("スナップショット「{}」の切り替えの秒数を変える", snap->name), Gesture(c, "mixer.snapshot.fade"), [id, v](Mixer& m) {
                    audio::MixerSnapshot* s = audio::FindSnapshotMut(m, id);
                    if (!s || s->fade == v) return false;
                    s->fade = v;
                    return true;
                });
            }
        }
        x += 56 + 12;
        // 試し聞き。
        const std::wstring listen = Tr(L"試し聞き");
        const float listenW = 26 + c.P().TextWidth(listen, theme::FontSize);
        const Rect listenR{x, r.y + 5, listenW, r.h - 10};
        w::Checkbox(c, "mixer.snapshot.preview", listenR, preview_, listen);
        if (c.IsHovered(listenR)) w::Tooltip(c, Tr(L"Play 中、このスナップショットを重み 1 で一番上に掛けて聞きます (ゲームのスナップショットと音の環境の上に)"));
        x += listenW + 12;
        // Play 中: ゲームが今掛けているスナップショット。
        if (playing) {
            std::vector<audio::SnapshotLayer> layers;
            std::wstring list;
            if (Link().layers && Link().layers(layers)) {
                for (const audio::SnapshotLayer& l : layers) {
                    if (!list.empty()) list += L" ・ ";
                    list += std::format(L"{} {:.0f}%", SnapName(l.id), std::clamp(l.weight, 0.f, 1.f) * 100.f);
                }
            }
            ui::TextStyle game = ts;
            game.size = 11;
            game.color = theme::TextFaint;
            c.P().Text({x, r.y, std::max(0.f, r.Right() - x), r.h}, TrF(L"ゲーム: {}", list.empty() ? Tr(L"(なし)") : list), game);
            c.RequestAnimation();
        }
        c.PopClip();
    }

    // 選ぶメニュー: なし・スナップショット (ファイルの順)・足す。
    void OpenSnapshotChooser(const Rect& at) {
        actions_.clear();
        w::Action none;
        none.label = (snapshot_.empty() ? L"✓ " : L"") + Tr(L"なし (元のミキサー)");
        none.run = [this] { snapshot_.clear(); };
        actions_.push_back(none);
        for (const audio::MixerSnapshot& s : mixer_->snapshots) {
            w::Action a;
            a.label = (s.id == snapshot_ ? L"✓ " : L"") + Utf8ToWide(s.name);
            a.run = [this, id = s.id] { snapshot_ = id; };
            actions_.push_back(a);
        }
        w::Action sep;
        sep.separator = true;
        actions_.push_back(sep);
        w::Action add;
        add.label = Tr(L"スナップショットを足す");
        add.run = [this] { AddSnapshotAndRename(); };
        actions_.push_back(add);
        menu_.OpenAt(at.x, at.Bottom());
    }

    // ⋯: 名前を変える・消す。
    void OpenSnapshotMenu(const Rect& at) {
        const audio::MixerSnapshot* snap = Snap();
        if (!snap) return;
        actions_.clear();
        const std::string id = snap->id, name = snap->name;
        w::Action rename;
        rename.label = Tr(L"名前を変える");
        rename.run = [this, id, name] { StartSnapshotRename(id, name); };
        actions_.push_back(rename);
        w::Action sep;
        sep.separator = true;
        actions_.push_back(sep);
        w::Action remove;
        remove.label = Tr(L"消す");
        remove.run = [this, id, name] {
            Edit(std::format("スナップショット「{}」を消す", name), 0, [&](Mixer& m) { return audio::RemoveSnapshot(m, id); });
            if (snapshot_ == id) snapshot_.clear();
        };
        actions_.push_back(remove);
        menu_.OpenAt(at.x, at.Bottom());
    }

    // 新しいスナップショットを足して選び、名前を打てるようにする。
    void AddSnapshotAndRename() {
        std::string made, name;
        const std::string base = TrU8("スナップショット");
        Edit("スナップショットを足す", 0, [&](Mixer& m) {
            name = audio::UniqueSnapshotName(m, base);
            made = audio::AddSnapshot(m, name);
            return true;
        });
        if (made.empty()) return;
        snapshot_ = made;
        StartSnapshotRename(made, name);
    }

    void StartSnapshotRename(const std::string& id, const std::string& name) {
        renaming_ = id;
        renamingSnapshot_ = true;
        renameText_ = name;
        renameFocus_ = true;
        renameSeen_ = false;
        snapshot_ = id;
    }

    // --- 立体音響の試し聞き (docs/AUDIO_MIXER.md 9 章。audio/editor/HrtfPreview.h) ------------------------

    // 帯のボタン「立体音響の試し聞き」(`at` の x が右の端)。開いている間は押し込まれた色。使った幅を返す。
    float HrtfButton(ui::Context& c, const Rect& at) {
        const std::wstring label = Tr(L"立体音響の試し聞き");
        const float bw = w::ButtonWidth(c, label);
        const Rect br{at.x - bw, at.y, bw, at.h};
        if (w::Button(c, "mixer.hrtf", br, label, hrtfOpen_ ? w::ButtonKind::Primary : w::ButtonKind::Secondary)) {
            if (hrtfOpen_) {
                CloseHrtf();
            } else {
                hrtfOpen_ = true;
            }
        }
        if (c.IsHovered(br)) w::Tooltip(c, Tr(L"選んだ音を、頭のまわりの好きな向きから鳴らして、立体音響 (HRTF) の聞こえ方を確かめます。Play しなくても使えます (ヘッドホンで)"));
        return bw;
    }

    void CloseHrtf() {
        hrtf_.Stop();
        hrtfOpen_ = false;
    }

    // --- ミキサーが無いとき --------------------------------------------------------------------

    void DrawEmpty(ui::Context& c, const Rect& r, SceneViewHost& host) {
        Note(c, {r.x, r.y, r.w, 64},
             Tr(L"このゲームにはまだミキサーがありません (音は 全体 → BGM / 効果音 の既定のバスを通ります)。作ると Assets/Audio に入り、ゲームの設定の「ミキサー」に選ばれます。バスを足して、音量と効果を決められます"));
        const std::wstring make = Tr(L"ミキサーを作る");
        const float mw = w::ButtonWidth(c, make);
        const bool can = !host.playing && host.settings;
        if (w::Button(c, "mixer.create", {r.x, r.y + 72, mw, 30}, make, w::ButtonKind::Primary, can)) CreateMixer(host);
        const std::wstring open = Tr(L"ゲームの設定を開く");
        if (host.openSettings && w::Button(c, "mixer.settings", {r.x + mw + 8, r.y + 72, w::ButtonWidth(c, open), 30}, open)) host.openSettings();
        if (host.playing) Note(c, {r.x, r.y + 110, r.w, 40}, Tr(L"Play 中は作れません"));
        HrtfButton(c, {r.Right(), r.y + 72, 0, 30});
    }

    // Assets/Audio/<ミキサー>.rmmixer (既定のミキサー) を作り、ゲームの設定の「ミキサー」に選ぶ (Undo の 1 件。ファイルは残る)。
    void CreateMixer(SceneViewHost& host) {
        if (!host.settings) return;
        const fs::path dir = host.host.GetProject().AssetsDir() / L"Audio";
        std::error_code ec;
        fs::create_directories(dir, ec);
        const std::wstring base = SafeFileName(Utf8ToWide(TrU8("ミキサー")));
        fs::path file;
        for (int n = 1; n < 1000; ++n) {
            file = dir / ((n == 1 ? base : std::format(L"{} {}", base, n)) + L".rmmixer");
            if (!fs::exists(file, ec)) break;
        }
        std::string err;
        if (!platform::WriteFileAtomic(file, audio::NewMixerFileBytes(), &err)) {
            log::Error("ミキサーを作れません ({}): {}", PathToUtf8(file.wstring()), err);
            return;
        }
        const AssetRef ref = host.host.AssetOf(file);
        if (ref.Empty()) {
            log::Warn("ミキサーを作りましたが、アセットとして読めません: {}", PathToUtf8(file.wstring()));
            return;
        }
        // ゲームの設定はゲーム制作のもの (このパネルには読むだけで渡る)。値はソフトが持ち続ける 1 つの物なので、
        // その欄を直に Undo の 1 件で変える (ゲームの設定の窓で選ぶのと同じ SetFieldCommand)。
        auto* settings = const_cast<game_production::GameSettings*>(host.settings);
        const reflect::TypeDesc& type = reflect::TypeOf<game_production::GameSettings>();
        if (const auto f = FieldIndexOf(type, "mixer")) {
            host.host.History().Push(std::make_unique<reflect::SetFieldCommand>(type, reflect::FieldPath{*f}, json::Value(settings->mixer.guid), json::Value(ref.guid),
                                                                               [settings] { return reflect::EditTarget{settings, nullptr}; }, "ミキサーを作る"),
                                     false);
        }
        log::Info("ミキサーを作りました: {}", PathToUtf8(file.wstring()));
    }

    // --- 列 (バス) -------------------------------------------------------------------------

    void DrawColumn(ui::Context& c, const Rect& cr, const audio::BusColumn& col) {
        const MixerBus& b = view_.buses[col.index];  // (スナップショットを選んでいる: 重ねた値)
        const std::string id = b.id;
        const std::string key = "mixer.bus." + id;
        const bool selected = id == selected_;
        const bool hovered = c.IsHovered(cr);
        w::DrawTile(c, cr, selected, hovered);
        if (hovered && (c.MousePressed() || c.MousePressed(ui::Mouse::Right))) selected_ = id;
        if (hovered && c.MousePressed(ui::Mouse::Right)) OpenBusMenu(c, id);

        ui::TextStyle parentText;
        parentText.size = 11;
        parentText.color = theme::TextFaint;
        parentText.h = ui::HAlign::Center;
        parentText.v = ui::VAlign::Center;
        float y = cr.y + 4;
        // 親 (子のバスだけ。名前の上に小さく)。
        if (col.depth > 0) c.P().Text({cr.x + 2, y, cr.w - 4, 16}, L"↳ " + BusName(*mixer_, b.parent), parentText);
        y += 18;
        // 名前 (ダブルクリック: 名前を変える)。
        const Rect nameR{cr.x + 4, y, cr.w - 8, 22};
        if (renaming_ == id && !renamingSnapshot_) {
            DrawRename(c, nameR);
        } else {
            const auto res = w::Selectable(c, key + ".name", nameR, false, true);
            if (res.doubleClicked) StartRename(id, b.name);
            ui::TextStyle name;
            name.color = theme::Text;
            name.bold = selected;
            name.h = ui::HAlign::Center;
            name.v = ui::VAlign::Center;
            c.P().Text(nameR.Inset(2, 0, 2, 0), BusName(b), name);
        }
        y += 26;
        // 音量 (dB を打てる)。
        const Rect dbR{cr.x + 6, y, cr.w - 12, 22};
        {
            std::string& text = texts_[key + ".db"];
            float db = b.volumeDb;
            if (w::NumberField(c, key + ".db", dbR, db, audio::kFaderMinDb, audio::kFaderMaxDb, text)) {
                SetVolume(id, b.name, db, Gesture(c, key + ".db"));
            }
            if (Stored(id, audio::SnapshotTarget::Volume)) w::OverrideMark(c, cr.x + 3.5f, dbR.y + dbR.h * 0.5f);
        }
        y += 26;
        // フェーダーとメーター。
        const Rect muteR{cr.x + 6, cr.Bottom() - 30, cr.w - 12, 24};
        const Rect slot{cr.x + 4, y, cr.w - 8, std::max(0.f, muteR.y - 6 - y)};
        if (slot.h >= 40) {
            const Rect fader{slot.x, slot.y, slot.w - kMeterW - 4, slot.h};
            float pos = audio::FaderPosition(b.volumeDb);
            std::vector<float> ticks;
            for (const float t : audio::FaderTicks()) ticks.push_back(audio::FaderPosition(t));
            const w::FaderResult fr = w::VFader(c, key + ".fader", fader, pos, ticks, audio::FaderPosition(0.f));
            if (fr.pressed) selected_ = id;
            if (fr.reset) {
                SetVolume(id, b.name, 0.f, 0);
            } else if (fr.changed) {
                SetVolume(id, b.name, audio::FaderDb(pos), Gesture(c, key + ".fader"));
            }
            if (fader.Contains(c.In().mouseX, c.In().mouseY) && !fr.held) w::Tooltip(c, TrF(L"{} (ドラッグ: 音量。Shift で細かく。ダブルクリックで 0 dB)", DbText(b.volumeDb)));
            // メーター (フェーダーの 0 と 1 の所にそろえる: つまみの高さの半分ずつ内側)。
            const Rect meter{slot.Right() - kMeterW, slot.y + 6, kMeterW, std::max(0.f, slot.h - 12)};
            const auto m = meters_.find(id);
            const bool active = m != meters_.end();
            const float level = active ? audio::FaderPosition(m->second.peakDb) : 0.f;
            const float hold = active ? audio::FaderPosition(m->second.holdDb) : -1.f;
            w::LevelMeter(c, meter, level, hold, audio::FaderPosition(-6.f), audio::FaderPosition(0.f), active);
        }
        if (w::Button(c, key + ".mute", muteR, Tr(L"消音"), b.mute ? w::ButtonKind::Primary : w::ButtonKind::Secondary)) {
            const bool mute = !b.mute;
            const std::string label = mute ? std::format("バス「{}」を消音", b.name) : std::format("バス「{}」の消音をやめる", b.name);
            EditValue(label, 0, id, audio::SnapshotTarget::Mute, mute ? 1.f : 0.f, -1, {}, {}, [id, mute](Mixer& m) {
                MixerBus* bus = BusMut(m, id);
                if (!bus) return false;
                bus->mute = mute;
                return true;
            });
        }
        if (Stored(id, audio::SnapshotTarget::Mute)) w::OverrideMark(c, cr.x + 3.5f, muteR.y + muteR.h * 0.5f);
    }

    void SetVolume(const std::string& id, const std::string& name, float db, uint64_t merge) {
        const float v = std::clamp(db, audio::kFaderMinDb, audio::kFaderMaxDb);
        EditValue(std::format("バス「{}」の音量を変える", name), merge, id, audio::SnapshotTarget::Volume, v, -1, {}, {}, [id, v](Mixer& m) {
            MixerBus* bus = BusMut(m, id);
            if (!bus) return false;
            bus->volumeDb = v;
            return true;
        });
    }

    // `parent` の子に新しいバスを足して選ぶ。
    void AddBusUnder(const std::string& parent) {
        std::string made;
        const std::string base = TrU8("バス");
        Edit("バスを足す", 0, [&](Mixer& m) {
            made = audio::AddBus(m, parent, audio::UniqueBusName(m, base));
            return true;
        });
        if (!made.empty()) selected_ = made;
    }

    // 列の右クリック: 名前を変える・子のバスを足す・親を変える ▸・消す。
    void OpenBusMenu(ui::Context& c, const std::string& id) {
        const MixerBus* b = audio::FindBus(*mixer_, id);
        if (!b) return;
        actions_.clear();
        const std::string name = b->name;
        if (Snap()) {  // スナップショットを選んでいる: 覚えた値を外す (音量・消音)
            const std::wstring forget = Tr(L"覚えた値を外す");
            for (const auto& [target, what] : {std::pair{audio::SnapshotTarget::Volume, Tr(L"音量")}, std::pair{audio::SnapshotTarget::Mute, Tr(L"消音")}}) {
                w::Action a;
                a.label = std::format(L"{} ({})", forget, what);
                a.enabled = Stored(id, target);
                a.run = [this, id, t = target] { Forget(id, t); };
                actions_.push_back(a);
            }
            w::Action sep;
            sep.separator = true;
            actions_.push_back(sep);
        }
        w::Action rename;
        rename.label = Tr(L"名前を変える");
        rename.run = [this, id, name] { StartRename(id, name); };
        actions_.push_back(rename);
        w::Action child;
        child.label = Tr(L"子のバスを足す");
        child.run = [this, id] { AddBusUnder(id); };
        actions_.push_back(child);
        if (id != audio::kMasterBusId) {
            const std::wstring folder = Tr(L"親を変える");
            for (const std::string& p : audio::ParentCandidates(*mixer_, id)) {
                w::Action a;
                a.folder = folder;
                const bool now = p == b->parent;
                a.label = (now ? L"✓ " : L"") + BusName(*mixer_, p);
                a.enabled = !now;
                a.run = [this, id, p, name] {
                    Edit(std::format("バス「{}」の親を変える", name), 0, [&](Mixer& m) { return audio::SetBusParent(m, id, p); });
                };
                actions_.push_back(a);
            }
        }
        w::Action sep;
        sep.separator = true;
        actions_.push_back(sep);
        w::Action remove;
        remove.label = Tr(L"消す");
        remove.enabled = id != audio::kMasterBusId;
        const std::string parent = b->parent;
        remove.run = [this, id, name, parent] {
            Edit(std::format("バス「{}」を消す", name), 0, [&](Mixer& m) { return audio::RemoveBus(m, id); });
            if (selected_ == id) selected_ = parent.empty() ? std::string(audio::kMasterBusId) : parent;
        };
        actions_.push_back(remove);
        menu_.OpenAt(c.In().mouseX, c.In().mouseY);
    }

    void StartRename(const std::string& id, const std::string& name) {
        renaming_ = id;
        renamingSnapshot_ = false;
        renameText_ = name;
        renameFocus_ = true;
        renameSeen_ = false;
        selected_ = id;
    }

    // 名前の欄 (Enter・ほかの所を押す: 決める。Esc: やめる)。
    void DrawRename(ui::Context& c, const Rect& r) {
        constexpr const char* kKey = "mixer.rename";
        const ui::Id fid = c.MakeId(kKey);
        if (renameFocus_) {
            c.FocusText(fid, Utf8ToWide(renameText_), true);
            renameFocus_ = false;
        }
        w::TextField(c, kKey, r, renameText_);
        bool focused = c.Focused() == fid;
        const bool cancel = focused && c.KeyPressed(ui::Key::Escape);
        if (focused && (c.KeyPressed(ui::Key::Enter) || cancel)) {
            c.ClearFocus();
            focused = false;
        }
        if (focused) {
            renameSeen_ = true;
            return;
        }
        if (!renameSeen_ && !cancel) return;  // (まだフォーカスが来ていない)
        const std::string id = renaming_, name = renameText_;
        renaming_.clear();
        if (cancel) return;
        if (renamingSnapshot_) {
            Edit(std::format("スナップショットの名前を「{}」に変える", name), 0, [&](Mixer& m) {
                audio::MixerSnapshot* s = audio::FindSnapshotMut(m, id);
                if (!s || name.empty() || s->name == name) return false;
                s->name = name;
                return true;
            });
            return;
        }
        Edit(std::format("バスの名前を「{}」に変える", name), 0, [&](Mixer& m) {
            MixerBus* bus = BusMut(m, id);
            if (!bus || bus->name == name) return false;
            bus->name = name;
            return true;
        });
    }

    // --- 効果 (選んだバスの) ---------------------------------------------------------------

    void DrawEffects(ui::Context& c, const Rect& r) {
        const MixerBus* bus = audio::FindBus(view_, selected_);  // (スナップショットを選んでいる: 重ねた値)
        if (!bus) return;
        const std::string busId = bus->id;
        ui::TextStyle head;
        head.color = theme::Text;
        head.bold = true;
        head.v = ui::VAlign::Center;
        const std::wstring addLabel = Tr(L"＋ 効果");
        const float addW = w::ButtonWidth(c, addLabel);
        c.P().Text({r.x, r.y, r.w - addW - 8, kBar}, TrF(L"効果 ・ {}", BusName(*bus)), head);
        const Rect add{r.Right() - addW, r.y, addW, kBar};
        if (w::Button(c, "mixer.add_effect", add, addLabel)) OpenAddMenu(add, busId);

        const Rect body{r.x, r.y + kBar + 6, r.w, std::max(0.f, r.h - kBar - 6)};
        if (bus->effects.empty()) {
            Note(c, body, Tr(L"このバスには効果がありません。「＋ 効果」で足すと、上から順に掛かります"));
            return;
        }
        float content = 0;
        for (const EffectSlot& s : bus->effects) {
            const EffectKind* k = FindKind(*host_, s.kind);
            content += kRow + 4 + (k ? static_cast<float>(k->params.size()) * (kRow + 2) : 0.f) + (k && k->readouts > 0 ? kRow + 2 : 0.f) + 8;
        }
        const float scroll = w::BeginScroll(c, "mixer.effects", body, content);
        float y = body.y - scroll;
        for (size_t i = 0; i < bus->effects.size(); ++i) {
            const EffectSlot& s = bus->effects[i];
            const EffectKind* kind = FindKind(*host_, s.kind);
            y = DrawSlot(c, {body.x, y, body.w - 10, 0}, busId, i, s, kind, bus->effects.size());
            y += 8;
        }
        w::EndScroll(c, "mixer.effects", body, content);
    }

    // 効果 1 つ: 見出しの行 (使う・名前・上・下・消す) と、欄の行。次の y を返す。
    float DrawSlot(ui::Context& c, const Rect& at, const std::string& busId, size_t i, const EffectSlot& s, const EffectKind* kind, size_t count) {
        const std::string key = std::format("mixer.fx.{}.{}", busId, i);
        const Rect row{at.x, at.y, at.w, kRow};
        w::RowLook look;
        look.flat = true;
        w::DrawRow(c, row, look);
        bool on = s.enabled;
        if (w::Checkbox(c, key + ".on", {row.x + 4, row.y + 4, 18, 18}, on, {})) {
            EditValue(on ? "効果を使う" : "効果を外す", 0, busId, audio::SnapshotTarget::EffectEnabled, on ? 1.f : 0.f, static_cast<int>(i), s.kind, {},
                      SlotChange(busId, i, [on](EffectSlot& e) { e.enabled = on; }));
        }
        if (Stored(busId, audio::SnapshotTarget::EffectEnabled, static_cast<int>(i))) w::OverrideMark(c, row.x + 25, row.y + 6);
        // 右クリック (スナップショットを選んでいる間): 覚えた値を外す。
        if (Snap() && c.IsHovered(row) && c.MousePressed(ui::Mouse::Right)) OpenSlotForgetMenu(c, busId, i);
        ui::TextStyle ts;
        ts.bold = true;
        ts.v = ui::VAlign::Center;
        ts.color = !kind ? theme::Warn : s.enabled ? theme::Text : theme::TextFaint;
        const std::wstring title = kind ? Tr(kind->label) : TrF(L"知らない効果「{}」(この効果を出すプラグインがありません。音はそのまま通ります)", Utf8ToWide(s.kind));
        const float bx = row.Right() - 3 * kRow;
        c.P().Text({row.x + 28, row.y, bx - row.x - 32, row.h}, title, ts);
        if (w::IconButton(c, key + ".up", {bx, row.y, kRow, kRow}, w::Icon::ChevronUp, i > 0)) MoveSlot(busId, i, -1);
        if (w::IconButton(c, key + ".down", {bx + kRow, row.y, kRow, kRow}, w::Icon::ChevronDown, i + 1 < count)) MoveSlot(busId, i, 1);
        if (w::IconButton(c, key + ".remove", {bx + 2 * kRow, row.y, kRow, kRow}, w::Icon::Close)) {
            // (スナップショットのこの効果の覚えた値も外し、後ろの効果の番号を詰める: RemoveEffect)
            Edit("効果を消す", 0, [busId, i](Mixer& m) { return audio::RemoveEffect(m, busId, i); });
        }
        float y = row.Bottom() + 4;
        if (!kind) return y;
        for (const EffectParam& p : kind->params) {
            DrawParam(c, {at.x + 24, y, at.w - 24, kRow}, busId, i, s, p, key + "." + std::string(p.name));
            y += kRow + 2;
        }
        if (kind->readouts > 0) {
            DrawReadout(c, {at.x + 24, y, at.w - 24, kRow}, busId, i);
            y += kRow + 2;
        }
        return y;
    }

    // 効果の見せる値の行 (今は測った高さ: dsp/Pitch.h の AutotuneReadout の並び)。Play 中だけ読める。
    void DrawReadout(ui::Context& c, const Rect& row, const std::string& busId, size_t i) {
        ui::TextStyle ts;
        ts.color = theme::TextDim;
        ts.v = ui::VAlign::Center;
        std::array<float, audio::dsp::kReadCount> v{};
        const int n = playing_ && Link().readout ? Link().readout(busId, static_cast<int>(i), v) : 0;
        std::wstring text;
        if (n < audio::dsp::kReadCount) {
            text = Tr(L"Play 中に測った高さが出ます");
        } else if (v[audio::dsp::kReadVoiced] < 0.5f) {
            text = Tr(L"声がありません");
        } else {
            const float midi = v[audio::dsp::kReadMidi];
            const int note = static_cast<int>(std::lround(midi));
            const int cents = static_cast<int>(std::lround((midi - static_cast<float>(note)) * 100.f));
            const std::string target = audio::dsp::NoteName(static_cast<int>(std::lround(v[audio::dsp::kReadTarget])));
            text = TrF(L"測った高さ: {} {:+} セント → {}", Utf8ToWide(audio::dsp::NoteName(note)), cents, Utf8ToWide(target));
        }
        c.P().Text(row, text, ts);
        if (playing_) c.RequestAnimation();
    }

    void DrawParam(ui::Context& c, const Rect& row, const std::string& busId, size_t i, const EffectSlot& s, const EffectParam& p, const std::string& key) {
        const float labelW = std::floor(std::min(200.f, row.w * 0.38f));
        ui::TextStyle ts;
        ts.color = theme::TextDim;
        ts.v = ui::VAlign::Center;
        const Rect labelR{row.x, row.y, labelW - 6, row.h};
        c.P().Text(labelR, p.label ? Tr(p.label) : Utf8ToWide(std::string(p.name)), ts);
        if (p.tooltip && c.IsHovered(labelR)) w::Tooltip(c, Tr(p.tooltip));
        const Rect field{row.x + labelW, row.y, row.w - labelW, row.h};
        const std::string label = std::format("「{}」を変える", WideToUtf8(p.label ? Tr(p.label) : Utf8ToWide(std::string(p.name))));
        const std::string kind = s.kind;
        const int slot = static_cast<int>(i);
        if (p.type != EffectParamType::Bus && Snap()) {
            // 覚えた値の印 (欄の名前の左) と、右クリック「覚えた値を外す」。
            const bool stored = Stored(busId, audio::SnapshotTarget::EffectValue, slot, p.name);
            if (stored) w::OverrideMark(c, row.x - 8, row.y + row.h * 0.5f);
            if (c.IsHovered(row) && c.MousePressed(ui::Mouse::Right)) {
                actions_.clear();
                w::Action a;
                a.label = Tr(L"覚えた値を外す");
                a.enabled = stored;
                a.run = [this, busId, slot, name = std::string(p.name)] { Forget(busId, audio::SnapshotTarget::EffectValue, slot, name); };
                actions_.push_back(a);
                menu_.OpenAt(c.In().mouseX, c.In().mouseY);
            }
        }
        switch (p.type) {
            case EffectParamType::Number: {
                const float v = audio::EffectValueOf(s, p);
                constexpr float kNumW = 64, kUnitW = 34;
                const Rect sliderR{field.x, field.y, std::max(0.f, field.w - kNumW - kUnitW - 8), field.h};
                float pos = audio::ParamPosition(p, v);
                if (sliderR.w > 30) {
                    if (c.IsHovered(sliderR) && c.In().pressed[0] && c.In().doubleClicked) {
                        SetValue(busId, i, kind, p, p.initial, label, 0);  // ダブルクリック: 初めの値
                    } else if (w::Slider(c, key, sliderR, pos, 0.f, 1.f)) {
                        SetValue(busId, i, kind, p, audio::ParamFromPosition(p, pos), label, Gesture(c, key));
                    }
                }
                std::string& text = texts_[key];
                float typed = v;
                if (w::NumberField(c, key + ".n", {field.Right() - kNumW - kUnitW - 4, field.y + 1, kNumW, field.h - 2}, typed, std::min(p.min, p.max),
                                   std::max(p.min, p.max), text)) {
                    SetValue(busId, i, kind, p, typed, label, Gesture(c, key + ".n"));
                }
                ui::TextStyle unit = ts;
                unit.color = theme::TextFaint;
                c.P().Text({field.Right() - kUnitW, field.y, kUnitW, field.h}, Utf8ToWide(std::string(p.unit)), unit);
                break;
            }
            case EffectParamType::Toggle: {
                bool on = audio::EffectValueOf(s, p) != 0;
                if (w::Checkbox(c, key, {field.x, field.y + 4, 18, 18}, on, {})) SetValue(busId, i, kind, p, on ? 1.f : 0.f, label, 0);
                break;
            }
            case EffectParamType::Choice: {
                const int now = static_cast<int>(audio::EffectValueOf(s, p));
                const std::wstring shown = now >= 0 && static_cast<size_t>(now) < p.choices.size() ? Tr(p.choices[static_cast<size_t>(now)]) : std::to_wstring(now);
                const Rect box{field.x, field.y + 1, std::min(field.w, 220.f), field.h - 2};
                if (w::ComboBox(c, key, box, shown).clicked) {
                    actions_.clear();
                    for (size_t k = 0; k < p.choices.size(); ++k) {
                        w::Action a;
                        a.label = (static_cast<int>(k) == now ? L"✓ " : L"") + Tr(p.choices[k]);
                        const float value = static_cast<float>(k);
                        a.run = [this, busId, i, kind, &p, value, label] { SetValue(busId, i, kind, p, value, label, 0); };
                        actions_.push_back(a);
                    }
                    menu_.OpenAt(box.x, box.Bottom());
                }
                break;
            }
            case EffectParamType::Bus: {
                const std::string now = audio::EffectTextOf(s, p);
                const std::wstring shown = now.empty() ? Tr(L"(なし)") : audio::FindBus(*mixer_, now) ? BusName(*mixer_, now) : TrF(L"{} (ありません)", Utf8ToWide(now));
                const Rect box{field.x, field.y + 1, std::min(field.w, 220.f), field.h - 2};
                // (バスを指す値はスナップショットに覚えられない: 選んでいる間は元のミキサーの値を見せるだけ)
                if (!snapshot_.empty() && c.IsHovered(box)) w::Tooltip(c, Tr(L"バスを選ぶ欄はスナップショットに覚えられません。「なし (元のミキサー)」で変えます"));
                if (w::ComboBox(c, key, box, shown, snapshot_.empty()).clicked) {
                    actions_.clear();
                    auto pick = [this, busId, i, &p, label](std::string bus) {
                        Edit(label, 0, SlotChange(busId, i, [&p, bus](EffectSlot& e) { audio::SetEffectText(e, p, bus); }));
                    };
                    w::Action none;
                    none.label = (now.empty() ? L"✓ " : L"") + Tr(L"(なし)");
                    none.run = [pick] { pick({}); };
                    actions_.push_back(none);
                    for (const audio::BusColumn& col : audio::BusColumns(*mixer_)) {
                        const MixerBus& b = mixer_->buses[col.index];
                        if (b.id == busId) continue;  // (自分を鍵にはしない)
                        w::Action a;
                        a.label = (b.id == now ? L"✓ " : L"") + std::wstring(static_cast<size_t>(col.depth) * 2, L' ') + BusName(b);
                        a.run = [pick, id = b.id] { pick(id); };
                        actions_.push_back(a);
                    }
                    menu_.OpenAt(box.x, box.Bottom());
                }
                break;
            }
        }
    }

    // 欄の値を変える (スナップショットを選んでいれば覚える: 種類 `kind` の効果の `i` 番目の欄)。
    void SetValue(const std::string& busId, size_t i, const std::string& kind, const EffectParam& p, float value, const std::string& label,
                  uint64_t merge) {
        EditValue(label, merge, busId, audio::SnapshotTarget::EffectValue, audio::ClampParam(p, value), static_cast<int>(i), kind, std::string(p.name),
                  SlotChange(busId, i, [&p, value](EffectSlot& e) { audio::SetEffectValue(e, p, value); }));
    }

    // 元のミキサーのバス `busId` の `i` 番目の効果を `change` で変える編集。
    static std::function<bool(Mixer&)> SlotChange(const std::string& busId, size_t i, std::function<void(EffectSlot&)> change) {
        return [busId, i, change = std::move(change)](Mixer& m) {
            MixerBus* b = BusMut(m, busId);
            if (!b || i >= b->effects.size()) return false;
            change(b->effects[i]);
            return true;
        };
    }

    // 並べ替え (スナップショットの覚えた値の番号も入れ替える: MoveEffectIn)。
    void MoveSlot(const std::string& busId, size_t i, int by) {
        Edit("効果を動かす", 0, [&](Mixer& m) { return audio::MoveEffectIn(m, busId, i, by); });
    }

    // 効果の見出しの右クリック (スナップショットを選んでいる間): 覚えた値を外す (使う)・この効果の覚えた値を全部外す。
    void OpenSlotForgetMenu(ui::Context& c, const std::string& busId, size_t i) {
        const audio::MixerSnapshot* snap = Snap();
        if (!snap) return;
        const int slot = static_cast<int>(i);
        size_t count = 0;
        for (const audio::SnapshotValue& v : snap->values) {
            const bool ofSlot = v.target == audio::SnapshotTarget::EffectEnabled || v.target == audio::SnapshotTarget::EffectValue;
            if (v.bus == busId && ofSlot && v.slot == slot) ++count;
        }
        actions_.clear();
        w::Action one;
        one.label = std::format(L"{} ({})", Tr(L"覚えた値を外す"), Tr(L"使う"));
        one.enabled = Stored(busId, audio::SnapshotTarget::EffectEnabled, slot);
        one.run = [this, busId, slot] { Forget(busId, audio::SnapshotTarget::EffectEnabled, slot); };
        actions_.push_back(one);
        w::Action all;
        all.label = Tr(L"この効果の覚えた値を全部外す");
        all.enabled = count > 0;
        all.run = [this, busId, slot] {
            const std::string snapId = snapshot_;
            Edit("覚えた値を外す", 0, [&](Mixer& m) {
                audio::MixerSnapshot* s = audio::FindSnapshotMut(m, snapId);
                return s && audio::ForgetSnapshotSlot(*s, busId, slot) > 0;
            });
        };
        actions_.push_back(all);
        menu_.OpenAt(c.In().mouseX, c.In().mouseY);
    }

    // 「＋ 効果」: 種類をフォルダ (音色・響き・強さ …) に分けたメニュー。
    void OpenAddMenu(const Rect& at, const std::string& busId) {
        actions_.clear();
        const std::vector<const EffectKind*> kinds = Kinds(*host_);
        for (const audio::EffectMenuGroup& g : audio::GroupEffects(kinds)) {
            for (const EffectKind* k : g.kinds) {
                w::Action a;
                a.label = Tr(k->label);
                a.folder = g.folder ? Tr(g.folder) : Tr(L"その他");
                a.run = [this, busId, k] {
                    Edit(std::format("効果「{}」を足す", WideToUtf8(Tr(k->label))), 0, [&](Mixer& m) {
                        MixerBus* b = BusMut(m, busId);
                        if (!b) return false;
                        b->effects.push_back(audio::NewEffectSlot(*k));
                        return true;
                    });
                };
                actions_.push_back(a);
            }
        }
        if (actions_.empty()) {
            w::Action none;
            none.label = Tr(L"(使える効果がありません)");
            none.enabled = false;
            none.run = [] {};
            actions_.push_back(none);
        }
        menu_.OpenAt(at.x, at.Bottom());
    }

    // --- メーター・メニュー --------------------------------------------------------------------

    // Play 中: バスの大きさを読み、メーターを進める (少しの間の最大も)。
    void Meters(ui::Context& c, bool playing) {
        std::vector<std::pair<std::string, float>> levels;
        if (!playing || !Link().levels || !Link().levels(levels)) {
            meters_.clear();
            meteredAt_ = -1;
            return;
        }
        const double now = c.Time();
        const float dt = meteredAt_ < 0 ? 0.f : static_cast<float>(std::clamp(now - meteredAt_, 0.0, 0.25));
        meteredAt_ = now;
        for (const MixerBus& b : mixer_->buses) {
            float gain = 0;
            for (const auto& [id, g] : levels) {
                if (id == b.id) gain = g;
            }
            audio::StepMeter(meters_[b.id], audio::GainToDb(gain), dt);
        }
        c.RequestAnimation();
    }

    // メニューはパネルに切られないよう、フレームの最後にすべての上に描く (選んだ行の run もそこで動く)。
    void Menus(ui::Context& c) { w::ActionMenu(c, menu_, actions_); }

    editor::SoftwareHost* host_ = nullptr;
    AssetRef ref_;
    std::string bytes_;
    std::optional<Mixer> mixer_;
    std::string loadError_;
    bool changed_ = false, wasPlaying_ = false;
    bool playing_ = false;  // このフレーム Play 中か (効果の見せる値を読む)
    std::string selected_ = std::string(audio::kMasterBusId);
    size_t firstColumn_ = 0;
    ui::Id held_ = 0;
    uint64_t gesture_ = 0;
    std::map<std::string, std::string> texts_;  // 打っている間の数の欄の文字
    std::map<std::string, audio::MeterState> meters_;
    double meteredAt_ = -1;
    std::string renaming_, renameText_;
    bool renameFocus_ = false, renameSeen_ = false;
    bool renamingSnapshot_ = false;  // renaming_ はスナップショットの id (false: バスの id)
    std::string snapshot_;           // 選んでいるスナップショットの id (空: なし = 元のミキサーを編集)。ファイルには入れない
    Mixer view_;                     // 見せるミキサー (スナップショットを重ねた物。毎フレーム作る)
    bool preview_ = false;           // 「試し聞き」
    std::string previewSent_;        // 最後に MixerPlayLink::preview へ伝えた id
    w::Popup menu_;
    std::vector<w::Action> actions_;  // 開いているメニューの行 (閉じるまで持つ)
    audio::HrtfPreview hrtf_;         // 立体音響の試し聞き (パネルが無くなると止まる)
    bool hrtfOpen_ = false;
};

// --- 音源の「バス」 ------------------------------------------------------------------------------

// 今のミキサー (ゲームの設定の「ミキサー」。読めない・無い: 既定のミキサー)。中身が変わったときだけ読み直す。
const Mixer& ReadCurrentMixer(editor::SoftwareHost& host) {
    static AssetRef ref;
    static std::string bytes;
    static Mixer mixer = audio::DefaultMixer();
    const AssetRef now = Known().known ? Known().ref : SavedMixerRef(host);
    const std::optional<std::string> got = now.Empty() ? std::nullopt : host.AssetContent(now);
    if (!got) {
        if (!ref.Empty() || !bytes.empty()) mixer = audio::DefaultMixer();
        ref = {};
        bytes.clear();
        return mixer;
    }
    if (now == ref && *got == bytes) return mixer;
    ref = now;
    bytes = *got;
    std::string err;
    auto m = audio::ReadMixer(bytes, &err);
    mixer = m ? std::move(*m) : audio::DefaultMixer();
    return mixer;
}

struct SourcePicker {
    w::Popup menu;
    std::vector<w::Action> actions;
};
SourcePicker& Picker() {
    static SourcePicker p;
    return p;
}

// 部品「音源」の `nth` 番目の mixerBus を `bus` に (Undo の 1 件)。
void SetSourceBus(const game_production::ComponentPanelHost& h, int entity, size_t nth, const std::string& bus) {
    const AudioSource* src = h.scene ? ComponentOn<AudioSource>(*h.scene, entity, nth) : nullptr;
    if (!src) return;
    SetComponentField<AudioSource>(h, entity, nth, "mixerBus", json::Value(src->mixerBus), json::Value(bus), "音源のバスを変える");
}

}  // namespace

void SetMixerPlayLink(const MixerPlayLink& link) { Link() = link; }

const Mixer& CurrentMixer(editor::SoftwareHost& host) { return ReadCurrentMixer(host); }

std::unique_ptr<game_production::SceneView> CreateMixerPanel() { return std::make_unique<MixerPanel>(); }

float SourceBusPanelHeight(ui::Context& c, float width) {
    (void)c, (void)width;
    return kRow + 4;
}

void DrawSourceBusPanel(ui::Context& c, const ui::Rect& r, const game_production::ComponentPanelHost& h, int entity) {
    if (!h.host || !h.scene) return;
    const AudioSource* src = ComponentOn<AudioSource>(*h.scene, entity, h.nth);
    if (!src) return;
    const Mixer& mixer = CurrentMixer(*h.host);
    ui::TextStyle ts;
    ts.color = theme::TextDim;
    ts.v = ui::VAlign::Center;
    const float labelW = std::floor(std::min(160.f, r.w * 0.4f));
    const Rect labelR{r.x, r.y, labelW - 6, kRow};
    c.P().Text(labelR, Tr(L"ミキサーのバス"), ts);
    if (c.IsHovered(labelR)) w::Tooltip(c, Tr(L"この音を通すミキサーのバス (ゲームの設定の「ミキサー」のもの)。既定: 鳴らす先が BGM なら BGM、効果音なら効果音のバス。ミキサーに無いバスは全体へ"));
    const std::wstring shown = src->mixerBus.empty()                       ? Tr(L"既定 (鳴らす先のとおり)")
                               : audio::FindBus(mixer, src->mixerBus) ? BusName(mixer, src->mixerBus)
                                                                          : TrF(L"{} (ミキサーにありません: 全体へ)", Utf8ToWide(src->mixerBus));
    const Rect box{r.x + labelW, r.y + 1, r.w - labelW, kRow - 2};
    const std::string id = std::format("audio_source.bus.{}", h.nth);
    SourcePicker& pick = Picker();
    if (w::ComboBox(c, id, box, shown).clicked) {
        pick.actions.clear();
        const std::string now = src->mixerBus;
        const size_t nth = h.nth;
        w::Action def;
        def.label = (now.empty() ? L"✓ " : L"") + Tr(L"既定 (鳴らす先のとおり)");
        def.run = [h, entity, nth] { SetSourceBus(h, entity, nth, {}); };
        pick.actions.push_back(def);
        w::Action sep;
        sep.separator = true;
        pick.actions.push_back(sep);
        for (const audio::BusColumn& col : audio::BusColumns(mixer)) {
            const MixerBus& b = mixer.buses[col.index];
            w::Action a;
            a.label = (b.id == now ? L"✓ " : L"") + std::wstring(static_cast<size_t>(col.depth) * 2, L' ') + BusName(b);
            a.run = [h, entity, nth, bus = b.id] { SetSourceBus(h, entity, nth, bus); };
            pick.actions.push_back(a);
        }
        pick.menu.OpenAt(box.x, box.Bottom());
    }
    w::ActionMenu(c, pick.menu, pick.actions);
}

}  // namespace rm::game_x_audio
