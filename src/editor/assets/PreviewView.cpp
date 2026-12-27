#include "editor/assets/PreviewView.h"

#include "base/Utf.h"
#include "editor/assets/AssetPanel.h"
#include "editor/assets/AssetViews.h"
#include "editor/lang/Lang.h"
#include "editor/widgets/Theme.h"
#include "platform/Shell.h"

#include <algorithm>
#include <cmath>

namespace fs = std::filesystem;

namespace rm::editor {

using ui::Rect;

namespace {

constexpr float kHeaderH = 28;
constexpr float kSplit = 5;       // つかめる区切りの幅
constexpr float kLeastW = 180, kLeastH = 120;
constexpr float kAssetsKeep = 375;     // アセットのパネルに残す幅
constexpr float kInspectorKeep = 160;  // インスペクターに残す高さ
constexpr double kLookEvery = 0.5;     // ファイルが変わったかを見る間隔 (秒)

ui::TextStyle Style(float size, ui::Color color) {
    ui::TextStyle s;
    s.size = size;
    s.color = color;
    return s;
}

}  // namespace

PreviewView::PreviewView(AssetLibrary& library, Thumbnails& thumbnails, const PluginRegistry& registry, std::function<void()> redraw)
    : lib_(library), thumbnails_(thumbnails), registry_(registry), redraw_(std::move(redraw)), wake_([this] { redraw_(); }) {}

void PreviewView::SetShown(bool shown) {
    if (!shown) {
        SetPopped(false);
        part_.reset();
    }
    shown_ = shown;
    redraw_();
}

void PreviewView::MoveTo(PreviewPlace place) {
    place_ = place;
    SetPopped(false);
    redraw_();
}

void PreviewView::SetPopped(bool popped) {
    if (popped == popped_) return;
    popped_ = popped;
    if (popped) shown_ = true;
    if (onPopup) onPopup(popped);
    redraw_();
}

AssetViewRequest PreviewView::RequestFor(const asset::Entry& e) {
    if (assetsVersion_ != lib_.Version() || !assets_) {
        assetsVersion_ = lib_.Version();
        auto all = std::make_shared<std::unordered_map<std::string, fs::path>>();
        for (const asset::Entry& a : lib_.Index().Entries()) {
            if (!a.folder) all->emplace(a.guid, lib_.FullPath(a));
        }
        assets_ = std::move(all);
    }
    AssetViewRequest r;
    r.guid = e.guid;
    r.file = lib_.FullPath(e);
    r.root = lib_.Root();
    r.kind = asset::KindOf(e.path, e.folder);
    if (lib_.HasQueuedContent(e.guid)) r.content = lib_.Content(e.guid);
    r.import = lib_.Import(e.guid);
    r.find = [assets = assets_](std::string_view guid) {
        const auto it = assets->find(std::string(guid));
        return it == assets->end() ? fs::path() : it->second;
    };
    r.gfx = &thumbnails_.Graphics();
    r.registry = &registry_;
    r.thumbnails = &thumbnails_;
    r.volume = &volume_;
    r.redraw = wake_.Signal();
    return r;
}

void PreviewView::Keep(const asset::Entry& e) {
    const double now = platform::NowSeconds();
    const uint64_t generation = thumbnails_.Graphics().Generation();
    const bool other = !part_ || guid_ != e.guid || path_ != e.path || generation_ != generation;
    if (!other && now - checkedAt_ < kLookEvery) return;
    checkedAt_ = now;
    std::error_code ec;
    const auto time = fs::last_write_time(lib_.FullPath(e), ec);
    const auto queued = lib_.HasQueuedContent(e.guid) ? lib_.Content(e.guid) : std::nullopt;
    const size_t content = queued ? std::hash<std::string>{}(*queued) | 1 : 0;
    // (取り込みの設定の編集が待っている間は待つ: 部品によっては .meta を読むので、書かれてから読み直す)
    const bool waiting = lib_.HasQueuedImport(e.guid);
    std::string import = !waiting ? json::Write(lib_.Import(e.guid)) : other ? std::string() : import_;
    const bool changed = time != time_ || content != content_ || import != import_;
    if (!other && !changed) return;
    time_ = time;
    content_ = content;
    import_ = std::move(import);
    if (!other && part_->Refresh(RequestFor(e))) return;
    part_.reset();  // (先に消す: 音の装置や GPU のメモリを 2 つ分持たない)
    guid_ = e.guid;
    path_ = e.path;
    generation_ = generation;
    part_ = OpenAssetView(RequestFor(e));
}

void PreviewView::DrawHeader(ui::Context& c, const Rect& r) {
    w::DrawBar(c, r, theme::Sidebar);
    Rect in = r.Inset(8, 2, 2, 2);
    const Rect more = ui::TakeRight(in, 24);
    if (w::IconButton(c, "preview.more", more, w::Icon::DotsVertical)) {
        actions_.clear();
        const auto to = [this](std::wstring label, PreviewPlace place) {
            w::Action a;
            a.label = (!popped_ && place_ == place ? L"✓ " : L"　 ") + std::move(label);
            a.run = [this, place] { MoveTo(place); };
            actions_.push_back(std::move(a));
        };
        to(Tr(L"アセットの右側に出す"), PreviewPlace::Assets);
        to(Tr(L"インスペクターの下に出す"), PreviewPlace::Inspector);
        w::Action pop;
        pop.label = (popped_ ? L"✓ " : L"　 ") + Tr(L"別の窓に出す");
        pop.run = [this] { SetPopped(true); };
        actions_.push_back(std::move(pop));
        w::Action line;
        line.separator = true;
        actions_.push_back(std::move(line));
        w::Action hide;
        hide.label = L"　 " + Tr(L"プレビューを隠す");
        hide.run = [this] { SetShown(false); };
        actions_.push_back(std::move(hide));
        menu_.OpenAt(more.x, more.Bottom());
    }
    const Rect pop = ui::TakeRight(in, 24);
    if (w::IconButton(c, "preview.window", pop, popped_ ? w::Icon::PopIn : w::Icon::PopOut)) SetPopped(!popped_);
    if (c.IsHovered(pop)) w::Tooltip(c, popped_ ? Tr(L"元の場所に戻す") : Tr(L"別の窓に出す"));

    const asset::Entry* e = target_.empty() ? nullptr : lib_.Index().ByGuid(target_);
    if (e && !e->folder) {
        const asset::Kind kind = asset::KindOf(e->path, false);
        w::DrawIcon(c, ui::TakeLeft(in, 18), IconOf(kind), theme::TextDim);
        ui::TakeLeft(in, 4);
        c.P().Text(in, lib_.NameOf(*e), Style(12, theme::Text));
    } else {
        c.P().Text(in, Tr(L"プレビュー"), Style(12, theme::TextDim));
    }
}

void PreviewView::Draw(ui::Context& c, const Rect& r) {
    drawnAt_ = platform::NowSeconds();
    drawn_ = r;
    Rect area = r;
    const Rect header = ui::TakeTop(area, kHeaderH);
    DrawHeader(c, header);
    w::Separator(c, header.x, header.Bottom() - 1, header.w);
    const asset::Entry* e = target_.empty() ? nullptr : lib_.Index().ByGuid(target_);
    if (!e || e->folder) {
        part_.reset();
        DrawViewMessage(c, area, Tr(L"ファイルを 1 つ選ぶと、ここに中身が出ます。"));
    } else {
        Keep(*e);
        c.PushClip(area);
        c.PushId("preview.part");
        c.PushId(e->guid);  // (スクロールの位置などは、アセットごと)
        const size_t ids = c.IdDepth(), clips = c.ClipDepth();
        part_->Draw(c, area);
        c.RestoreDepths(ids, clips);
        c.PopId();
        c.PopId();
        c.PopClip();
    }
    w::ActionMenu(c, menu_, actions_);
}

void PreviewView::DrawBeside(ui::Context& c, Rect& area) {
    if (!InPanel(PreviewPlace::Assets) || !FitsAssets(area)) return;
    const float most = std::max(kLeastW, area.w - kAssetsKeep - kSplit);
    const Rect all = area;
    const Rect box = ui::TakeRight(area, std::clamp(width_, kLeastW, most));
    const Rect split = ui::TakeRight(area, kSplit);
    const auto b = c.ButtonBehavior(c.MakeId("preview.split"), split);
    if (b.hovered || b.held) c.SetCursor(ui::Cursor::SizeWE);
    if (b.held && c.In().down[0]) {
        const float wanted = std::clamp(all.Right() - c.In().mouseX, kLeastW, most);
        if (wanted != width_) {
            width_ = wanted;
            c.RequestRedraw();
        }
    }
    w::VSeparator(c, split.x + 2, split.y, split.h);
    Draw(c, box);
}

void PreviewView::DrawBelow(ui::Context& c, Rect& area) {
    if (!InPanel(PreviewPlace::Inspector) || !FitsInspector(area)) return;
    const float most = std::max(kLeastH, area.h - kInspectorKeep - kSplit);
    const Rect all = area;
    const Rect box = ui::TakeBottom(area, std::clamp(height_, kLeastH, most));
    const Rect split = ui::TakeBottom(area, kSplit);
    const auto b = c.ButtonBehavior(c.MakeId("preview.split"), split);
    if (b.hovered || b.held) c.SetCursor(ui::Cursor::SizeNS);
    if (b.held && c.In().down[0]) {
        const float wanted = std::clamp(all.Bottom() - c.In().mouseY, kLeastH, most);
        if (wanted != height_) {
            height_ = wanted;
            c.RequestRedraw();
        }
    }
    w::Separator(c, split.x, split.y + 2, split.w);
    Draw(c, box);
}

void PreviewView::Tick(ui::Context& c) {
    if (!part_ || !part_->Playing()) return;
    if (platform::NowSeconds() - drawnAt_ > 0.5) {
        part_->Pause();  // (別のタブを前に出した・パネルを小さくした・別のものを選んだ)
    } else {
        c.RequestFrameAfter(0.3);
    }
}

json::Value PreviewView::SaveState() const {
    json::Value v = saved_.IsObject() ? saved_ : json::Value::MakeObject();
    v.Set("place", place_ == PreviewPlace::Inspector ? "inspector" : "assets");
    v.Set("shown", shown_);
    v.Set("width", static_cast<double>(std::round(width_)));
    v.Set("height", static_cast<double>(std::round(height_)));
    v.Set("volume", std::round(volume_ * 100.0) / 100.0);
    if (window.w > 0) {
        json::Value r = json::Value::MakeArray();
        for (const int n : {window.x, window.y, window.w, window.h}) r.Push(n);
        v.Set("window", std::move(r));
    }
    return v;
}

void PreviewView::LoadState(const json::Value& v) {
    if (!v.IsObject()) return;
    saved_ = v;
    place_ = v.Get("place").AsString() == "inspector" ? PreviewPlace::Inspector : PreviewPlace::Assets;
    shown_ = v.Get("shown").AsBool(true);
    width_ = std::clamp(static_cast<float>(v.Get("width").AsDouble(width_)), kLeastW, 4000.f);
    height_ = std::clamp(static_cast<float>(v.Get("height").AsDouble(height_)), kLeastH, 4000.f);
    volume_ = std::clamp(static_cast<float>(v.Get("volume").AsDouble(volume_)), 0.f, 1.f);
    if (const json::Value& r = v.Get("window"); r.IsArray() && r.Size() == 4 && r.At(2).AsInt() >= 100 && r.At(3).AsInt() >= 100) {
        window = {static_cast<int>(r.At(0).AsInt()), static_cast<int>(r.At(1).AsInt()), static_cast<int>(r.At(2).AsInt()), static_cast<int>(r.At(3).AsInt())};
    }
}

}  // namespace rm::editor
