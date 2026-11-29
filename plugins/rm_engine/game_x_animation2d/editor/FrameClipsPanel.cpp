#include "rm_engine/game_x_animation2d/editor/FrameClipsPanel.h"

#include "base/Json.h"
#include "base/Utf.h"
#include "core/reflect/Data.h"
#include "editor/lang/Lang.h"
#include "editor/widgets/Theme.h"
#include "editor/widgets/Widgets.h"
#include "platform/Gfx.h"
#include "platform/Shell.h"
#include "rm_engine/game_x_2d/editor/EditorImages2D.h"
#include "rm_engine/space2d/runtime/Atlas.h"
#include "rm_engine/space2d/runtime/FrameClip.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <memory>
#include <string>

namespace rm::game_x_animation2d {

namespace {

namespace theme = editor::theme;
namespace w = editor::w;
using editor::Tr;
using editor::TrF;
using space2d::FrameClip;
using space2d::FrameClipSet;
using ui::Rect;

constexpr float kRow = 24.f, kGap = 6.f, kGridMax = 260.f, kNoteH = 18.f;

struct Panel {
    editor::AssetContentAccess access;
    std::string bytes;  // 読んだ中身
    FrameClipSet set;
    reflect::Unknowns unknowns;
    bool ok = false;
    int clip = 0;  // 選んだクリップ
    // 欄のブロックが見せる写し。
    FrameClipSet shownSet;
    reflect::Unknowns shownSetUnknowns;
    FrameClip shownClip;
    reflect::Unknowns shownClipUnknowns;
    game_x_2d::EditorImages2D images;
    game_x_2d::Image2D imageCopy;  // このフレームの画像 (無い: bitmap が null)
    uint64_t merge = 0;

    // 今の中身を読み直す (変わったときだけ)。
    void Load() {
        const auto now = access.content();
        if (!now) {
            ok = false;
            return;
        }
        if (*now == bytes && ok) return;
        bytes = *now;
        unknowns = {};
        auto read = space2d::ReadFrameClips(bytes, nullptr, &unknowns);
        ok = read.has_value();
        if (ok) set = std::move(*read);
        clip = std::clamp(clip, 0, std::max(0, static_cast<int>(set.clips.size()) - 1));
    }
    // 今の中身を `change` で変えて書く (Undo の 1 件)。
    void Change(const std::function<void(FrameClipSet&)>& change, std::string label, uint64_t mergeKey = 0) {
        Load();
        if (!ok) return;
        FrameClipSet next = set;
        change(next);
        access.set(space2d::WriteFrameClips(next, &unknowns), std::move(label), mergeKey);
        Load();
    }
};

const FrameClip* Selected(const Panel& s) {
    return s.clip >= 0 && static_cast<size_t>(s.clip) < s.set.clips.size() ? &s.set.clips[static_cast<size_t>(s.clip)] : nullptr;
}

// 画像の格子の拡大率 (幅に合わせ、縦は kGridMax まで)。
float GridZoom(const game_x_2d::Image2D& img, float bw, float bh, float width) {
    if (!img.bitmap || bw <= 0 || bh <= 0) return 1;
    return std::min(width / bw, kGridMax / bh);
}

float Height(Panel& s, float width) {
    const float bw = s.imageCopy.bitmap ? s.imageCopy.bitmap->GetSize().width : 0, bh = s.imageCopy.bitmap ? s.imageCopy.bitmap->GetSize().height : 0;
    const float grid = s.imageCopy.bitmap ? bh * GridZoom(s.imageCopy, bw, bh, width) : kRow * 2;
    const FrameClip* clip = Selected(s);
    const float strip = clip ? w::FrameStripHeight(width, std::max<size_t>(1, clip->frames.size())) : 0;
    return kNoteH + grid + kGap + static_cast<float>(s.set.clips.size()) * kRow + kRow + kGap * 2 + kNoteH + strip + kGap + kRow;
}

void Note(ui::Context& c, const Rect& r, const std::wstring& text, Color color = theme::TextDim) {
    ui::TextStyle st;
    st.size = 11;
    st.color = color;
    st.wrap = true;
    c.P().Text(r, text, st);
}

void Draw(ui::Context& c, const Rect& r, Panel& s) {
    auto& p = c.P();
    s.Load();
    s.images.Begin(platform::NowSeconds(), reinterpret_cast<uint64_t>(p.DC()), "コマのクリップ集");
    const game_x_2d::Image2D* img = s.images.Get(c, s.set.image, s.access.assetFile);
    s.imageCopy = img ? *img : game_x_2d::Image2D{};
    float y = r.y;
    Note(c, {r.x, y, r.w, kNoteH}, Tr(L"格子を押す (ドラッグで並べて) と、選んだクリップの並びに足します"));
    y += kNoteH;
    const int cols = std::max(1, s.set.columns), rows = std::max(1, s.set.rows);
    float bw = 0, bh = 0;
    if (img && img->bitmap) {
        const D2D1_SIZE_F size = img->bitmap->GetSize();
        bw = size.width, bh = size.height;
        const float zoom = GridZoom(*img, bw, bh, r.w);
        w::TileGridCut cut;
        cut.columns = cols;
        cut.rows = rows;
        cut.cellW = std::floor(bw / static_cast<float>(cols));
        cut.cellH = std::floor(bh / static_cast<float>(rows));
        cut.zoom = zoom;
        w::TileSelection pick{0, 0, 0, 0};
        if (w::TilePalette(c, "grid", {r.x, y, bw * zoom, bh * zoom}, img->bitmap, img->sharp, cut, pick) && pick.width > 0 && Selected(s)) {
            std::vector<int> add;
            for (int row = pick.row; row < pick.row + pick.height; ++row) {
                for (int col = pick.column; col < pick.column + pick.width; ++col) add.push_back(row * cols + col);
            }
            const int at = s.clip;
            s.Change([at, add](FrameClipSet& n) {
                if (at >= 0 && static_cast<size_t>(at) < n.clips.size()) n.clips[static_cast<size_t>(at)].frames.insert(n.clips[static_cast<size_t>(at)].frames.end(), add.begin(), add.end());
            }, "コマを足す");
        }
        y += bh * zoom + kGap;
    } else {
        Note(c, {r.x, y, r.w, kRow * 2}, s.set.image.Empty() ? Tr(L"上の「画像」に、スプライトシートの画像を入れます (アセットのパネルからドラッグ)")
                                                          : Tr(L"画像を読んでいます…"));
        y += kRow * 2 + kGap;
    }
    // クリップの一覧。
    for (size_t i = 0; i < s.set.clips.size(); ++i) {
        const FrameClip& clip = s.set.clips[i];
        const Rect row{r.x, y, r.w, kRow};
        c.PushId(static_cast<uint64_t>(100 + i));
        if (w::Selectable(c, "clip", row, static_cast<int>(i) == s.clip).clicked) {
            s.clip = static_cast<int>(i);
            c.RequestRedraw();
        }
        ui::TextStyle name;
        name.size = 12;
        name.color = theme::Text;
        name.v = ui::VAlign::Center;
        p.Text({row.x + 8, row.y, row.w - 90, row.h}, Utf8ToWide(clip.name.empty() ? std::string("-") : clip.name), name);
        ui::TextStyle count = name;
        count.color = theme::TextDim;
        count.h = ui::HAlign::Right;
        p.Text({row.Right() - 86, row.y, 78, row.h},
               clip.frames.empty() ? Tr(L"全部のコマ") : TrF(L"{} コマ", clip.frames.size()), count);
        c.PopId();
        y += kRow;
    }
    const std::wstring addClip = Tr(L"＋ クリップを足す");
    if (w::Button(c, "add_clip", {r.x, y, w::ButtonWidth(c, addClip), kRow - 2}, addClip)) {
        s.Change([](FrameClipSet& n) {
            FrameClip clip;
            for (int k = 1;; ++k) {
                clip.name = k == 1 ? "clip" : std::format("clip{}", k);
                if (space2d::FindFrameClip(n, clip.name) < 0 || n.clips.empty()) break;
            }
            n.clips.push_back(std::move(clip));
        }, "クリップを足す");
        s.clip = static_cast<int>(s.set.clips.size()) - 1;
        c.RequestRedraw();
    }
    y += kRow + kGap * 2;
    // 選んだクリップの並び。
    const FrameClip* clip = Selected(s);
    if (!clip) {
        Note(c, {r.x, y, r.w, kNoteH}, Tr(L"クリップを足すと、ここに並びが出ます"));
        return;
    }
    Note(c, {r.x, y, r.w, kNoteH},
         clip->frames.empty() ? TrF(L"「{}」の並び: 空 (画像の全部のコマを順に)", Utf8ToWide(clip->name))
                              : TrF(L"「{}」の並び (ドラッグで入れ替え・× で外す)", Utf8ToWide(clip->name)));
    y += kNoteH;
    std::vector<Rect> cells;
    for (const int index : clip->frames) {
        const space2d::PixelRect px = space2d::CellOf(static_cast<uint32_t>(bw), static_cast<uint32_t>(bh), cols, rows, index);
        cells.push_back({static_cast<float>(px.x), static_cast<float>(px.y), static_cast<float>(px.w), static_cast<float>(px.h)});
    }
    const float stripH = w::FrameStripHeight(r.w, std::max<size_t>(1, clip->frames.size()));
    const w::FrameStripResult got = w::FrameStrip(c, "strip", {r.x, y, r.w, stripH}, img ? img->bitmap : nullptr, img && img->sharp, cells, clip->frames);
    const int at = s.clip;
    if (got.removed >= 0) {
        s.Change([at, k = got.removed](FrameClipSet& n) {
            auto& frames = n.clips[static_cast<size_t>(at)].frames;
            if (static_cast<size_t>(k) < frames.size()) frames.erase(frames.begin() + k);
        }, "コマを外す");
        c.RequestRedraw();
    } else if (got.moveFrom >= 0) {
        s.Change([at, from = got.moveFrom, to = got.moveTo](FrameClipSet& n) {
            auto& frames = n.clips[static_cast<size_t>(at)].frames;
            if (static_cast<size_t>(from) >= frames.size() || static_cast<size_t>(to) >= frames.size()) return;
            const int v = frames[static_cast<size_t>(from)];
            frames.erase(frames.begin() + from);
            frames.insert(frames.begin() + to, v);
        }, "コマを並べ替える");
        c.RequestRedraw();
    }
    y += stripH + kGap;
    const std::wstring clear = Tr(L"並びを空に");
    if (w::Button(c, "clear", {r.x, y, w::ButtonWidth(c, clear), kRow - 2}, clear, w::ButtonKind::Secondary, !Selected(s)->frames.empty())) {
        s.Change([at](FrameClipSet& n) { n.clips[static_cast<size_t>(at)].frames.clear(); }, "並びを空にする");
        c.RequestRedraw();
    }
}

}  // namespace

std::function<std::vector<editor::InspectBlock>()> OpenFrameClips(const editor::AssetContentAccess& access) {
    auto s = std::make_shared<Panel>();
    s->access = access;
    return [s] {
        std::vector<editor::InspectBlock> out;
        s->Load();
        if (!s->ok) return out;
        // 画像と切り方 (欄は FrameClipSet の定義から)。
        s->shownSet = s->set;
        s->shownSetUnknowns = {};
        editor::InspectBlock image;
        image.type = &reflect::TypeOf<FrameClipSet>();
        image.title = Tr(L"コマのクリップ集");
        image.note = Tr(L"部品「スプライトのアニメーター」の「コマのクリップ集」に入れます。変えると使っている所にすぐ出て、Ctrl+Z で戻せます");
        image.resolve = [s]() -> reflect::EditTarget { return {&s->shownSet, &s->shownSetUnknowns}; };
        image.onEdit = [s](editor::InspectBlock::Change ch) {
            s->Change([&](FrameClipSet& n) {
                reflect::Unknowns u;
                const reflect::PathTarget pt = reflect::Resolve(reflect::TypeOf<FrameClipSet>(), &n, &u, ch.path);
                if (pt.field) reflect::LoadField(*pt.field, pt.owner, ch.after, pt.unknowns, nullptr);
            }, ch.label, ch.merge);
        };
        out.push_back(std::move(image));
        // 格子・一覧・帯 (自分で描く)。
        editor::InspectBlock frames;
        frames.title = Tr(L"コマとクリップ");
        frames.customHeight = [s](ui::Context&, float width) { return Height(*s, width); };
        frames.customDraw = [s](ui::Context& c, const Rect& r) { Draw(c, r, *s); };
        out.push_back(std::move(frames));
        // 選んだクリップの欄。
        if (const FrameClip* clip = Selected(*s)) {
            s->shownClip = *clip;
            s->shownClipUnknowns = {};
            editor::InspectBlock fields;
            fields.type = &reflect::TypeOf<FrameClip>();
            fields.title = TrF(L"クリップ「{}」", Utf8ToWide(clip->name));
            fields.resolve = [s]() -> reflect::EditTarget { return {&s->shownClip, &s->shownClipUnknowns}; };
            const int at = s->clip;
            w::Action copy;
            copy.label = Tr(L"複製");
            copy.run = [s, at] {
                s->Change([at](FrameClipSet& n) {
                    if (static_cast<size_t>(at) >= n.clips.size()) return;
                    FrameClip c2 = n.clips[static_cast<size_t>(at)];
                    c2.name += " 2";
                    n.clips.insert(n.clips.begin() + at + 1, std::move(c2));
                }, "クリップを複製");
                s->clip = at + 1;
            };
            fields.menu.push_back(std::move(copy));
            w::Action remove;
            remove.label = Tr(L"削除");
            remove.run = [s, at] {
                s->Change([at](FrameClipSet& n) {
                    if (static_cast<size_t>(at) < n.clips.size()) n.clips.erase(n.clips.begin() + at);
                }, "クリップを消す");
            };
            fields.menu.push_back(std::move(remove));
            fields.onEdit = [s, at](editor::InspectBlock::Change ch) {
                s->Change([&](FrameClipSet& n) {
                    if (static_cast<size_t>(at) >= n.clips.size()) return;
                    reflect::Unknowns u;
                    const reflect::PathTarget pt = reflect::Resolve(reflect::TypeOf<FrameClip>(), &n.clips[static_cast<size_t>(at)], &u, ch.path);
                    if (pt.field) reflect::LoadField(*pt.field, pt.owner, ch.after, pt.unknowns, nullptr);
                }, ch.label, ch.merge);
            };
            out.push_back(std::move(fields));
        }
        return out;
    };
}

}  // namespace rm::game_x_animation2d
