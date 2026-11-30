#include "editor/widgets/OrnamentPicture.h"

#include "editor/widgets/Theme.h"
#include "ui/Context.h"
#include "ui/Painter.h"

namespace rm::editor::w {

namespace {

bool Same(const ui::Rect& a, const ui::Rect& b) { return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h; }

struct Entry {
    MakeOrnament make;
    int kind;
    ui::Rect w;
    bool floating;
    ui::Rect screen;
    ui::Color accent;  // 影の色はテーマから来る
    OrnamentPicture picture;
    // 絵の層ごとの Direct2D の形 (初めて描くときに 1 回だけ作る。前は描くたびに作り直していて、
    // 1 フレームにパネルの数だけ作るので重かった)。
    std::vector<Microsoft::WRL::ComPtr<ID2D1PathGeometry>> shapes;
    bool shaped = false;
};

// 覚えておく数: メインのウィンドウ、パネルのウィンドウ、Hub が同時に描いても入れ替わり続けないだけ
// (前は 4 件で、パネルのウィンドウが多いと毎フレーム作り直していた)。
constexpr size_t kKeep = 12;

Entry& Cached(MakeOrnament make, int kind, const ui::Rect& w, bool floating, const ui::Rect& screen) {
    static std::vector<Entry> cache;
    for (Entry& e : cache) {
        if (e.make == make && e.kind == kind && e.floating == floating && e.accent == theme::Accent && Same(e.w, w) && Same(e.screen, screen)) {
            return e;
        }
    }
    if (cache.size() >= kKeep) cache.erase(cache.begin());
    cache.push_back({make, kind, w, floating, screen, theme::Accent, make(kind, w, floating, screen), {}, false});
    return cache.back();
}

}  // namespace

void DrawOrnamentPicture(ui::Context& c, MakeOrnament make, int kind, const ui::Rect& window, bool floating, const ui::Rect& screen) {
    Entry& e = Cached(make, kind, window, floating, screen);
    auto& p = c.P();
    if (!e.shaped) {
        e.shaped = true;
        e.shapes.reserve(e.picture.size());
        for (const OrnamentLayer& l : e.picture) e.shapes.push_back(p.PathShape(l.path));
    }
    for (size_t i = 0; i < e.picture.size() && i < e.shapes.size(); ++i) p.FillShape(e.shapes[i].Get(), e.picture[i].color);
}

}  // namespace rm::editor::w
