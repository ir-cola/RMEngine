#include "rm_engine/timeline/editor/TimelineTab.h"

#include "base/Log.h"
#include "base/Utf.h"
#include "core/reflect/Data.h"
#include "editor/assets/AssetContentCommand.h"
#include "editor/assets/AssetFileType.h"
#include "editor/inspector/Inspector.h"
#include "editor/lang/Lang.h"
#include "editor/project/Project.h"
#include "editor/widgets/Theme.h"
#include "editor/widgets/Widgets.h"
#include "platform/Shell.h"
#include "rm_engine/timeline/runtime/Director.h"
#include "rm_engine/timeline/runtime/Timeline.h"
#include "rm_engine/timeline/runtime/TimelineWorld.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <format>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

namespace rm::timeline {

namespace {

namespace fs = std::filesystem;
namespace w = editor::w;
namespace theme = editor::theme;
namespace inspector = editor::inspector;
using editor::Tr;
using editor::TrF;
using editor::TrKey;
using editor::TrU8;
using game_production::Scene;
using game_production::SceneEntity;
using game_production::SceneViewHost;
using ui::Rect;

constexpr float kPad = 6, kBar = 28, kHeadW = 200, kSideW = 290, kGap = 6;
constexpr float kLane = w::kTimelineLaneH;
constexpr float kSame = 1e-3f;  // 同じ時刻とみなす差 (秒)
constexpr float kNear = 1e-3f;  // 書いた値と同じとみなす差
constexpr float kEdge = 5;      // 帯の端をつかむ幅 (DIP)

const wchar_t* const kKindLabels[] = {TrKey(L"物の動き"), TrKey(L"有効"), TrKey(L"イベント")};

enum class Pick { None, Track, Key, Span, Event };

struct Selection {
    Pick what = Pick::None;
    size_t track = 0;
    size_t index = 0;
    bool operator==(const Selection&) const = default;
};

bool Near(const Vec3& a, const Vec3& b) {
    return std::abs(a.x - b.x) <= kNear && std::abs(a.y - b.y) <= kNear && std::abs(a.z - b.z) <= kNear;
}
bool SameChannels(const MotionValue& a, const MotionValue& b, unsigned which) {
    return (!(which & 1) || Near(a.position, b.position)) && (!(which & 2) || Near(a.rotation, b.rotation)) &&
           (!(which & 4) || Near(a.scale, b.scale));
}
unsigned WhichOf(const TimelineTrack& t) { return (t.position ? 1u : 0u) | (t.rotation ? 2u : 0u) | (t.scale ? 4u : 0u); }

// 1/100 秒に丸める (ドラッグ・ダブルクリックで置く時刻)。
float RoundTime(float t, float length) { return std::clamp(std::round(t * 100.f) / 100.f, 0.f, length); }

// 試し見の間に覚えるもの (ゲーム制作の試し見の「戻す」と分け合う)。
struct Preview {
    const RuntimeRegistry* registry = nullptr;
    const Scene* scene = nullptr;        // 編集しているシーン (保存の写しで戻す時は、動かした物を数えない)
    std::map<int, RestValue> rest;       // 試し見を始めた時の値 (戻す値・「差」の基準)
    std::map<int, MotionValue> written;  // 物の動きを書いた値
    std::map<int, unsigned> which;       // その成分 (1 位置・2 回転・4 大きさ)
    std::map<int, bool> active;          // 有効を書いた値
    std::map<int, MotionValue> moved;    // 戻す時に、書いた値から変わっていた物 (ギズモ・インスペクターで動かした) の今の値
    size_t undo = 0;                     // 持った時の履歴 (記録: その後に編集が積まれたか)
    uint64_t changes = 0;
};

// 試し見を戻す: 書いたままの値だけを始めの値に戻す (ほかで変わった値は残し、動かした物として覚える)。
void RestorePreview(Preview& p, Scene& scene) {
    const MotionAccess& access = TweenMotionAccess();
    for (const auto& [e, value] : p.written) {
        const auto rest = p.rest.find(e);
        if (rest == p.rest.end() || !rest->second.motion) continue;
        const std::optional<MotionValue> now = access.read(scene, p.registry, e);
        if (!now) continue;
        const unsigned which = p.which[e];
        if (SameChannels(*now, value, which)) {
            access.write(scene, p.registry, e, *rest->second.motion, which);
        } else if (&scene == p.scene) {
            p.moved[e] = *now;
        }
    }
    for (const auto& [e, value] : p.active) {
        SceneEntity* se = scene.Find(e);
        const auto rest = p.rest.find(e);
        if (se && rest != p.rest.end() && se->data.active == value) se->data.active = rest->second.active;
    }
}

const Director* DirectorOf(const Scene& scene, int entity) {
    const SceneEntity* e = scene.Find(entity);
    const game_production::Component* c = e ? e->FindComponent(reflect::TypeOf<Director>().name) : nullptr;
    return c && c->Known() ? static_cast<const Director*>(c->value.Get()) : nullptr;
}
Director* DirectorOf(Scene& scene, int entity) {
    SceneEntity* e = scene.Find(entity);
    game_production::Component* c = e ? e->FindComponent(reflect::TypeOf<Director>().name) : nullptr;
    return c && c->Known() ? static_cast<Director*>(c->value.Get()) : nullptr;
}

std::wstring EntityName(const Scene& scene, int id) {
    const SceneEntity* e = scene.Find(id);
    return e ? Utf8ToWide(e->data.name) : std::wstring();
}

// トラックの時刻 `t` にキーを置く (同じ時刻のキーがあれば、その `which` の成分を直す)。置いたキーの番号。
size_t SetKeyAt(TimelineTrack& track, float t, const MotionValue& value, unsigned which) {
    for (size_t i = 0; i < track.keys.size(); ++i) {
        TimelineKey& k = track.keys[i];
        if (std::abs(k.time - t) > kSame) continue;
        if (which & 1) k.position = value.position;
        if (which & 2) k.rotation = value.rotation;
        if (which & 4) k.scale = value.scale;
        return i;
    }
    TimelineKey k;
    k.time = t;
    const MotionValue base = SampleMotion(track.keys, t).value_or(value);
    k.position = (which & 1) ? value.position : base.position;
    k.rotation = (which & 2) ? value.rotation : base.rotation;
    k.scale = (which & 4) ? value.scale : base.scale;
    track.keys.push_back(k);
    return track.keys.size() - 1;
}

class TimelineTab final : public game_production::SceneView {
public:
    void Draw(ui::Context& c, const Rect& r, SceneViewHost& host) override {
        drawn_ = true;
        ++frame_;
        host_ = &host.host;
        if (r.w < 160 || r.h < 80) return;
        if (host.playing) StopPreview(host, false);
        PickDirector(host);
        Load(host);
        Recorded(host);

        const Rect bar{r.x + kPad, r.y + kPad, r.w - 2 * kPad, kBar};
        DrawToolbar(c, bar, host);
        const Rect body{r.x + kPad, bar.Bottom() + kGap, r.w - 2 * kPad, std::max(0.f, r.Bottom() - kPad - bar.Bottom() - kGap)};
        if (!file_) {
            DrawEmpty(c, body, host);
        } else {
            const float sideW = body.w > 700 ? kSideW : 0.f;
            const Rect lanes{body.x, body.y, body.w - sideW - (sideW > 0 ? kGap : 0.f), body.h};
            DrawTracks(c, lanes, host);
            if (sideW > 0) DrawSide(c, {lanes.Right() + kGap, body.y, sideW, body.h});
            if (c.IsHovered(r) && c.Focused() == 0 && c.KeyPressed(ui::Key::Delete)) DeleteSelected();
        }
        if (previewing_ && file_ && !host.playing) Advance(c), ApplyPreview(host);
        w::ActionMenu(c, menu_, menuActions_);
    }

    // タブが描かれなかったフレーム (閉じた・裏のタブ): 試し見をやめる。
    void Background(ui::Context& c, SceneViewHost& host) override {
        (void)c;
        if (!drawn_ && (previewing_ || holdId_)) StopPreview(host, false);
        drawn_ = false;
    }

private:
    // --- 部品とファイル -----------------------------------------------------------------------

    void PickDirector(SceneViewHost& host) {
        directors_.clear();
        for (const auto& t : host.scene.TreeOrder()) {
            if (t.entity && DirectorOf(host.scene, t.entity->data.id)) directors_.push_back(t.entity->data.id);
        }
        int want = director_;
        for (const int s : host.selection) {
            if (DirectorOf(host.scene, s)) {
                want = s;
                break;
            }
        }
        if (std::find(directors_.begin(), directors_.end(), want) == directors_.end()) want = directors_.empty() ? 0 : directors_.front();
        if (want != director_) {
            StopPreview(host, true);
            director_ = want;
            selection_ = {};
        }
    }

    void Load(SceneViewHost& host) {
        const Director* d = director_ ? DirectorOf(host.scene, director_) : nullptr;
        const AssetRef ref = d ? d->timeline : AssetRef{};
        if (ref != ref_) {
            StopPreview(host, true);
            ref_ = ref;
            file_.reset();
            bytes_.clear();
            selection_ = {};
        }
        if (ref_.Empty()) {
            file_.reset();
            return;
        }
        const auto bytes = host_->AssetContent(ref_);
        if (!bytes) {
            file_.reset();
            loadError_ = TrU8("ファイルが見つかりません");
            return;
        }
        if (file_ && *bytes == bytes_) return;
        bytes_ = *bytes;
        std::string err;
        auto f = ReadTimeline(*bytes, &err);
        if (!f) {
            file_.reset();
            loadError_ = err;
            return;
        }
        file_ = std::move(*f);
        // 選んでいた物が消えた (Undo): 選ばない。
        const auto& tracks = file_->tracks;
        if (selection_.what != Pick::None) {
            const TimelineTrack* t = selection_.track < tracks.size() ? &tracks[selection_.track] : nullptr;
            const bool ok = t && (selection_.what == Pick::Track || (selection_.what == Pick::Key && selection_.index < t->keys.size()) ||
                                  (selection_.what == Pick::Span && selection_.index < t->spans.size()) ||
                                  (selection_.what == Pick::Event && selection_.index < t->events.size()));
            if (!ok) selection_ = {};
        }
        time_ = std::min(time_, LengthOf(*file_));
    }

    // ファイルを変える (Undo の 1 件。`merge` != 0: 同じ鍵の間は 1 件)。`change` が false: 何もしない。
    bool EditFile(std::string label, uint64_t merge, const std::function<bool(TimelineFile&)>& change) {
        if (!host_ || ref_.Empty()) return false;
        const auto bytes = host_->AssetContent(ref_);
        if (!bytes) return false;
        reflect::Unknowns unknowns;
        std::string err;
        auto f = ReadTimeline(*bytes, &err, &unknowns);
        if (!f) {
            log::Warn("タイムラインのファイルを読めないので、変えられません: {}", err);
            return false;
        }
        if (!change(*f)) return false;
        std::string after = WriteTimeline(*f, &unknowns);
        if (after == *bytes) return false;
        host_->History().Push(std::make_unique<editor::AssetContentCommand>(*host_, ref_, *bytes, std::move(after), std::move(label), merge), false);
        file_ = std::move(*f);
        bytes_ = *host_->AssetContent(ref_);
        return true;
    }

    // ドラッグ 1 回分の Undo の鍵。
    uint64_t DragKey() const {
        const uint64_t k = editor::AssetContentCommand::MergeKey("timeline.drag") ^ (gesture_ * 0x9E3779B97F4A7C15ull);
        return k == 0 ? 1 : k;
    }

    // 新しいタイムラインのファイル (Assets/Timelines)。作れない: 空。
    AssetRef MakeFile() {
        const fs::path dir = host_->GetProject().AssetsDir() / L"Timelines";
        std::error_code ec;
        fs::create_directories(dir, ec);
        const std::wstring base = Tr(L"新しいタイムライン");
        fs::path file;
        for (int n = 1; n < 1000; ++n) {
            file = dir / ((n == 1 ? base : std::format(L"{} {}", base, n)) + L".rmtimeline");
            if (!fs::exists(file, ec)) break;
        }
        const editor::AssetFileType* type = editor::FileTypeFor(host_->Registry(), kTimelineExtension);
        const std::string bytes = type && type->fresh ? type->fresh() : WriteTimeline(FreshTimeline());
        std::string err;
        if (!platform::WriteFileAtomic(file, bytes, &err)) {
            log::Error("タイムラインのファイルを作れません ({}): {}", PathToUtf8(file), err);
            return {};
        }
        const AssetRef ref = host_->AssetOf(file);
        if (ref.Empty()) log::Warn("タイムラインのファイルを作りましたが、アセットとして読めません: {}", PathToUtf8(file));
        else log::Info("タイムラインのファイルを作りました: {}", PathToUtf8(file));
        return ref;
    }

    // 「＋ タイムラインを作る」: ファイルを作り、部品「タイムラインを流す」に入れる (部品が無ければ、それを持つ物を作る)。
    void MakeTimeline(SceneViewHost& host) {
        if (host.playing || !host.editScene) return;
        const AssetRef ref = MakeFile();
        if (ref.Empty()) return;
        const int director = director_;
        std::vector<int> touched;
        if (director) touched.push_back(director);
        host.editScene(touched, TrU8("タイムラインを作る"), [ref, director](Scene& scene) -> std::vector<int> {
            if (Director* d = director ? DirectorOf(scene, director) : nullptr) {
                d->timeline = ref;
                return {director};
            }
            const int id = scene.Create(TrU8("タイムライン"));
            if (Director* d = game_production::AddComponentTo<Director>(scene, id)) d->timeline = ref;
            return {id};
        });
    }

    // --- 帯 (ツールバー) ----------------------------------------------------------------------

    void DrawToolbar(ui::Context& c, const Rect& bar, SceneViewHost& host) {
        float x = bar.x;
        // 部品「タイムラインを流す」を持つ物 (2 つ以上あるとき選ぶ)。
        const float comboW = std::min(200.f, bar.w * 0.25f);
        const std::wstring name = director_ ? EntityName(host.scene, director_) : Tr(L"(タイムラインを流す物がありません)");
        if (w::ComboBox(c, "tl.director", {x, bar.y, comboW, bar.h}, name, directors_.size() > 1).clicked) {
            menuActions_.clear();
            for (const int d : directors_) {
                menuActions_.push_back({EntityName(host.scene, d), [this, d] { pickedDirector_ = d; }});
            }
            menu_.OpenAt(x, bar.Bottom() + 2);
        }
        if (pickedDirector_) {
            if (host.select) host.select({pickedDirector_});
            pickedDirector_ = 0;
        }
        x += comboW + kGap;
        const bool ready = file_.has_value() && !host.playing;
        // ▶ / ⏸ と ■。
        if (w::IconToggle(c, "tl.play", {x, bar.y, bar.h, bar.h}, playing_ ? w::Icon::Pause : w::Icon::Play, playing_, ready,
                          playing_ ? Tr(L"止める (試し見)") : Tr(L"流して試し見る"))) {
            playing_ = !playing_;
            if (playing_) {
                if (file_ && time_ >= LengthOf(*file_) - 1e-4f) time_ = 0;
                previewing_ = true;
                lastTick_ = c.Time();
            }
        }
        x += bar.h + 2;
        if (w::IconButton(c, "tl.stop", {x, bar.y, bar.h, bar.h}, w::Icon::Stop, previewing_)) {
            StopPreview(host, true);
            time_ = 0;
        }
        if (c.IsHovered({x, bar.y, bar.h, bar.h})) w::Tooltip(c, Tr(L"試し見をやめて、シーンを元の姿に戻す"));
        x += bar.h + kGap;
        // 時刻。
        ui::TextStyle ts;
        ts.color = previewing_ ? theme::Text : theme::TextDim;
        ts.v = ui::VAlign::Center;
        const float length = file_ ? LengthOf(*file_) : 0.f;
        c.P().Text({x, bar.y, 120, bar.h}, TrF(L"{:.2f} / {:.2f} 秒", time_, length), ts);
        x += 120 + kGap;
        // ◆ キー と ● 記録。
        const std::wstring key = Tr(L"◆ キー");
        const float keyW = w::ButtonWidth(c, key);
        const std::vector<size_t> keyTracks = KeyTracks(host);
        if (w::Button(c, "tl.key", {x, bar.y, keyW, bar.h}, key, w::ButtonKind::Secondary, ready && !keyTracks.empty())) KeyNow(host, keyTracks);
        if (c.IsHovered({x, bar.y, keyW, bar.h})) w::Tooltip(c, Tr(L"今の時刻に、選んだトラック (無ければ選んだ物のトラック) の物の今の値をキーにします"));
        x += keyW + 2;
        const std::wstring rec = Tr(L"● 記録");
        const float recW = w::ButtonWidth(c, rec);
        if (w::Button(c, "tl.record", {x, bar.y, recW, bar.h}, rec, record_ ? w::ButtonKind::Primary : w::ButtonKind::Secondary, file_.has_value())) {
            record_ = !record_;
        }
        if (c.IsHovered({x, bar.y, recW, bar.h})) {
            w::Tooltip(c, Tr(L"入れている間、試し見の物をシーンビューやインスペクターで動かすと、物は動かさずに今の時刻のキーにします"));
        }
        // 右: ＋ トラック。
        const std::wstring add = Tr(L"＋ トラック");
        const float addW = w::ButtonWidth(c, add) + 16;
        if (w::ComboBox(c, "tl.add", {bar.Right() - addW, bar.y, addW, bar.h}, add, file_.has_value()).clicked) OpenAddMenu(host, bar.Right() - addW, bar.Bottom() + 2);
    }

    // ◆ キー が打つトラック: 選んだトラック (物の動き)。無ければ、階層で選んだ物の物の動きのトラック全部。
    std::vector<size_t> KeyTracks(SceneViewHost& host) const {
        std::vector<size_t> out;
        if (!file_) return out;
        const auto& tracks = file_->tracks;
        if (selection_.what != Pick::None && selection_.track < tracks.size()) {
            if (tracks[selection_.track].kind == TrackKind::Motion) out.push_back(selection_.track);
            return out;
        }
        const Director* d = DirectorOf(host.scene, director_);
        if (!d) return out;
        const std::vector<int> entityOf = ResolveRoles(host.scene, *file_, *d, director_);
        for (size_t i = 0; i < tracks.size(); ++i) {
            if (tracks[i].kind != TrackKind::Motion || entityOf[i] == 0) continue;
            if (std::find(host.selection.begin(), host.selection.end(), entityOf[i]) != host.selection.end()) out.push_back(i);
        }
        return out;
    }

    void KeyNow(SceneViewHost& host, const std::vector<size_t>& tracks) {
        if (!file_ || !host.heldScene) return;
        const Director* d = DirectorOf(host.scene, director_);
        if (!d) return;
        Scene& scene = *host.heldScene;
        const RuntimeRegistry* registry = &host.host.Registry();
        const std::vector<int> entityOf = ResolveRoles(scene, *file_, *d, director_);
        const float t = time_;
        const auto rest = preview_ ? preview_->rest : std::map<int, RestValue>{};
        size_t made = 0, last = 0;
        EditFile(TrU8("キーを打つ"), 0, [&](TimelineFile& f) {
            for (const size_t i : tracks) {
                if (i >= f.tracks.size() || i >= entityOf.size() || entityOf[i] == 0) continue;
                const std::optional<MotionValue> now = TweenMotionAccess().read(scene, registry, entityOf[i]);
                if (!now) continue;
                const auto it = rest.find(entityOf[i]);
                const MotionValue start = it != rest.end() && it->second.motion ? *it->second.motion : *now;
                TimelineTrack& track = f.tracks[i];
                last = SetKeyAt(track, t, KeyFromValue(track.space, *now, start), WhichOf(track));
                ++made;
            }
            return made > 0;
        });
        if (made == 1 && tracks.size() == 1) selection_ = {Pick::Key, tracks.front(), last};
    }

    void OpenAddMenu(SceneViewHost& host, float x, float y) {
        menuActions_.clear();
        const int picked = host.selection.empty() ? 0 : host.selection.front();
        const std::wstring name = picked ? EntityName(host.scene, picked) : std::wstring();
        const bool canEntity = picked != 0 && !host.playing;
        auto add = [&](TrackKind kind, std::wstring label, bool enabled) {
            w::Action a;
            a.label = std::move(label);
            a.enabled = enabled;
            a.run = [this, kind, picked] { addTrack_ = {kind, picked}; };
            menuActions_.push_back(std::move(a));
        };
        add(TrackKind::Motion, canEntity ? TrF(L"物の動き: 「{}」", name) : Tr(L"物の動き (階層で物を選ぶ)"), canEntity);
        add(TrackKind::Active, canEntity ? TrF(L"有効: 「{}」", name) : Tr(L"有効 (階層で物を選ぶ)"), canEntity);
        add(TrackKind::Event, Tr(L"イベント (部品を持つ物へ)"), true);
        if (canEntity) add(TrackKind::Event, TrF(L"イベント: 「{}」へ", name), true);
        // 最後の行は「イベント: 選んだ物へ」: 物を渡す。最初のイベントの行は物なし。
        if (menuActions_.size() >= 3) menuActions_[2].run = [this] { addTrack_ = {TrackKind::Event, 0}; };
        menu_.OpenAt(x, y);
    }

    void AddTrack(SceneViewHost& host, TrackKind kind, int entity) {
        std::string role;
        if (entity) {
            const SceneEntity* e = host.scene.Find(entity);
            role = e && !e->data.name.empty() ? e->data.name : TrU8("物");
            // 同じ役の名前を別の物に結んでいれば、名前を変える。
            const Director* d = DirectorOf(host.scene, director_);
            for (int n = 2; d && n < 100; ++n) {
                const uint64_t bound = BoundEntity(*d, role);
                if (bound == 0 || bound == static_cast<uint64_t>(entity)) break;
                role = (e ? e->data.name : TrU8("物")) + " " + std::to_string(n);
            }
        }
        size_t index = 0;
        const bool added = EditFile(TrU8("トラックを足す"), 0, [&](TimelineFile& f) {
            TimelineTrack t;
            t.role = role;
            t.kind = kind;
            f.tracks.push_back(std::move(t));
            index = f.tracks.size() - 1;
            return true;
        });
        if (!added) return;
        selection_ = {Pick::Track, index, 0};
        // 割り当ての表に入れる (役 → 物)。
        const Director* d = DirectorOf(host.scene, director_);
        if (!entity || !d || BoundEntity(*d, role) == static_cast<uint64_t>(entity) || !host.editScene || host.playing) return;
        const int director = director_;
        host.editScene({director}, TrU8("役を割り当てる"), [director, role, entity](Scene& scene) -> std::vector<int> {
            Director* dd = DirectorOf(scene, director);
            if (!dd) return {};
            TimelineBinding b;
            b.role = role;
            b.target = EntityRef{static_cast<uint64_t>(entity)};
            dd->bindings.push_back(std::move(b));
            return {};
        });
    }

    // --- 何も無いとき -------------------------------------------------------------------------

    void DrawEmpty(ui::Context& c, const Rect& body, SceneViewHost& host) {
        ui::TextStyle ts;
        ts.wrap = true;
        ts.color = theme::TextDim;
        std::wstring note;
        if (!director_) {
            note = Tr(L"このシーンには部品「タイムラインを流す」がありません。「＋ タイムラインを作る」で、その部品を持つ物と、タイムラインのファイル (Assets/Timelines) を作ります");
        } else if (ref_.Empty()) {
            note = TrF(L"「{}」の部品「タイムラインを流す」に、タイムラインが入っていません。「＋ タイムラインを作る」で新しいファイルを作って入れます (インスペクターで、前からあるファイルを選んでもよい)",
                       EntityName(host.scene, director_));
        } else {
            note = TrF(L"タイムラインのファイルを読めません: {}", Utf8ToWide(loadError_));
        }
        c.P().Text({body.x + 12, body.y + 8, std::max(0.f, body.w - 24), 60}, note, ts);
        if (director_ && !ref_.Empty()) return;
        const std::wstring make = Tr(L"＋ タイムラインを作る");
        if (w::Button(c, "tl.make", {body.x + 12, body.y + 72, w::ButtonWidth(c, make), kBar}, make, w::ButtonKind::Primary, !host.playing)) MakeTimeline(host);
    }

    // --- トラック ------------------------------------------------------------------------------

    void DrawTracks(ui::Context& c, const Rect& area, SceneViewHost& host) {
        if (addTrack_) {
            const auto [kind, entity] = *addTrack_;
            addTrack_.reset();
            AddTrack(host, kind, entity);
            if (!file_) return;
        }
        const float length = LengthOf(*file_);
        const Rect head{area.x, area.y, kHeadW, w::kTimeStripHeight};
        const Rect ruler{area.x + kHeadW + kGap, area.y, std::max(10.f, area.w - kHeadW - kGap), w::kTimeStripHeight};
        // 左上: 長さ。
        ui::TextStyle ts;
        ts.color = theme::TextDim;
        ts.v = ui::VAlign::Center;
        c.P().Text({head.x + 4, head.y + 18, head.w - 8, 24}, TrF(L"トラック {} 本", file_->tracks.size()), ts);
        // 目盛り (押す・ドラッグ: 時刻を動かして試し見る)。イベントのキーは目盛りの上に名前つきで。
        w::DrawTimeStrip(c, ruler, length, previewing_ ? time_ : -1.f);
        const ui::Id rulerId = c.MakeId("tl.ruler");
        const auto rb = c.ButtonBehavior(rulerId, ruler);
        if (rb.held && !host.playing) {
            time_ = w::TimeStripTime(ruler, length, c.In().mouseX);
            previewing_ = true;
            playing_ = false;
        }
        // Play 中: 流れているタイムラインの時刻。
        std::optional<float> playTime;
        if (host.playing) {
            if (const TimelineWorld* tw = FindTimelineWorld(host.scene)) {
                const float pt = tw->Time(director_);
                if (tw->Length(director_) > 0) playTime = pt;
            }
            if (playTime) w::DrawTimelineCursor(c, w::TimeStripX(ruler, length, *playTime), ruler.y + 18, ruler.Bottom());
        }

        // 段。
        const Rect view{area.x, ruler.Bottom() + 4, area.w, std::max(0.f, area.Bottom() - ruler.Bottom() - 4)};
        const auto& tracks = file_->tracks;
        const float contentH = kLane * static_cast<float>(tracks.size()) + 8;
        if (tracks.empty()) {
            ui::TextStyle ns;
            ns.wrap = true;
            ns.color = theme::TextDim;
            c.P().Text({view.x + 8, view.y + 8, view.w - 16, 60},
                       Tr(L"トラックがありません。階層で物を選んで「＋ トラック」で足します (物の動き・有効・イベント)。時刻の目盛りを押すと、その時刻の姿をシーンビューに出します"), ns);
            return;
        }
        const float scroll = w::BeginScroll(c, "tl.rows", view, contentH);
        c.PushClip(view);
        const Director* d = DirectorOf(host.scene, director_);
        const std::vector<int> entityOf = d ? ResolveRoles(host.scene, *file_, *d, director_) : std::vector<int>(tracks.size(), 0);
        float y = view.y - scroll;
        for (size_t i = 0; i < tracks.size(); ++i, y += kLane) {
            if (y + kLane < view.y || y > view.Bottom()) continue;
            const Rect row{view.x, y, kHeadW, kLane};
            const Rect lane{ruler.x, y + 1, ruler.w, kLane - 2};
            DrawHeader(c, row, i, tracks[i], i < entityOf.size() ? entityOf[i] : 0);
            DrawLane(c, lane, i, tracks[i], length);
        }
        // 今の時刻の線 (段の上を通して)。
        if (previewing_) w::DrawTimelineCursor(c, w::TimeStripX(ruler, length, time_), view.y, std::min(view.Bottom(), view.y - scroll + contentH));
        if (playTime) w::DrawTimelineCursor(c, w::TimeStripX(ruler, length, *playTime), view.y, std::min(view.Bottom(), view.y - scroll + contentH));
        c.PopClip();
        w::EndScroll(c, "tl.rows", view, contentH);
    }

    void DrawHeader(ui::Context& c, const Rect& row, size_t i, const TimelineTrack& t, int entity) {
        const std::string base = "tl.h." + std::to_string(i);
        const bool selected = selection_.what != Pick::None && selection_.track == i;
        const auto b = c.ButtonBehavior(c.MakeId(base), row);
        w::DrawRow(c, row, {.selected = selected, .hovered = b.hovered, .flat = true});
        if (b.clicked) selection_ = {Pick::Track, i, 0};
        // 止める (目)。
        const Rect eye{row.x + 2, row.y + 2, kLane - 4, kLane - 4};
        if (w::IconButton(c, base + ".mute", eye, t.mute ? w::Icon::EyeOff : w::Icon::Eye)) {
            EditFile(t.mute ? TrU8("トラックを流す") : TrU8("トラックを止める"), 0, [i](TimelineFile& f) {
                if (i >= f.tracks.size()) return false;
                f.tracks[i].mute = !f.tracks[i].mute;
                return true;
            });
        }
        // 名前 (役) と種類。役の物が見つからないときは薄く。
        ui::TextStyle ts;
        ts.v = ui::VAlign::Center;
        ts.color = t.mute ? theme::TextFaint : entity || t.kind == TrackKind::Event ? theme::Text : theme::TextDim;
        ts.bold = selected;
        const size_t kind = std::min<size_t>(static_cast<size_t>(t.kind), 2);
        const std::wstring role = t.role.empty() ? Tr(L"(部品を持つ物)") : Utf8ToWide(t.role);
        const Rect text{eye.Right() + 4, row.y, row.w - eye.w - 4 - 26, row.h};
        c.P().Text(text, std::format(L"{}  ·  {}", role, Tr(kKindLabels[kind])), ts);
        if (c.IsHovered(text) && !entity && t.kind != TrackKind::Event) w::Tooltip(c, Tr(L"この役の物がシーンに見つかりません (部品「タイムラインを流す」の割り当てか、同じ名前の物)"));
        // ⋮: 上へ・下へ・消す。
        if (w::IconButton(c, base + ".menu", {row.Right() - 24, row.y + 2, 22, kLane - 4}, w::Icon::DotsVertical)) {
            menuActions_.clear();
            const size_t count = file_->tracks.size();
            menuActions_.push_back({Tr(L"上へ"), [this, i] { MoveTrack(i, -1); }, i > 0});
            menuActions_.push_back({Tr(L"下へ"), [this, i] { MoveTrack(i, +1); }, i + 1 < count});
            w::Action sep;
            sep.separator = true;
            menuActions_.push_back(sep);
            menuActions_.push_back({Tr(L"トラックを消す"), [this, i] { RemoveTrack(i); }});
            menu_.OpenAt(row.Right() - 24, row.Bottom());
        }
    }

    void MoveTrack(size_t i, int by) {
        const size_t j = static_cast<size_t>(static_cast<int>(i) + by);
        if (EditFile(TrU8("トラックを動かす"), 0, [i, j](TimelineFile& f) {
                if (i >= f.tracks.size() || j >= f.tracks.size()) return false;
                std::swap(f.tracks[i], f.tracks[j]);
                return true;
            })) {
            if (selection_.what != Pick::None && selection_.track == i) selection_.track = j;
        }
    }

    void RemoveTrack(size_t i) {
        if (EditFile(TrU8("トラックを消す"), 0, [i](TimelineFile& f) {
                if (i >= f.tracks.size()) return false;
                f.tracks.erase(f.tracks.begin() + static_cast<std::ptrdiff_t>(i));
                return true;
            })) {
            selection_ = {};
        }
    }

    void DeleteSelected() {
        const Selection s = selection_;
        if (s.what == Pick::Track) {
            RemoveTrack(s.track);
            return;
        }
        if (s.what == Pick::None) return;
        if (EditFile(TrU8("キーを消す"), 0, [s](TimelineFile& f) {
                if (s.track >= f.tracks.size()) return false;
                TimelineTrack& t = f.tracks[s.track];
                const auto erase = [&](auto& list) {
                    if (s.index >= list.size()) return false;
                    list.erase(list.begin() + static_cast<std::ptrdiff_t>(s.index));
                    return true;
                };
                switch (s.what) {
                    case Pick::Key: return erase(t.keys);
                    case Pick::Span: return erase(t.spans);
                    case Pick::Event: return erase(t.events);
                    default: return false;
                }
            })) {
            selection_ = {Pick::Track, s.track, 0};
        }
    }

    // 段 1 つ: キー・帯・イベント。押すと選ぶ・ドラッグで時刻を動かす・空いた所をダブルクリックで足す。
    void DrawLane(ui::Context& c, const Rect& lane, size_t i, const TimelineTrack& t, float length) {
        w::DrawSurface(c, lane, w::Surface::Sunken, 3.f);
        const std::string base = "tl.l." + std::to_string(i);
        const float mx = c.In().mouseX;
        bool overItem = false;
        // 帯 (有効)。
        for (size_t k = 0; k < t.spans.size(); ++k) {
            const TimelineSpan& s = t.spans[k];
            const float a = std::min(s.start, s.end), b = std::max(s.start, s.end);
            const float x0 = w::TimeStripX(lane, length, a), x1 = w::TimeStripX(lane, length, b);
            const Rect bar{x0, lane.y, std::max(4.f, x1 - x0), lane.h};
            const std::string id = base + ".s." + std::to_string(k);
            const auto bb = c.ButtonBehavior(c.MakeId(id), bar);
            overItem |= bb.hovered;
            const bool selected = selection_ == Selection{Pick::Span, i, k};
            w::DrawTimelineSpan(c, bar, Tr(L"有効"), selected, bb.hovered);
            if (bb.hovered) c.SetCursor(mx < bar.x + kEdge || mx > bar.Right() - kEdge ? ui::Cursor::SizeWE : ui::Cursor::Arrow);
            if (bb.held) {
                if (c.MousePressed()) {
                    selection_ = {Pick::Span, i, k};
                    BeginDrag(mx, {a, b});
                    dragEdge_ = mx < bar.x + kEdge ? -1 : mx > bar.Right() - kEdge ? 1 : 0;
                }
                const float dt = DragSeconds(lane, length, mx);
                if (std::abs(dt) > 0) {
                    const float na = dragEdge_ <= 0 ? RoundTime(dragFrom_[0] + dt, length) : dragFrom_[0];
                    const float nb = dragEdge_ >= 0 ? RoundTime(dragFrom_[1] + dt, length) : dragFrom_[1];
                    EditFile(TrU8("帯を動かす"), DragKey(), [i, k, na, nb](TimelineFile& f) {
                        if (i >= f.tracks.size() || k >= f.tracks[i].spans.size()) return false;
                        f.tracks[i].spans[k].start = std::min(na, nb);
                        f.tracks[i].spans[k].end = std::max(na, nb);
                        return true;
                    });
                }
            }
        }
        // キー (物の動き)。
        for (size_t k = 0; k < t.keys.size(); ++k) {
            const TimelineKey& key = t.keys[k];
            const float x = w::TimeStripX(lane, length, key.time);
            const Rect hit = w::TimelineKeyRect(lane, x);
            const auto kb = c.ButtonBehavior(c.MakeId(base + ".k." + std::to_string(k)), hit);
            overItem |= kb.hovered;
            const bool selected = selection_ == Selection{Pick::Key, i, k};
            w::DrawTimelineKey(c, lane, x, key.ease == KeyEase::Hold, selected, kb.hovered);
            if (kb.hovered) w::Tooltip(c, TrF(L"{:.2f} 秒", key.time));
            if (kb.held) {
                if (c.MousePressed()) {
                    selection_ = {Pick::Key, i, k};
                    BeginDrag(mx, {key.time, 0});
                }
                const float dt = DragSeconds(lane, length, mx);
                if (std::abs(dt) > 0) {
                    const float nt = RoundTime(dragFrom_[0] + dt, length);
                    EditFile(TrU8("キーを動かす"), DragKey(), [i, k, nt](TimelineFile& f) {
                        if (i >= f.tracks.size() || k >= f.tracks[i].keys.size()) return false;
                        f.tracks[i].keys[k].time = nt;
                        return true;
                    });
                }
            }
        }
        // イベント。
        for (size_t k = 0; k < t.events.size(); ++k) {
            const TimelineEvent& ev = t.events[k];
            const float x = w::TimeStripX(lane, length, ev.time);
            const Rect hit = w::TimelineEventRect(lane, x);
            const auto eb = c.ButtonBehavior(c.MakeId(base + ".e." + std::to_string(k)), hit);
            overItem |= eb.hovered;
            const bool selected = selection_ == Selection{Pick::Event, i, k};
            w::DrawTimelineEvent(c, lane, x, Utf8ToWide(ev.name), selected, eb.hovered);
            if (eb.held) {
                if (c.MousePressed()) {
                    selection_ = {Pick::Event, i, k};
                    BeginDrag(mx, {ev.time, 0});
                }
                const float dt = DragSeconds(lane, length, mx);
                if (std::abs(dt) > 0) {
                    const float nt = RoundTime(dragFrom_[0] + dt, length);
                    EditFile(TrU8("イベントを動かす"), DragKey(), [i, k, nt](TimelineFile& f) {
                        if (i >= f.tracks.size() || k >= f.tracks[i].events.size()) return false;
                        f.tracks[i].events[k].time = nt;
                        return true;
                    });
                }
            }
        }
        // 空いた所: 押すとトラックを選ぶ・ダブルクリックで足す。
        if (!overItem) {
            const auto lb = c.ButtonBehavior(c.MakeId(base), lane);
            if (lb.clicked) selection_ = {Pick::Track, i, 0};
            if (lb.doubleClicked) AddAt(i, RoundTime(w::TimeStripTime(lane, length, mx), length));
        }
    }

    void BeginDrag(float mouseX, std::array<float, 2> from) {
        ++gesture_;
        dragX_ = mouseX;
        dragFrom_ = from;
        dragEdge_ = 0;
    }
    // ドラッグで動いた秒 (押した所から)。
    float DragSeconds(const Rect& lane, float length, float mouseX) const {
        const float perSecond = std::max(1.f, (lane.w - 16.f) / std::max(0.1f, length));
        return (mouseX - dragX_) / perSecond;
    }

    void AddAt(size_t i, float t) {
        if (!file_ || i >= file_->tracks.size()) return;
        const TrackKind kind = file_->tracks[i].kind;
        const float length = LengthOf(*file_);
        size_t index = 0;
        const bool added = EditFile(kind == TrackKind::Motion ? TrU8("キーを足す") : kind == TrackKind::Active ? TrU8("帯を足す") : TrU8("イベントを足す"), 0,
                                    [&](TimelineFile& f) {
                                        if (i >= f.tracks.size()) return false;
                                        TimelineTrack& track = f.tracks[i];
                                        switch (track.kind) {
                                            case TrackKind::Motion: {
                                                // 今のキーの間の値 (無ければ 0 と大きさ 1)。
                                                const MotionValue v = SampleMotion(track.keys, t).value_or(MotionValue{});
                                                index = SetKeyAt(track, t, v, 7);
                                                return true;
                                            }
                                            case TrackKind::Active: {
                                                TimelineSpan s;
                                                s.start = t;
                                                s.end = std::min(length, t + 1.f);
                                                if (s.end - s.start < 0.05f) s.start = std::max(0.f, s.end - 1.f);
                                                track.spans.push_back(s);
                                                index = track.spans.size() - 1;
                                                return true;
                                            }
                                            case TrackKind::Event: {
                                                TimelineEvent e;
                                                e.time = t;
                                                track.events.push_back(std::move(e));
                                                index = track.events.size() - 1;
                                                return true;
                                            }
                                        }
                                        return false;
                                    });
        if (added) selection_ = {kind == TrackKind::Motion ? Pick::Key : kind == TrackKind::Active ? Pick::Span : Pick::Event, i, index};
    }

    // --- 右の欄 (選んだ物の値: インスペクターと同じ描き方) ------------------------------------------

    void DrawSide(ui::Context& c, const Rect& r) {
        w::DrawSurface(c, r, w::Surface::Panel, 4.f);
        std::vector<inspector::Block> blocks;
        inspector::Block b;
        const TimelineTrack* t = selection_.what != Pick::None && selection_.track < file_->tracks.size() ? &file_->tracks[selection_.track] : nullptr;
        switch (t ? selection_.what : Pick::None) {
            case Pick::Key:
                keyCopy_ = t->keys[selection_.index];
                b.type = &reflect::TypeOf<TimelineKey>();
                b.object = &keyCopy_;
                b.title = Tr(L"キー");
                break;
            case Pick::Span:
                spanCopy_ = t->spans[selection_.index];
                b.type = &reflect::TypeOf<TimelineSpan>();
                b.object = &spanCopy_;
                b.title = Tr(L"帯");
                break;
            case Pick::Event:
                eventCopy_ = t->events[selection_.index];
                b.type = &reflect::TypeOf<TimelineEvent>();
                b.object = &eventCopy_;
                b.title = Tr(L"イベントのキー");
                break;
            case Pick::Track:
                trackCopy_ = *t;
                b.type = &reflect::TypeOf<TimelineTrack>();
                b.object = &trackCopy_;
                b.title = Tr(L"トラック");
                b.fields = {"role", "mute", "space", "position", "rotation", "scale"};
                break;
            case Pick::None:
                fileCopy_ = *file_;
                b.type = &reflect::TypeOf<TimelineFile>();
                b.object = &fileCopy_;
                b.title = Tr(L"タイムライン");
                b.fields = {"length"};
                b.note = Tr(L"トラック・キーを押すと、その値をここで直せます");
                break;
        }
        blocks.push_back(std::move(b));
        const auto edit = inspector::Draw(c, inspector_, r.Inset(6, 6, 6, 6), blocks);
        if (!edit) return;
        const Selection s = selection_;
        const reflect::TypeDesc* type = blocks.front().type;
        EditFile(edit->label, edit->merge, [&](TimelineFile& f) {
            void* object = nullptr;
            TimelineTrack* track = s.track < f.tracks.size() ? &f.tracks[s.track] : nullptr;
            switch (track ? s.what : Pick::None) {
                case Pick::Key: object = s.index < track->keys.size() ? &track->keys[s.index] : nullptr; break;
                case Pick::Span: object = s.index < track->spans.size() ? &track->spans[s.index] : nullptr; break;
                case Pick::Event: object = s.index < track->events.size() ? &track->events[s.index] : nullptr; break;
                case Pick::Track: object = track; break;
                case Pick::None: object = s.what == Pick::None ? &f : nullptr; break;
            }
            if (!object) return false;
            const reflect::PathTarget pt = reflect::Resolve(*type, object, nullptr, edit->path);
            if (!pt.field) return false;
            reflect::LoadField(*pt.field, pt.owner, edit->after, nullptr, nullptr);
            return true;
        });
        c.RequestRedraw();
    }

    // --- 試し見 ---------------------------------------------------------------------------------

    void Advance(ui::Context& c) {
        const double now = c.Time();
        if (!playing_) {
            lastTick_ = now;
            return;
        }
        const float length = LengthOf(*file_);
        const float dt = static_cast<float>(std::clamp(now - lastTick_, 0.0, 0.1));
        lastTick_ = now;
        time_ += dt;
        if (time_ >= length) {
            if (loopPreview_) {
                time_ = std::fmod(time_, length);
            } else {
                time_ = length;
                playing_ = false;
            }
        }
        c.RequestAnimation();
    }

    void ApplyPreview(SceneViewHost& host) {
        if (!host.hold || !host.holding || !host.heldScene) return;
        const Director* d = DirectorOf(host.scene, director_);
        if (!d) return;
        loopPreview_ = d->afterEnd == AfterEnd::Loop;
        Scene& scene = *host.heldScene;
        const RuntimeRegistry* registry = &host.host.Registry();
        const MotionAccess& access = TweenMotionAccess();
        std::vector<int> entityOf = ResolveRoles(scene, *file_, *d, director_);
        if (!holdId_ || !host.holding(holdId_)) {
            // 持ち直す (履歴が動いた・選んだ物が変わった: ゲーム制作が戻した)。今の値が始めの値。
            preview_ = std::make_shared<Preview>();
            preview_->registry = registry;
            preview_->scene = &scene;
            preview_->rest = ReadRest(scene, registry, access, *file_, entityOf);
            preview_->undo = host.host.History().UndoCount();
            preview_->changes = host.host.History().Changes();
            holdId_ = host.hold([p = preview_](Scene& s) { RestorePreview(*p, s); });
            applied_.clear();
        } else {
            // ギズモでドラッグしている最中の物 (書いた値から変わっている) は、このフレームは当てない。
            for (const auto& [e, value] : preview_->written) {
                const std::optional<MotionValue> now = access.read(scene, registry, e);
                if (!now || SameChannels(*now, value, preview_->which[e])) continue;
                for (int& x : entityOf) {
                    if (x == e) x = 0;
                }
            }
        }
        std::unordered_set<int> touched;
        ApplyAt(scene, registry, access, *file_, time_, entityOf, preview_->rest, &touched);
        // 書いた値を覚える (戻す時に、書いたままか見る)。
        std::map<int, unsigned> which;
        std::unordered_set<int> actives;
        for (size_t i = 0; i < file_->tracks.size() && i < entityOf.size(); ++i) {
            const TimelineTrack& t = file_->tracks[i];
            if (t.mute || entityOf[i] == 0) continue;
            if (t.kind == TrackKind::Motion && !t.keys.empty()) which[entityOf[i]] |= WhichOf(t);
            if (t.kind == TrackKind::Active) actives.insert(entityOf[i]);
        }
        for (const int e : touched) {
            if (const auto it = which.find(e); it != which.end() && it->second) {
                if (const std::optional<MotionValue> now = access.read(scene, registry, e)) {
                    preview_->written[e] = *now;
                    preview_->which[e] = it->second;
                }
            }
            if (actives.contains(e)) {
                if (const SceneEntity* se = scene.Find(e)) preview_->active[e] = se->data.active;
            }
        }
        // 変わった時だけ描き直す (シーンビューがタブより先に描いたフレームの分)。
        std::string applied = std::format("{}|{}", time_, bytes_.size());
        applied += bytes_;
        if (applied != applied_) {
            applied_ = std::move(applied);
            host.host.Redraw();
        }
    }

    void StopPreview(SceneViewHost& host, bool resetTime) {
        if (holdId_ && host.release) host.release(holdId_);
        holdId_ = 0;
        preview_.reset();
        previewing_ = false;
        playing_ = false;
        if (resetTime) time_ = 0;
    }

    // 試し見の物を、ギズモ・インスペクターで動かした (ゲーム制作が試し見を戻した時に見つけた): 物を動かす編集を取り消して、
    // 物は試し見の前の値に戻す。記録中なら、動かした値を今の時刻のキーにする。
    void Recorded(SceneViewHost& host) {
        if (!preview_ || preview_->moved.empty()) return;
        std::map<int, MotionValue> moved = std::move(preview_->moved);
        preview_->moved.clear();
        if (!host.heldScene || host.playing || !file_) return;
        auto& history = host.host.History();
        // 積んだ編集 (Undo・Redo でない) の時だけ。Undo・Redo で変わった値は、そのまま次の始めの値になる。
        const bool pushed = history.RedoCount() == 0 && history.UndoCount() >= preview_->undo && history.Changes() != preview_->changes;
        if (!pushed) return;
        host.host.UndoRedo(false);
        Scene& scene = *host.heldScene;
        const RuntimeRegistry* registry = &host.host.Registry();
        const MotionAccess& access = TweenMotionAccess();
        for (const auto& [e, value] : moved) {
            const auto rest = preview_->rest.find(e);
            if (rest != preview_->rest.end() && rest->second.motion) access.write(scene, registry, e, *rest->second.motion, preview_->which[e]);
        }
        if (!record_) {
            log::Info("タイムライン: 試し見の間は、トラックで動かす物は動かせません (● 記録 を入れると、動かした値が今の時刻のキーになります。■ で試し見をやめると動かせます)");
            return;
        }
        const Director* d = DirectorOf(host.scene, director_);
        if (!d) return;
        const std::vector<int> entityOf = ResolveRoles(scene, *file_, *d, director_);
        const float t = time_;
        const auto rest = preview_->rest;
        if (recordFrame_ + 1 != frame_) ++gesture_;
        recordFrame_ = frame_;
        size_t last = 0, count = 0, lastTrack = 0;
        EditFile(TrU8("キーを記録"), editor::AssetContentCommand::MergeKey("timeline.record") ^ (gesture_ * 0x9E3779B97F4A7C15ull), [&](TimelineFile& f) {
            for (size_t i = 0; i < f.tracks.size() && i < entityOf.size(); ++i) {
                TimelineTrack& track = f.tracks[i];
                const auto it = moved.find(entityOf[i]);
                if (track.kind != TrackKind::Motion || track.mute || it == moved.end()) continue;
                const auto r = rest.find(it->first);
                const MotionValue start = r != rest.end() && r->second.motion ? *r->second.motion : it->second;
                last = SetKeyAt(track, t, KeyFromValue(track.space, it->second, start), WhichOf(track));
                lastTrack = i;
                ++count;
            }
            return count > 0;
        });
        if (count == 1) selection_ = {Pick::Key, lastTrack, last};
    }

    editor::SoftwareHost* host_ = nullptr;
    bool drawn_ = false;
    std::vector<int> directors_;
    int director_ = 0;
    int pickedDirector_ = 0;
    AssetRef ref_;
    std::optional<TimelineFile> file_;
    std::string bytes_;
    std::string loadError_;
    Selection selection_;
    std::optional<std::pair<TrackKind, int>> addTrack_;  // メニューで選んだ (次に描く時に足す)
    w::Popup menu_;
    std::vector<w::Action> menuActions_;
    inspector::State inspector_;
    TimelineKey keyCopy_;
    TimelineSpan spanCopy_;
    TimelineEvent eventCopy_;
    TimelineTrack trackCopy_;
    TimelineFile fileCopy_;
    // 試し見。
    float time_ = 0;
    bool previewing_ = false;
    bool playing_ = false;
    bool loopPreview_ = false;
    bool record_ = false;
    double lastTick_ = 0;
    uint64_t holdId_ = 0;
    std::shared_ptr<Preview> preview_;
    std::string applied_;  // 最後に当てた時刻とファイル (変わった時だけ描き直す)
    // ドラッグ。
    uint64_t gesture_ = 0;
    float dragX_ = 0;
    std::array<float, 2> dragFrom_{};
    int dragEdge_ = 0;
    uint64_t frame_ = 0, recordFrame_ = 0;
};

}  // namespace

std::unique_ptr<game_production::SceneView> CreateTimelineTab() { return std::make_unique<TimelineTab>(); }

}  // namespace rm::timeline
