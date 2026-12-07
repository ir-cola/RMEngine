#include "rm_engine/game_production/editor/ProfilerView.h"

#include "base/Utf.h"
#include "editor/lang/Lang.h"
#include "editor/widgets/Theme.h"
#include "editor/widgets/Widgets.h"
#include "ui/Context.h"

#include <algorithm>
#include <format>
#include <functional>
#include <span>
#include <vector>

namespace rm::game_production {

namespace w = editor::w;
namespace theme = editor::theme;
using editor::Tr;
using editor::TrF;
using editor::TrKey;
using editor::TrU8;
using profile::Category;
using ui::Rect;

namespace {

constexpr float kRowH = 18, kColumnW = 62, kButtonH = 26;
constexpr size_t kAveraged = 60;  // 最新を追う間は、直近のこの数のフレームの平均

// 計る側が付ける区切りの名前 (エンジンのもの。パネルの名前・システム・スクリプトはそれぞれの訳がある)。
// ここに並べるのは、tools/check_lang.ps1 に英語の足し忘れを見つけさせるため。
[[maybe_unused]] const wchar_t* const kEngineNames[] = {
    TrKey(L"エディター"), TrKey(L"別のウィンドウ"), TrKey(L"画面に出す (垂直同期を待つ)"), TrKey(L"ゲームの更新 (Play)"), TrKey(L"スクリプト"),
    TrKey(L"スクリプト (フック)"), TrKey(L"コルーチン"), TrKey(L"システム"), TrKey(L"サービス (音 ・ ゲーム UI)"), TrKey(L"音"), TrKey(L"ゲーム UI"),
    TrKey(L"ゲームの画面"), TrKey(L"シーンの画面"), TrKey(L"ゲーム UI の描画"), TrKey(L"3D の描画"), TrKey(L"準備 (見える物・並べ替え・送る)"),
    TrKey(L"頂点を動かす (Compute)"), TrKey(L"影"), TrKey(L"空"), TrKey(L"不透明"), TrKey(L"半透明 ・ パーティクル"), TrKey(L"線 ・ 仕上げ"),
    // シーンビュー / ゲームビューの 3D の絵 (game_x_3d の SceneView3D.cpp)
    TrKey(L"物を並べる (シーンから)"), TrKey(L"描く物を組む"), TrKey(L"印とギズモ"), TrKey(L"空の準備"), TrKey(L"ほかのプラグインの絵の準備"), TrKey(L"ほかのプラグインのメッシュ"), TrKey(L"骨の姿勢"), TrKey(L"2D の描画を GPU へ送る (Flush)"),
    // エディターの窓 (src/editor/app/ScreenWindow.cpp)
    TrKey(L"2D の描画を GPU へ送る (EndDraw)")};

std::wstring Name(uint32_t id) { return Utf8ToWide(TrU8(profile::NameOf(id))); }

std::wstring Ms(float ms) { return std::format(L"{:.2f}", ms); }

// 待ち (Present) を除いたフレームの仕事の時間。
float Work(const profile::Frame& f) {
    const profile::ByCategory by = profile::Categories(f);
    float sum = 0;
    for (size_t i = 0; i < profile::kCategories; ++i) {
        if (i != static_cast<size_t>(Category::Wait)) sum += by.ms[i];
    }
    return sum;
}

// グラフの棒の積み方 (下から): スクリプト、システム、描画、エディター。
constexpr Category kStack[] = {Category::Scripts, Category::Systems, Category::Draw, Category::Editor};

}  // namespace

float ProfilerView::Draw(ui::Context& c, float x, float y, float width, bool playing) {
    profile::SetRecording(!paused_);
    const std::deque<profile::Frame>& history = profile::History();

    // 操作: 止める / 再開、最新を追う、表かタイムライン。
    Rect button{x, y, 110, kButtonH};
    if (w::Button(c, "prof.pause", button, paused_ ? Tr(L"記録を再開") : Tr(L"記録を止める"))) {
        paused_ = !paused_;
        profile::SetRecording(!paused_);
    }
    button.x += button.w + 6;
    if (w::Button(c, "prof.follow", button, Tr(L"最新を追う"), picked_ == 0 ? w::ButtonKind::Primary : w::ButtonKind::Secondary)) picked_ = 0;
    button.x += button.w + 6;
    const std::wstring table = Tr(L"表"), line = Tr(L"タイムライン");
    const std::wstring_view views[] = {table, line};
    const float segW = w::SegmentedWidth(c, views);
    if (const int chosen = w::Segmented(c, "prof.view", {button.x, y, std::min(segW, std::max(60.f, x + width - button.x)), kButtonH}, views, view_);
        chosen >= 0) {
        view_ = chosen;
    }
    y += kButtonH + 6;

    ui::TextStyle dim;
    dim.size = 11;
    dim.color = theme::TextDim;
    dim.v = ui::VAlign::Center;
    if (history.empty()) {
        c.P().Text({x, y, width, kRowH}, paused_ ? Tr(L"記録がありません (止めています)") : Tr(L"まだ記録がありません。画面が変わる (Play する・動かす) と増えます"), dim);
        return y + kRowH + 4;
    }

    // 選んだフレーム (消えていれば最新を追う)。
    const profile::Frame* picked = nullptr;
    for (const profile::Frame& f : history) {
        if (f.number == picked_) picked = &f;
    }
    if (!picked) picked_ = 0;
    std::vector<const profile::Frame*> frames;
    if (picked) {
        frames.push_back(picked);
    } else {
        const size_t n = std::min(kAveraged, history.size());
        for (size_t i = history.size() - n; i < history.size(); ++i) frames.push_back(&history[i]);
    }

    float work = 0, interval = 0, gpu = 0;
    int gpuCount = 0;
    for (const profile::Frame* f : frames) {
        work += Work(*f);
        interval += f->intervalMs;
        if (f->gpuMs >= 0) gpu += f->gpuMs, ++gpuCount;
    }
    work /= static_cast<float>(frames.size());
    interval /= static_cast<float>(frames.size());
    const std::wstring gpuText = gpuCount > 0 ? Ms(gpu / static_cast<float>(gpuCount)) + L" ms" : Tr(L"(まだ)");
    const std::wstring which = picked ? TrF(L"選んだフレーム {}", picked->number) : TrF(L"直近 {} フレームの平均", frames.size());
    c.P().Text({x, y, width, kRowH}, TrF(L"{} ・ CPU {} ms (待ちを除く) ・ GPU {} ・ 間隔 {} ms", which, Ms(work), gpuText, Ms(interval)), dim);
    y += kRowH + 2;

    // 積み上げ棒: 1 本が 1 フレーム。押すとそのフレームを選ぶ。
    const size_t shown = std::min(history.size(), static_cast<size_t>(std::max(30.f, width / 3.f)));
    std::vector<w::BarColumn> columns(shown);
    float top = 18;
    int selected = -1;
    for (size_t i = 0; i < shown; ++i) {
        const profile::Frame& f = history[history.size() - shown + i];
        const profile::ByCategory by = profile::Categories(f);
        float sum = 0;
        for (size_t k = 0; k < std::size(kStack); ++k) {
            columns[i].v[k] = by.ms[static_cast<size_t>(kStack[k])];
            sum += columns[i].v[k];
        }
        top = std::max(top, std::min(sum * 1.15f, 100.f));
        if (f.number == picked_) selected = static_cast<int>(i);
    }
    ui::Color colors[std::size(kStack)];
    for (size_t k = 0; k < std::size(kStack); ++k) colors[k] = theme::ProfileColor(static_cast<int>(kStack[k]));
    const float guides[] = {1000.f / 60.f, 1000.f / 30.f};
    const Rect graph{x, y, width, 90};
    if (const int hit = w::StackedBars(c, "prof.graph", graph, columns, colors, top, guides, selected); hit >= 0) {
        picked_ = history[history.size() - shown + static_cast<size_t>(hit)].number;
    }
    y += graph.h + 2;
    const std::pair<ui::Color, std::wstring> legend[] = {{colors[0], Tr(L"スクリプト")}, {colors[1], Tr(L"システム")}, {colors[2], Tr(L"描画")},
                                                       {colors[3], Tr(L"エディター")}};
    const float used = w::Legend(c, {x, y, width, kRowH}, legend);
    c.P().Text({x + used + 4, y, std::max(0.f, width - used - 4), kRowH}, TrF(L"横線 16.7 / 33.3 ms ・ 上端 {:.0f} ms", top), dim);
    y += kRowH + 4;

    if (view_ == 0) {
        y = DrawTable(c, x, y, width, frames);
    } else {
        // タイムラインは 1 フレーム: 選んだもの、なければ最新。
        y = DrawTimeline(c, x, y, width, picked ? *picked : history.back());
    }
    if (!playing) {
        c.P().Text({x, y, width, kRowH}, Tr(L"止まっている間は、画面が変わったときだけ描くので記録も増えません"), dim);
        y += kRowH;
    }
    return y + 4;
}

float ProfilerView::DrawTable(ui::Context& c, float x, float y, float width, std::span<const profile::Frame* const> frames) {
    const profile::Tree tree = profile::BuildTree(frames);
    float total = 0;
    for (const int r : tree.roots) {
        const profile::Node& n = tree.nodes[static_cast<size_t>(r)];
        if (profile::CategoryOf(n.name) != Category::Wait) total += n.ms;
    }
    const std::wstring head[] = {L"ms", Tr(L"回"), L"%"};
    w::TreeRow(c, "prof.head", {x, y, width, kRowH}, 0, false, false, {0, 0, 0, 0}, Tr(L"区切り"), head, kColumnW, true);
    y += kRowH;
    std::function<void(int, Category, const std::string&)> row = [&](int index, Category inherited, const std::string& path) {
        const profile::Node& n = tree.nodes[static_cast<size_t>(index)];
        Category kind = profile::CategoryOf(n.name);
        if (kind == Category::Inherit) kind = inherited;
        const std::string key = path + "/" + std::to_string(n.name);
        const auto it = open_.find(key);
        bool open = it != open_.end() ? it->second : n.depth < 3;
        const std::wstring columns[] = {Ms(n.ms), std::to_wstring(n.calls),
                                        total > 0 && kind != Category::Wait ? std::format(L"{:.0f}", n.ms / total * 100) : std::wstring()};
        if (w::TreeRow(c, "prof.row" + key, {x, y, width, kRowH}, n.depth, !n.children.empty(), open, theme::ProfileColor(static_cast<int>(kind)),
                       Name(n.name), columns, kColumnW) &&
            !n.children.empty()) {
            open = !open;
            open_[key] = open;
        }
        y += kRowH;
        if (!open) return;
        for (const int child : n.children) row(child, kind, key);
    };
    for (const int r : tree.roots) row(r, Category::Editor, "");

    // GPU: パスごと (1 フレームあたり)。結果が届いたフレームだけで。
    std::vector<std::pair<uint32_t, float>> passes;
    float gpu = 0;
    int counted = 0;
    for (const profile::Frame* f : frames) {
        if (f->gpuMs < 0) continue;
        ++counted;
        gpu += f->gpuMs;
        for (const profile::GpuSample& s : f->gpu) {
            auto it = std::find_if(passes.begin(), passes.end(), [&](const auto& p) { return p.first == s.name; });
            if (it == passes.end()) {
                passes.push_back({s.name, s.ms});
            } else {
                it->second += s.ms;
            }
        }
    }
    if (counted == 0) return y + 4;
    const float each = 1.f / static_cast<float>(counted);
    std::sort(passes.begin(), passes.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    const auto it = open_.find("gpu");
    bool open = it == open_.end() || it->second;
    float known = 0;
    for (const auto& p : passes) known += p.second;
    const std::wstring all[] = {Ms(gpu * each), std::wstring(), std::wstring()};
    if (w::TreeRow(c, "prof.gpu", {x, y, width, kRowH}, 0, true, open, theme::ProfileGpu(), Tr(L"GPU (主なウィンドウの 1 フレーム)"), all, kColumnW)) {
        open = !open;
        open_["gpu"] = open;
    }
    y += kRowH;
    if (!open) return y + 4;
    auto pass = [&](size_t i, const std::wstring& name, float ms) {
        const std::wstring columns[] = {Ms(ms), std::wstring(), gpu > 0 ? std::format(L"{:.0f}", ms / (gpu * each) * 100) : std::wstring()};
        w::TreeRow(c, std::format("prof.gpu{}", i), {x, y, width, kRowH}, 1, false, false, {0, 0, 0, 0}, name, columns, kColumnW);
        y += kRowH;
    };
    for (size_t i = 0; i < passes.size(); ++i) pass(i, Name(passes[i].first), passes[i].second * each);
    pass(passes.size(), Tr(L"ほか (2D・UI・コピー)"), std::max(0.f, (gpu - known) * each));
    return y + 4;
}

float ProfilerView::DrawTimeline(ui::Context& c, float x, float y, float width, const profile::Frame& frame) {
    ui::TextStyle dim;
    dim.size = 11;
    dim.color = theme::TextDim;
    dim.v = ui::VAlign::Center;
    const std::vector<int> depth = profile::Depths(frame);
    std::vector<Category> kind(frame.samples.size(), Category::Editor);
    std::vector<w::TimeBlock> blocks;
    float total = 1;
    int lanes = 1;
    for (size_t i = 0; i < frame.samples.size(); ++i) {
        const profile::Sample& s = frame.samples[i];
        Category k = profile::CategoryOf(s.name);
        if (k == Category::Inherit) k = s.parent >= 0 ? kind[static_cast<size_t>(s.parent)] : Category::Editor;
        kind[i] = k;
        total = std::max(total, s.start + s.ms);
        lanes = std::max(lanes, std::min(depth[i] + 1, 8));
        if (depth[i] >= 8) continue;
        // (深いほど少し薄く: 親子の境目が分かる)
        ui::Color color = theme::ProfileColor(static_cast<int>(k));
        if (depth[i] % 2 == 1) color = Mix(color, theme::Panel, 0.25f);
        blocks.push_back({s.start, s.ms, depth[i], color, Name(s.name)});
    }
    // 目盛り: 1 / 2 / 5 / 10 … ms のうち、線が 8 本くらいになるもの。
    float step = 1;
    for (const float s : {0.1f, 0.2f, 0.5f, 1.f, 2.f, 5.f, 10.f, 20.f, 50.f, 100.f}) {
        step = s;
        if (total / s <= 8) break;
    }
    std::vector<float> guides;
    for (float g = step; g < total; g += step) guides.push_back(g);
    c.P().Text({x, y, width, kRowH}, TrF(L"CPU: フレーム {} ・ 端から端まで {} ms ・ 目盛り {} ms", frame.number, Ms(total), Ms(step)), dim);
    y += kRowH;
    const Rect cpu{x, y, width, static_cast<float>(lanes) * w::kTimeLaneH + 6};
    const int hovered = w::Timeline(c, cpu, blocks, total, guides);
    if (hovered >= 0) {
        const w::TimeBlock& h = blocks[static_cast<size_t>(hovered)];
        w::Tooltip(c, std::format(L"{} ・ {} ms", h.label, Ms(h.length)));
    }
    y += cpu.h + 4;
    if (frame.gpuMs < 0) {
        c.P().Text({x, y, width, kRowH}, Tr(L"GPU の結果はまだ届いていません (少し遅れて付きます)"), dim);
        return y + kRowH + 4;
    }
    c.P().Text({x, y, width, kRowH}, TrF(L"GPU: 全部で {} ms (時刻は GPU の始めから)", Ms(frame.gpuMs)), dim);
    y += kRowH;
    std::vector<w::TimeBlock> gpu;
    for (const profile::GpuSample& s : frame.gpu) gpu.push_back({s.start, s.ms, 0, theme::ProfileGpu(), Name(s.name)});
    const Rect lane{x, y, width, w::kTimeLaneH + 6};
    const int onGpu = w::Timeline(c, lane, gpu, std::max(total, frame.gpuMs), guides);
    if (onGpu >= 0) {
        const w::TimeBlock& h = gpu[static_cast<size_t>(onGpu)];
        w::Tooltip(c, std::format(L"{} ・ {} ms", h.label, Ms(h.length)));
    }
    return y + lane.h + 4;
}

}  // namespace rm::game_production
