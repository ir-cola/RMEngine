// 絵のソフト (イラスト)。設計: docs/PAINT.md。
//
//   キャンバス    絵を見せ、ペン・消しゴム・塗りつぶし・図形・直線で描く (ホイールで拡大、中ボタン / Space / 手のひらで動かす)
//   道具          道具を選ぶ正方形のボタンと、描く色・もう 1 つの色 (押すと色を選ぶ小窓)・入れ替え・透明
//   道具の設定    今の道具の太さ・筆圧の効き … を組に分けて (インスペクターの部品。見た目の好みなので Undo に積まず SaveView に残す)
//   ペン先        筆の一覧 (ペン / 消しゴム)
//   色            色を選ぶ部品 (透明度つき) と #RRGGBBAA の欄
//   階層 (核)     この絵のレイヤー (上が手前)。目で表示を切り替え、ドラッグで並べ替え、右クリックで足す・消す・結合
//   インスペクター (核)  選んだレイヤーの名前・表示・不透明度・透明の所を守る
//
// 計算 (合成・ストローク・塗りつぶし・Undo のタイル) は核の core/paint (純粋。tests/TestPaint.cpp)。

#include "rm_engine/illustration/editor/IllustSoftware.h"

#include "base/Base64.h"
#include "base/Log.h"
#include "base/Utf.h"
#include "core/paint/Adjust.h"
#include "core/paint/Gradient.h"
#include "core/paint/Hsv.h"
#include "core/paint/Selection.h"
#include "core/paint/PaintTransform.h"
#include "core/paint/Raster.h"
#include "core/paint/Stroke.h"
#include "core/paint/StrokeFilters.h"
#include "core/reflect/Data.h"
#include "core/reflect/FieldCommand.h"
#include "editor/help/HelpPage.h"
#include "editor/inspector/Inspector.h"
#include "editor/lang/Lang.h"
#include "editor/app/Paths.h"
#include "editor/project/Project.h"
#include "editor/widgets/FolderWindow.h"
#include "editor/widgets/Theme.h"
#include "editor/widgets/Widgets.h"
#include "platform/Image.h"
#include "platform/PenInput.h"
#include "platform/Shell.h"
#include "rm_engine/illustration/editor/AssetOpen.h"
#include "rm_engine/illustration/editor/BrushSize.h"
#include "rm_engine/illustration/editor/BrushStroke.h"
#include "rm_engine/illustration/editor/CanvasView.h"
#include "rm_engine/illustration/editor/IllustSettings.h"
#include "rm_engine/illustration/editor/NewPictureForm.h"
#include "rm_engine/illustration/editor/PaintSettings.h"
#include "rm_engine/illustration/editor/Picture.h"
#include "rm_engine/illustration/editor/PictureExport.h"
#include "rm_engine/illustration/editor/PictureView.h"
#include "rm_engine/illustration/runtime/Id.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace rm::illustration {

namespace {

namespace fs = std::filesystem;
namespace w = editor::w;
namespace theme = editor::theme;
namespace inspector = editor::inspector;
using editor::Tr;
using editor::TrF;
using editor::TrKey;
using editor::TrU8;
using editor::tree::ItemId;
using ui::Rect;

constexpr char kCanvasPanel[] = "illust.canvas";
constexpr char kToolsPanel[] = "illust.tools";
constexpr char kSettingsPanel[] = "illust.settings";
constexpr char kBrushesPanel[] = "illust.brushes";
constexpr char kColorPanel[] = "illust.color";

paint::Rgba8 ToRgba8(const Color& c) {
    auto ch = [](float v) { return static_cast<uint8_t>(std::lround(std::clamp(v, 0.f, 1.f) * 255.f)); };
    return {ch(c.r), ch(c.g), ch(c.b), ch(c.a)};
}

Color FromRgba8(paint::Rgba8 c) { return {c.r / 255.f, c.g / 255.f, c.b / 255.f, c.a / 255.f}; }

std::string HexOf(const Color& c) {
    const paint::Rgba8 p = ToRgba8(c);
    return std::format("#{:02X}{:02X}{:02X}{:02X}", p.r, p.g, p.b, p.a);
}

// "#RRGGBB" / "#RRGGBBAA" (# は無くてもよい)。
std::optional<Color> ParseHex(std::string_view s) {
    while (!s.empty() && s.front() == ' ') s.remove_prefix(1);
    while (!s.empty() && s.back() == ' ') s.remove_suffix(1);
    if (!s.empty() && s.front() == '#') s.remove_prefix(1);
    if (s.size() != 6 && s.size() != 8) return std::nullopt;
    uint8_t v[4] = {0, 0, 0, 255};
    for (size_t i = 0; i < s.size() / 2; ++i) {
        int n = 0;
        for (size_t k = 0; k < 2; ++k) {
            const char ch = s[i * 2 + k];
            int d = -1;
            if (ch >= '0' && ch <= '9') d = ch - '0';
            if (ch >= 'a' && ch <= 'f') d = ch - 'a' + 10;
            if (ch >= 'A' && ch <= 'F') d = ch - 'A' + 10;
            if (d < 0) return std::nullopt;
            n = n * 16 + d;
        }
        v[i] = static_cast<uint8_t>(n);
    }
    return FromRgba8({v[0], v[1], v[2], v[3]});
}

size_t FieldIndex(const reflect::TypeDesc& type, std::string_view name) {
    for (size_t i = 0; i < type.fields.size(); ++i) {
        if (std::string_view(type.fields[i].name) == name) return i;
    }
    return type.fields.size();
}

// `dir` の中の、まだ無い名前 (stem.ext、stem 2.ext …)。
fs::path UniqueFile(const fs::path& dir, const std::string& stem, std::string_view ext) {
    std::error_code ec;
    for (int n = 1; n < 10000; ++n) {
        const std::string name = n == 1 ? stem : std::format("{} {}", stem, n);
        const fs::path p = dir / PathFromUtf8(name + std::string(ext));
        if (!fs::exists(p, ec)) return p;
    }
    return dir / PathFromUtf8(stem + std::string(ext));
}

// 線の太さが奇数のとき、ピクセルの真ん中に置く (1 ピクセルの線が 2 つのピクセルににじまない)。
float SnapToPixel(float v, float width) {
    const bool odd = static_cast<int>(std::lround(width)) % 2 == 1;
    return odd ? std::floor(v) + 0.5f : std::round(v);
}


// `a` にあって `b` に無い絵の量 (レイヤーの並びの Undo が、自分だけが持つ絵の分)。
size_t RasterBytesNotIn(const std::vector<Layer>& a, const std::vector<Layer>& b) {
    std::unordered_set<const paint::Raster*> inB;
    for (const Layer& l : b) inB.insert(l.pixels.get());
    size_t n = 0;
    for (const Layer& l : a) {
        if (l.pixels && !inB.contains(l.pixels.get())) n += l.pixels->Bytes().size();
    }
    return n;
}

// ---- イラストの設定 (この PC: IllustSettings.h) ----------------------------------------------
struct SettingsStore {
    IllustSettings s;
    reflect::Unknowns unknowns;
    std::vector<paint::CurvePoint> curve = paint::LinearCurve();  // (s.curve を使える形にしたもの)
    bool loaded = false;
    // 初めて筆を作った (前の版の値を、最初の LoadView で道具の設定からも引き継ぐ: MigrateBrushes)。
    bool newBrushes = false;
    json::Value legacy;  // そのときの、前の版のイラストの設定 (道具の筆圧 pen / eraser)
};
SettingsStore& Store() {
    static SettingsStore s;
    return s;
}
fs::path SettingsFile() { return editor::paths::PluginSettingsFile(kPluginId.Id()); }

void SaveSettings() {
    SettingsStore& st = Store();
    std::error_code ec;
    fs::create_directories(SettingsFile().parent_path(), ec);
    std::string err;
    if (!platform::WriteFileAtomic(SettingsFile(), json::Write(reflect::Save(st.s, &st.unknowns), true), &err)) {
        log::Warn("イラストの設定を保存できませんでした: {} ({})", PathToUtf8(SettingsFile()), err);
    }
}

// 設定を効かせる: 筆圧のカーブ・ペンの読み方 (Undo の上限はソフトが自分の履歴に)。
void ApplySettings() {
    SettingsStore& st = Store();
    st.curve = CurveOf(st.s);
    platform::SetPenApi(st.s.penReading == PenReading::WindowsInk ? platform::PenApi::WindowsInk
                        : st.s.penReading == PenReading::WinTab   ? platform::PenApi::WinTab
                                                                  : platform::PenApi::Auto);
}

void LoadSettingsOnce() {
    SettingsStore& st = Store();
    if (st.loaded) return;
    st.loaded = true;
    bool fromHub = true;
    std::string err;
    if (const auto bytes = platform::ReadFileBytes(SettingsFile(), &err)) {
        const auto doc = json::Parse(*bytes);
        if (doc && doc->IsObject()) {
            reflect::Load(st.s, *doc, &st.unknowns);
            fromHub = !doc->Find("penReading");
            st.legacy = *doc;
        } else {
            log::Warn("イラストの設定を読めませんでした (既定の値にします): {}", PathToUtf8(SettingsFile()));
        }
    }
    if (fromHub) {
        // 前の版: ペンの読み方は Hub のオプション (hub.json の options.penInput)。1 度だけ引き継ぐ。
        if (const auto hub = platform::ReadFileBytes(editor::paths::HubSettingsFile(), &err)) {
            if (const auto doc = json::Parse(*hub); doc) {
                if (const auto r = LegacyPenReading(*doc)) {
                    st.s.penReading = *r;
                    log::Info("ペンの読み方を Hub のオプションから引き継ぎました");
                }
            }
        }
        SaveSettings();
    }
    if (PrepareBrushes(st.s)) {
        st.newBrushes = true;
        MigrateBrushes(st.s, st.legacy, json::Value{});
        SaveSettings();
    }
    ApplySettings();
}


enum class Drag { None, Paint, Shape, Line, Gradient, Select, Transform, Pan };


class IllustSoftware final : public editor::Software, public editor::tree::Source {
public:
    explicit IllustSoftware(editor::SoftwareHost& host) : host_(host) {
        LoadSettingsOnce();
        host_.History().SetMaxBytes(UndoBytes(Store().s));
    }
    ~IllustSoftware() override {
        if (prefsDirty_) SaveSettings();
    }

    // ---- Software ---------------------------------------------------------------------------
    std::vector<editor::dock::PanelType> Panels() override {
        const std::string help = editor::HelpPage("rm_engine/illustration");
        return {
            {kCanvasPanel, TrKey(L"キャンバス"), [this](ui::Context& c, const Rect& r) { DrawCanvas(c, r); }, help},
            {kToolsPanel, TrKey(L"道具"), [this](ui::Context& c, const Rect& r) { DrawTools(c, r); }, help},
            {kSettingsPanel, TrKey(L"道具の設定"), [this](ui::Context& c, const Rect& r) { DrawSettings(c, r); }, help},
            {kBrushesPanel, TrKey(L"ペン先"), [this](ui::Context& c, const Rect& r) { DrawBrushes(c, r); }, help, kSettingsPanel},
            {kColorPanel, TrKey(L"色"), [this](ui::Context& c, const Rect& r) { DrawColor(c, r); }, help},
        };
    }

    // docs/PAINT.md 10 章: 左に道具、その下に道具の設定 (とタブ「ペン先」) と色。真ん中はキャンバス (上から下まで縦長)。右の列は上から
    // レイヤー (階層 0.4)・インスペクター (0.3)・アセットとコンソールの 1 つのタブの束 (0.3)。2026-12-17 ユーザーの
    // 決定で、前の「下の横長のアセット / コンソール」から変更。前から使っているプロジェクトは覚えた配置のまま
    // (ウィンドウ ▸ 最初の配置に戻す で新しい配置になる)。
    editor::dock::Layout DefaultLayout() const override {
        using editor::dock::Axis;
        namespace cp = editor::core_panel;
        editor::dock::Layout l;
        auto left = l.MakeSplit(Axis::Vertical, 0.3f, l.MakeLeaf({kToolsPanel}),
                                l.MakeSplit(Axis::Vertical, 0.45f, l.MakeLeaf({kSettingsPanel, kBrushesPanel}), l.MakeLeaf({kColorPanel})));
        auto right = l.MakeSplit(Axis::Vertical, 0.4f, l.MakeLeaf({cp::kHierarchy}),
                                 l.MakeSplit(Axis::Vertical, 0.5f, l.MakeLeaf({cp::kInspector}), l.MakeLeaf({cp::kAssets, cp::kConsole})));
        l.main = l.MakeSplit(Axis::Horizontal, 0.17f, std::move(left),
                             l.MakeSplit(Axis::Horizontal, 0.76f, l.MakeLeaf({kCanvasPanel}), std::move(right)));
        return l;
    }

    editor::tree::Source* Hierarchy() override { return this; }

    // .rmpf の "softwareData": 開いている絵 ({"open": アセットの ID})。
    void LoadData(const json::Value& data) override {
        if (data.IsObject()) pendingOpen_ = AssetRef{data.Get("open").AsString()};
    }

    bool SaveData(json::Value& data, std::vector<editor::ProjectFileWrite>& files) override {
        writing_ = false;
        if (!pic_ || ref_.Empty()) return false;
        if (!data.IsObject()) data = json::Value::MakeObject();
        data.Set("open", ref_.guid);
        if (fileDirty_) {
            std::string err;
            const auto rel = ProjectRelative(CurrentFile());
            const auto bytes = SavePicture(*pic_, Encoder(), &err);
            if (bytes && rel) {
                files.push_back({*rel, *bytes});
                writing_ = true;
            } else {
                log::Error("絵を保存できませんでした: {} ({})", PathToUtf8(CurrentFile()), rel ? err : std::string("プロジェクトの外"));
            }
        }
        return true;
    }

    void Saved() override {
        if (writing_) fileDirty_ = false;
        writing_ = false;
    }

    // 見た目の好み (道具の設定・色・表示の反転): Layout.json に。
    void LoadView(const json::Value& view) override {
        if (!view.IsObject()) return;
        reflect::Load(reflect::TypeOf<ToolSettings>(), &tools_, view.Get("tools"), &toolsUnknowns_);
        // 太さは 0.1 の桁 (前の版は [ ] やドラッグで細かい数が入りえた)。
        for (float* v : {&tools_.shape.width, &tools_.line.width}) *v = std::max(1.f, RoundTenth(*v));
        if (SettingsStore& st = Store(); st.newBrushes) {
            // 前の版: ペン・消しゴムの太さなどは道具の設定 (Layout.json の tools.pen / tools.eraser) にあった。初めて
            // 筆を作ったときに 1 度だけ「ペン」「消しゴム」の筆へ (筆圧はイラストの設定の方が新しいので後から)。
            st.newBrushes = false;
            MigrateBrushes(st.s, st.legacy, view.Get("tools"));
            for (Brush& b : st.s.penBrushes) b.size = std::max(1.f, RoundTenth(b.size));
            for (Brush& b : st.s.eraserBrushes) b.size = std::max(1.f, RoundTenth(b.size));
            st.legacy = json::Value{};
            SaveSettings();
            log::Info("ペン・消しゴムの設定を、筆「ペン」「消しゴム」に引き継ぎました");
        }
        reflect::Load(reflect::TypeOf<PictureExportSettings>(), &export_, view.Get("export"), &exportUnknowns_);
        view_.flipH = view.Get("flipH").AsBool();
        view_.flipV = view.Get("flipV").AsBool();
        if (const json::Value* folded = view.Find("foldedSettings"); folded && folded->IsArray()) {
            foldedSettings_.clear();
            for (const json::Value& id : folded->Items()) foldedSettings_.insert(id.AsString());
        }
    }

    json::Value SaveView() const override {
        json::Value v = json::Value::MakeObject();
        v.Set("tools", reflect::Save(reflect::TypeOf<ToolSettings>(), &tools_, &toolsUnknowns_));
        v.Set("export", reflect::Save(reflect::TypeOf<PictureExportSettings>(), &export_, &exportUnknowns_));
        v.Set("flipH", view_.flipH);
        v.Set("flipV", view_.flipV);
        json::Value folded = json::Value::MakeArray();
        for (const std::string& id : foldedSettings_) folded.Push(id);
        v.Set("foldedSettings", std::move(folded));
        return v;
    }

    void Tick(ui::Context& c) override {
        if (queued_) {
            auto f = std::move(queued_);
            queued_ = nullptr;
            f();
        }
        if (!pic_ && !pendingOpen_.Empty()) {  // (前に開いていた絵: アセットが読めてから)
            const AssetRef r = pendingOpen_;
            pendingOpen_ = {};
            const fs::path f = host_.AssetFile(r);
            if (!f.empty()) OpenFile(f, r);
        }
        if (pic_) {
            // インスペクター・階層で変えたレイヤーの性質 (核の SetFieldCommand。その Undo も): 合成し直し、ファイルに書く
            const uint64_t sig = InfoSignature();
            if (sig != infoSig_) {
                infoSig_ = sig;
                fileDirty_ = true;
                MarkAll();
            }
        }
        ContinueDrag(c);
        UpdateGradient();
        UpdateTransform();
        if (exportWindow_ && !exportWindow_->IsOpen()) exportWindow_.reset();
        if (prefsWindow_ && !prefsWindow_->IsOpen()) prefsWindow_.reset();
        if (prefsDirty_ && prefsChangedAt_ < 0) prefsChangedAt_ = c.Time();
        if (prefsDirty_ && c.Time() - prefsChangedAt_ > 0.5) {  // (数をドラッグしている間は書かない: 止まってから 1 回)
            prefsDirty_ = false;
            SaveSettings();
        }
        if (newDialog_) {
            // ポップアップ: パネルはこのフレームの入力を受けない (エディターが次のフレームで入れ直す)。最後に上に描く
            c.SetInputEnabled(false);
            c.AddOverlay([this, &c] { DrawNewDialog(c); });
            return;
        }
        if (growDialog_) {
            c.SetInputEnabled(false);
            c.AddOverlay([this, &c] { DrawGrowDialog(c); });
            return;
        }
        if (adjust_) {
            UpdateAdjust();
            c.SetInputEnabled(false);
            c.AddOverlay([this, &c] { DrawAdjustDialog(c); });
            return;
        }
        HandleKeys(c);
    }

    std::vector<MenuRow> FileMenu() override {
        const bool has = pic_.has_value();
        return {
            {Tr(L"新しい絵…"), false, [this] { AskNewPicture(); }},
            {Tr(L"絵を開く…"), false, [this] { PickOpen(); }},
            {Tr(L"PNG をレイヤーに読み込む…"), false, [this] { PickPngLayer(); }, has},
            {Tr(L"エクスポート…"), false, [this] { OpenExportWindow(); }, has},
            {Tr(L"イラストの設定…"), false, [this] { OpenPrefsWindow(-1); }},
        };
    }

    std::vector<MenuRow> EditMenu() override {
        const bool has = pic_.has_value();
        return {
            {Tr(L"レイヤーを左右反転"), false, [this] { FlipLayers(CurrentIds(), true); }, has},
            {Tr(L"レイヤーを上下反転"), false, [this] { FlipLayers(CurrentIds(), false); }, has},
            {Tr(L"絵全体を左右反転"), false, [this] { FlipLayers(AllIds(), true); }, has},
            {Tr(L"絵全体を上下反転"), false, [this] { FlipLayers(AllIds(), false); }, has},
            {Tr(L"新しいレイヤー"), false, [this] { NewLayer(); }, has},
            {Tr(L"新しいトーンのレイヤー"), false, [this] { NewToneLayer(); }, has},
            {Tr(L"選択範囲にトーンを貼る"), false, [this] { ToneFromSelection(); }, has && !sel_.Empty()},
            {Tr(L"下のレイヤーと結合"), false, [this] { MergeDown(); }, has && pic_->IndexOf(pic_->current) > 0},
            {Tr(L"絵の解像度…"), false, [this] { growDialog_ = GrowDialog{NumberAsk::Dpi, std::to_string(pic_->dpi)}; }, has},
            {Tr(L"描く色ともう 1 つの色を入れ替える"), false, [this] { SwapColors(); }, true, L"X"},
            {Tr(L"全部を選ぶ"), false, [this] { SelectAll(); }, has, L"Ctrl+A"},
            {Tr(L"選択を解除"), false, [this] { Deselect(); }, has && !sel_.Empty(), L"Ctrl+D"},
            {Tr(L"選択を反転"), false, [this] { InvertSelection(); }, has, L"Ctrl+Shift+I"},
            {Tr(L"変形"), false, [this] { tools_.tool = Tool::Transform; }, has, L"Ctrl+T"},
            {Tr(L"範囲を広げる…"), false, [this] { growDialog_ = GrowDialog{NumberAsk::Grow, lastGrow_}; }, has && !sel_.Empty()},
            {Tr(L"範囲を狭める…"), false, [this] { growDialog_ = GrowDialog{NumberAsk::Shrink, lastGrow_}; }, has && !sel_.Empty()},
            {Tr(L"範囲の中を消す"), false, [this] { ClearSelection(); }, has && !sel_.Empty(), L"Delete"},
            {Tr(L"色を変える: 色相・彩度・明度…"), false, [this] { OpenAdjust(AdjustKind::Hsv); }, has},
            {Tr(L"色を変える: 明るさ・コントラスト…"), false, [this] { OpenAdjust(AdjustKind::BrightnessContrast); }, has},
            {Tr(L"色を変える: 描く色に塗り替える"), false, [this] { AdjustNow(false); }, has},
            {Tr(L"色を変える: 色を反転"), false, [this] { AdjustNow(true); }, has},
        };
    }

    bool CanOpenAsset(const fs::path& file) const override { return DecideDrop(file, DropPlace::Canvas, false, true) != OpenAction::Ignore; }

    // アセットを開く: アセットのパネルのダブルクリック (核の OpenAssetInSoftware) と、キャンバスに落としたとき
    // (HandleAssetDrop) の 1 本の道。
    void OpenAsset(const fs::path& file, const AssetRef& ref) override {
        switch (DecideDrop(file, DropPlace::Canvas, pic_ && ref == ref_, pic_.has_value())) {
            case OpenAction::OpenPicture: ConfirmLeave([this, file, ref] { OpenFile(file, ref); }); break;
            case OpenAction::AskImage: AskImage(file); break;
            case OpenAction::AddLayer:  // (キャンバスでは出ない)
            case OpenAction::Ignore: break;  // (もう開いている絵・絵でないもの)
        }
    }

    // ---- tree::Source (レイヤー) -------------------------------------------------------------
    void Items(std::vector<editor::tree::Item>& out) override {
        if (!pic_) return;
        for (auto it = pic_->layers.rbegin(); it != pic_->layers.rend(); ++it) {  // 上 (手前) のレイヤーから
            editor::tree::Item item;
            item.id = it->id;
            item.name = it->info.name;
            item.canHaveChildren = false;
            item.dimmed = !it->info.visible;
            item.icon = editor::tree::Icon::Image;
            item.toggle = it->info.visible;
            out.push_back(std::move(item));
        }
    }

    std::wstring EmptyText() const override { return Tr(L"絵を開くと、ここにそのレイヤーが出ます。"); }

    std::optional<TopRow> Top() const override {
        if (!pic_) return std::nullopt;
        return TopRow{Utf8ToWide(PictureName()), w::Icon::Image, false};
    }

    bool CanRename(ItemId id) const override { return pic_ && pic_->Find(id); }
    void Rename(ItemId id, const std::string& nameUtf8) override {
        SetInfoField(id, "name", json::Value(nameUtf8), std::format("レイヤーの名前を「{}」に変更", nameUtf8));
    }

    bool CanMove() const override { return pic_.has_value(); }
    void Move(std::span<const ItemId> items, ItemId parent, size_t index) override {
        if (!pic_ || parent != 0) return;
        const std::unordered_set<ItemId> moving(items.begin(), items.end());
        std::vector<Layer> moved, rest;  // 表示順 (上から)
        for (auto it = pic_->layers.rbegin(); it != pic_->layers.rend(); ++it) (moving.contains(it->id) ? moved : rest).push_back(*it);
        if (moved.empty()) return;
        index = std::min(index, rest.size());
        rest.insert(rest.begin() + static_cast<std::ptrdiff_t>(index), moved.begin(), moved.end());
        std::vector<Layer> after(rest.rbegin(), rest.rend());
        bool same = true;
        for (size_t i = 0; i < after.size(); ++i) same = same && after[i].id == pic_->layers[i].id;
        if (!same) ChangeLayers(std::move(after), pic_->current, "レイヤーを並べ替え");
    }

    // アセットのパネルから階層に落とした画像: 落とした行の間に新しいレイヤーとして入れる (並べ替えと同じ線が出る)。
    bool CanInsert(const w::DragThing& thing) const override {
        const fs::path file = DroppedFile(thing).first;
        return !file.empty() && DecideDrop(file, DropPlace::Layers, false, pic_.has_value()) == OpenAction::AddLayer;
    }
    void Insert(const w::DragThing& thing, ItemId parent, size_t index) override {
        if (!pic_ || parent != 0) return;
        const fs::path file = DroppedFile(thing).first;
        const size_t at = LayerInsertIndex(index, pic_->layers.size());
        queued_ = [this, file, at] { ImportImageLayer(file, at); };  // (描画の外で: 次の Tick)
        host_.Redraw();
    }

    void Toggle(ItemId id) override {
        if (!pic_) return;
        if (const Layer* l = pic_->Find(id)) {
            SetInfoField(id, "visible", json::Value(!l->info.visible),
                         std::format("「{}」を{}", l->info.name, l->info.visible ? "隠す" : "表示する"));
        }
    }

    void SelectionChanged(std::span<const ItemId> ids) override {
        if (!pic_ || ids.empty() || !pic_->Find(ids.back())) return;
        pic_->current = ids.back();
        InspectLayer(ids.back());
    }

    std::vector<w::Action> Actions(std::span<const ItemId> selection) override {
        if (!pic_) return {};
        std::vector<ItemId> sel(selection.begin(), selection.end());
        if (sel.empty()) sel = CurrentIds();
        const bool canMerge = pic_->IndexOf(pic_->current) > 0;
        std::vector<w::Action> a;
        a.push_back({Tr(L"新しいレイヤー"), [this] { NewLayer(); }, true, false, ui::Key::N, true, true});
        a.push_back({Tr(L"新しいトーンのレイヤー"), [this] { NewToneLayer(); }});
        a.push_back({Tr(L"レイヤーを複製"), [this] { DuplicateLayer(); }, true, false, ui::Key::J, true});  // (Ctrl+D は選択を解除)
        a.push_back({Tr(L"下のレイヤーと結合"), [this] { MergeDown(); }, canMerge, false, ui::Key::E, true});
        a.push_back({{}, {}, true, true});
        a.push_back({Tr(L"左右反転"), [this, sel] { FlipLayers(sel, true); }});
        a.push_back({Tr(L"上下反転"), [this, sel] { FlipLayers(sel, false); }});
        a.push_back({{}, {}, true, true});
        a.push_back({Tr(L"レイヤーを消す"), [this, sel] { DeleteLayers(sel); }, pic_->layers.size() > sel.size(), false, ui::Key::Delete});
        return a;
    }

private:
    // ---- 絵のファイル -----------------------------------------------------------------------
    EncodePng Encoder() {
        return [wic = host_.Graphics().Wic()](const paint::Raster& r) -> std::optional<std::string> {
            platform::Image img{static_cast<uint32_t>(r.Width()), static_cast<uint32_t>(r.Height()), r.Bytes()};
            std::string err;
            return platform::EncodeRgbaPng(wic, img, &err);
        };
    }

    DecodePng Decoder() { return PngDecoder(host_.Graphics().Wic()); }

    std::optional<paint::Raster> ReadPng(const fs::path& file) {
        std::string err;
        const auto bytes = platform::ReadFileBytes(file, &err);
        std::optional<paint::Raster> r = bytes ? Decoder()(*bytes) : std::nullopt;
        if (!r) log::Error("画像を読めませんでした: {}{}", PathToUtf8(file), err.empty() ? "" : " (" + err + ")");
        return r;
    }

    fs::path CurrentFile() const {
        const fs::path f = ref_.Empty() ? fs::path{} : host_.AssetFile(ref_);  // (名前を変えた・動かしたファイルも追う)
        return f.empty() ? file_ : f;
    }

    std::string PictureName() const { return PathToUtf8(CurrentFile().stem()); }

    std::optional<std::string> ProjectRelative(const fs::path& file) const {
        std::error_code ec;
        const fs::path rel = fs::relative(file, host_.GetProject().Root(), ec);
        if (ec || rel.empty() || *rel.begin() == "..") return std::nullopt;
        std::string s = PathToUtf8(rel);
        std::replace(s.begin(), s.end(), '\\', '/');
        return s;
    }

    // 今の絵に保存していない変更があれば、エディターの窓を閉じるときと同じダイアログで聞いてから `then`
    // (別の絵を開く・新しい絵)。保存して閉じる: プロジェクトを保存してから。キャンセル: 何もしない。
    void ConfirmLeave(std::function<void()> then) {
        if (!NeedsLeaveConfirm(pic_.has_value(), fileDirty_)) {
            then();
            return;
        }
        host_.AskUnsavedChanges(Utf8ToWide(PictureName()), std::move(then));
    }

    void OpenFile(const fs::path& file, const AssetRef& ref) {
        std::string err;
        const auto bytes = platform::ReadFileBytes(file, &err);
        std::vector<std::string> warnings;
        auto pic = bytes ? LoadPicture(*bytes, Decoder(), &err, &warnings) : std::nullopt;
        if (!pic) {
            log::Error("絵を開けませんでした: {} ({})", PathToUtf8(file), err);
            return;
        }
        for (const std::string& wmsg : warnings) log::Warn("{}: {}", PathToUtf8(file.filename()), wmsg);
        SetPicture(std::move(*pic), file, ref);
        log::Info("絵を開きました: {} ({} x {}、レイヤー {} 枚)", PathToUtf8(file.filename()), pic_->width, pic_->height, pic_->layers.size());
    }

    void SetPicture(Picture pic, const fs::path& file, const AssetRef& ref) {
        CancelDrag();
        sel_ = {};
        selOutline_.clear();
        pic_ = std::move(pic);
        file_ = file;
        ref_ = ref;
        fileDirty_ = false;
        infoSig_ = InfoSignature();
        view_.fit = true;
        composite_ = {};
        bitmap_.Reset();
        MarkAll();
        host_.ClearHistory();  // (履歴の項目は前の絵を指している)
        host_.SelectInTree({pic_->current});
        InspectLayer(pic_->current);
        host_.Redraw();
    }

    // 絵を新しいファイルに書いて開く。
    void CreateAndOpen(Picture pic, const fs::path& path) {
        std::string err;
        std::error_code ec;
        fs::create_directories(path.parent_path(), ec);
        const auto bytes = SavePicture(pic, Encoder(), &err);
        if (!bytes || !platform::WriteFileAtomic(path, *bytes, &err)) {
            log::Error("絵のファイルを作れませんでした: {} ({})", PathToUtf8(path), err);
            return;
        }
        const AssetRef ref = host_.AssetOf(path);
        if (ref.Empty()) log::Warn("絵を Assets/ の外に作りました (プロジェクトと一緒には保存しません): {}", PathToUtf8(path));
        SetPicture(std::move(pic), path, ref);
        log::Info("新しい絵を作りました: {} ({} x {})", PathToUtf8(path.filename()), pic_->width, pic_->height);
    }

    // 新規作成: 名前と縦・横を打つポップアップを開く (DrawNewDialog)。
    void AskNewPicture() {
        ConfirmLeave([this] {
            NewDialog d;
            d.form = FormForSize(Store().s.lastNewSize.width, Store().s.lastNewSize.height);
            d.form.name = TrU8("新しい絵");
            newDialog_ = std::move(d);
            host_.Redraw();
        });
    }

    fs::path IllustrationsDir() const { return host_.GetProject().AssetsDir() / L"Illustrations"; }

    // ファイルから開く: OS のダイアログ (描画の外で開く: host_.PickFile が Defer する)。
    void PickOpen() {
        host_.PickFile(Tr(L"絵を開く"), Tr(L"絵 (.rmillust・.png)"), L"*.rmillust;*.png", host_.GetProject().AssetsDir(),
                       [this](fs::path f) { OpenPicked(f); });
    }

    void OpenPicked(const fs::path& file) {
        const AssetRef ref = host_.AssetOf(file);
        switch (DecideDrop(file, DropPlace::Canvas, pic_ && !ref.Empty() && ref == ref_, pic_.has_value())) {
            case OpenAction::OpenPicture: ConfirmLeave([this, file, ref] { OpenFile(file, ref); }); break;
            case OpenAction::AskImage: ConfirmLeave([this, file] { MakePictureFromPng(file); }); break;  // (ファイルから開いた画像: 新しい絵に)
            case OpenAction::AddLayer:
            case OpenAction::Ignore: break;
        }
    }

    void AskImage(const fs::path& file) {
        std::vector<std::wstring> buttons{Tr(L"新しい絵にする")};
        if (pic_) buttons.push_back(Tr(L"今の絵のレイヤーにする"));
        buttons.push_back(Tr(L"やめる"));
        host_.Ask(Tr(L"画像を開く"),
                  TrF(L"「{}」をどうしますか。新しい絵にすると、同じフォルダーに .rmillust を作ります (元の画像はそのまま)。",
                      file.filename().wstring()),
                  std::move(buttons), [this, file, hasPic = pic_.has_value()](int b) {
                      if (b == 0) queued_ = [this, file] { ConfirmLeave([this, file] { MakePictureFromPng(file); }); };
                      if (b == 1 && hasPic) queued_ = [this, file] { ImportImageLayer(file, std::nullopt); };
                  });
    }

    void MakePictureFromPng(const fs::path& file) {
        auto raster = ReadPng(file);
        if (!raster) return;
        const std::string stem = PathToUtf8(file.stem());
        // (Assets/ の外の PNG: 絵は Assets/Illustrations/ に作る。プロジェクトと一緒に保存されるように)
        const fs::path dir = host_.AssetOf(file).Empty() ? IllustrationsDir() : file.parent_path();
        CreateAndOpen(PictureFromRaster(std::move(*raster), stem), UniqueFile(dir, stem, kIllustExtension));
    }

    void PickPngLayer() {
        host_.PickFile(Tr(L"レイヤーに読み込む PNG"), Tr(L"PNG 画像"), L"*.png", host_.GetProject().AssetsDir(),
                       [this](fs::path f) { ImportImageLayer(f, std::nullopt); });
    }

    // 画像を今の絵の新しいレイヤーにする (名前はファイル名)。at: layers (下が 0) の入れる位置。無し: 今のレイヤーの上。
    // 「今の絵のレイヤーにする」・ファイル ▸ PNG をレイヤーに読み込む…・階層に落とした画像の 1 本の道。Undo 1 つ。
    void ImportImageLayer(const fs::path& file, std::optional<size_t> at) {
        if (!pic_) return;
        auto raster = ReadPng(file);
        if (!raster) return;
        Layer l;
        l.id = pic_->NewId();
        l.info.name = PathToUtf8(file.stem());
        l.pixels = std::make_shared<paint::Raster>(pic_->width, pic_->height);
        const int w = std::min(raster->Width(), pic_->width), h = std::min(raster->Height(), pic_->height);
        for (int y = 0; y < h; ++y) std::memcpy(l.pixels->Row(y), raster->Row(y), static_cast<size_t>(w) * 4);
        if (raster->Width() != pic_->width || raster->Height() != pic_->height) {
            log::Info("画像の大きさ {} x {} が絵の {} x {} と違うので、左上に合わせて置きました", raster->Width(), raster->Height(), pic_->width,
                      pic_->height);
        }
        std::vector<Layer> after = pic_->layers;
        const size_t where = std::min(at ? *at : static_cast<size_t>(pic_->IndexOf(pic_->current) + 1), after.size());
        const uint64_t id = l.id;
        after.insert(after.begin() + static_cast<std::ptrdiff_t>(where), std::move(l));
        ChangeLayers(std::move(after), id, "画像をレイヤーに読み込む");
    }

    // ---- イラストの設定 (ファイル ▸ イラストの設定…): ゲームの設定と同じフォルダの形の窓 ---------------------------
    // タブ: 筆圧 (カーブ・試し書き・ペンの読み方) / グラデーション / その他 (Undo の上限)。筆圧の効きは筆ごと (Brushes.h)。
    void OpenPrefsWindow(int tab) {
        if (tab >= 0) prefsTab_ = tab;
        if (prefsWindow_ && prefsWindow_->IsOpen()) {
            prefsWindow_->BringToFront();
            prefsWindow_->Redraw();
            return;
        }
        editor::ToolWindowSpec spec;
        spec.title = Tr(L"イラストの設定");
        spec.widthDip = 720;
        spec.heightDip = 560;
        spec.minWidthDip = 480;
        spec.minHeightDip = 380;
        w::UseFolderWindowShape(spec, 3);
        spec.draw = [this](ui::Context& c, float width, float height) { DrawPrefsWindow(c, width, height); };
        prefsWindow_ = host_.OpenToolWindow(std::move(spec));
        if (!prefsWindow_) log::Warn("イラストの設定の窓を作れませんでした");
    }

    void DrawPrefsWindow(ui::Context& c, float width, float height) {
        static const wchar_t* kTitles[3] = {TrKey(L"筆圧"), TrKey(L"グラデーション"), TrKey(L"その他")};
        std::vector<std::wstring> titles;
        for (const wchar_t* t : kTitles) titles.push_back(Tr(t));
        const w::FolderWindowLayout l = w::DrawFolderWindow(c, width, height, titles, prefsTab_, Tr(L"イラストの設定 ・ この PC (どのプロジェクトでも同じ)"), [this] {
            if (prefsWindow_) prefsWindow_->Close();
        });
        switch (prefsTab_) {
            case 0: DrawPressureTab(c, l.content); break;
            case 1: {
                inspector::Block b{&reflect::TypeOf<IllustSettings>(), &Store().s, &Store().unknowns, {}, {}, {}, {}};
                b.fields = {"gradients"};
                b.note = Tr(L"グラデーションの道具の「保存したセット」で使う色の並びです。どの絵・どのプロジェクトでも使えます。位置は始めから終わりまでの % です。");
                if (auto edit = inspector::Draw(c, prefsInspectors_[2], l.content.Inset(4, 6, 4, 4), std::span(&b, 1))) ApplyPrefsEdit(b, *edit);
                break;
            }
            default: {
                inspector::Block b{&reflect::TypeOf<IllustSettings>(), &Store().s, &Store().unknowns, {}, {}, {}, {}};
                b.fields = {"undoMB"};
                b.note = Tr(L"絵の Undo の履歴が使うメモリーの上限です。大きな絵を何度も直すときは大きく、メモリーが少ない PC では小さく。");
                if (auto edit = inspector::Draw(c, prefsInspectors_[3], l.content.Inset(4, 6, 4, 4), std::span(&b, 1))) ApplyPrefsEdit(b, *edit);
                break;
            }
        }
    }

    // 設定の欄を変えた: その場で効かせ、少し後にファイルへ (Undo には積まない: この PC の設定)。
    void ApplyPrefsEdit(const inspector::Block& b, const inspector::Edit& edit) {
        const reflect::PathTarget pt = reflect::Resolve(*b.type, b.object, nullptr, edit.path);
        if (pt.field) reflect::LoadField(*pt.field, pt.owner, edit.after, nullptr, nullptr);
        PrefsChanged();
    }

    void PrefsChanged() {
        ApplySettings();
        host_.History().SetMaxBytes(UndoBytes(Store().s));
        prefsDirty_ = true;
        prefsChangedAt_ = -1;  // (次の Tick の時刻から数え直す)
        host_.Redraw();
    }

    void DrawPressureTab(ui::Context& c, const Rect& r) {
        auto& p = c.P();
        IllustSettings& st = Store().s;
        Rect area = r.Inset(14, 8, 14, 10);
        {
            inspector::Block b{&reflect::TypeOf<IllustSettings>(), &st, &Store().unknowns, {}, {}, {}, {}};
            b.fields = {"penReading"};
            if (auto edit = inspector::Draw(c, prefsInspectors_[0], ui::TakeTop(area, 40).Inset(-10, 0, -10, 0), std::span(&b, 1))) ApplyPrefsEdit(b, *edit);
        }
        ui::TextStyle note{12, false, ui::HAlign::Left, ui::VAlign::Top, true, false, theme::TextDim};
        const std::wstring help = Tr(L"左の曲線で、ペンの押し方 (横: 左が弱い) を線の強さ (縦: 太さ・濃さ) に変えます。点をドラッグして動かし、何もない所をダブルクリックすると点を足し、真ん中の点は右クリックで消せます。右の箱に書いて試せます (前に書いた線も今の曲線で描き直します)。マウスには効きません。");
        const float helpH = p.TextHeight(help, 12, area.w);
        p.Text(ui::TakeTop(area, helpH), help, note);
        ui::TakeTop(area, 8);
        const Rect buttons = ui::TakeBottom(area, 34);
        const float side = std::max(80.f, std::min(area.h, area.w * 0.48f));
        const Rect curveBox{area.x, area.y, side, side};
        const Rect padBox{curveBox.Right() + 12, area.y, std::max(40.f, area.Right() - curveBox.Right() - 12), side};
        const auto eval = [](float x) { return paint::EvalCurve(Store().curve, x); };
        // 試し書き: 今のペンの筆の「筆圧で太さ」と「一番細いとき」で、太さ 24 DIP の筆。
        const ToolPressure tp = CurrentBrush(st, false).pressure;
        const float pressure = w::PressurePad(c, padBox, pad_, [&tp](float raw) {
            const float k = raw < 0.f ? 1.f : paint::EvalCurve(Store().curve, raw);  // (マウス: -1 → いつも一番太い)
            const float minK = tp.size ? tp.minSize / 100.f : 1.f;
            return 12.f * (minK + (1.f - minK) * (tp.size ? k : 1.f));
        });
        // 曲線の欄 (核の w::CurveEditor: 音の距離の曲線と同じ部品)。点を動かす決まりはここ: 両端は上下だけ、
        // 真ん中の点は隣の点を越えない。
        std::vector<paint::CurvePoint> pts = Store().curve;
        std::vector<Vec2> handles, line;
        for (const paint::CurvePoint& q : pts) handles.push_back({q.x, q.y});
        for (int i = 0; i <= 96; ++i) line.push_back({i / 96.f, eval(i / 96.f)});
        const Vec2 reference[2] = {{0, 0}, {1, 1}};
        const float guide[1] = {pressure};
        const w::CurveEditResult res = w::CurveEditor(c, "illust.curve", curveBox, handles, line, reference,
                                                      pressure >= 0.f ? std::span<const float>(guide) : std::span<const float>());
        if (pressure >= 0.f) c.RequestRedraw();
        bool changed = false;
        const size_t last = pts.size() - 1;
        if (res.dragged >= 0 && static_cast<size_t>(res.dragged) <= last) {
            const auto i = static_cast<size_t>(res.dragged);
            float nx = std::clamp(res.to.x, 0.f, 1.f);
            if (i == 0) {
                nx = 0.f;
            } else if (i == last) {
                nx = 1.f;
            } else {
                const float lo = pts[i - 1].x + paint::kMinCurvePointGap;
                nx = std::clamp(nx, lo, std::max(lo, pts[i + 1].x - paint::kMinCurvePointGap));
            }
            pts[i] = {nx, std::clamp(res.to.y, 0.f, 1.f)};
            changed = true;
        }
        if (res.added && pts.size() < paint::kMaxCurvePoints) {
            pts.push_back({std::clamp(res.at.x, 0.f, 1.f), std::clamp(res.at.y, 0.f, 1.f)});
            changed = true;
        }
        if (res.removed > 0 && static_cast<size_t>(res.removed) < last) {  // (両端は消さない)
            pts.erase(pts.begin() + res.removed);
            changed = true;
        }
        if (changed) {
            SetCurve(st, pts);
            PrefsChanged();
        }
        float x = buttons.x;
        auto button = [&](std::string_view id, const std::wstring& label) {
            const float bw = w::ButtonWidth(c, label);
            const bool hit = w::Button(c, id, {x, buttons.y + 4, bw, 28}, label);
            x += bw + 8;
            return hit;
        };
        auto preset = [&](std::vector<paint::CurvePoint> pts2) {
            SetCurve(st, pts2);
            PrefsChanged();
        };
        if (button("curve.linear", Tr(L"まっすぐに戻す"))) preset(paint::LinearCurve());
        if (button("curve.soft", Tr(L"柔らかく (弱い力で太く)"))) preset({{0, 0}, {0.3f, 0.55f}, {1, 1}});
        if (button("curve.hard", Tr(L"硬く (強く押すと太く)"))) preset({{0, 0}, {0.6f, 0.3f}, {1, 1}});
        if (button("pad.clear", Tr(L"試し書きを消す"))) pad_.strokes.clear();
    }

    // ---- 書き出し (ファイル ▸ エクスポート…): ゲームの書き出しと同じフォルダの形の窓 -------------------------------
    void OpenExportWindow() {
        if (!pic_) return;
        if (exportWindow_ && exportWindow_->IsOpen()) {
            exportWindow_->BringToFront();
            exportWindow_->Redraw();
            return;
        }
        editor::ToolWindowSpec spec;
        spec.title = Tr(L"絵の書き出し");
        spec.widthDip = 560;
        spec.heightDip = 430;
        spec.minWidthDip = 420;
        spec.minHeightDip = 330;
        spec.refreshSeconds = 0.5;  // (開いている絵・アセットの名前が変わったら)
        w::UseFolderWindowShape(spec, 1);
        spec.draw = [this](ui::Context& c, float width, float height) { DrawExportWindow(c, width, height); };
        exportWindow_ = host_.OpenToolWindow(std::move(spec));
        if (!exportWindow_) log::Warn("書き出しの窓を作れませんでした");
    }

    void DrawExportWindow(ui::Context& c, float width, float height) {
        const std::wstring titles[] = {Tr(L"エクスポート")};
        const std::wstring status = pic_ ? TrF(L"絵の書き出し ・ {}", Utf8ToWide(PictureName())) : Tr(L"絵の書き出し");
        const w::FolderWindowLayout l = w::DrawFolderWindow(c, width, height, titles, exportTab_, status, [this] {
            if (exportWindow_) exportWindow_->Close();
        });
        DrawExportTab(c, l.content);
    }

    static std::wstring ExportProblemText(ExportProblem p) {
        switch (p) {
            case ExportProblem::None: return {};
            case ExportProblem::NameEmpty: return Tr(L"ファイル名を入れてください。");
            case ExportProblem::NameBadChar: return Tr(L"ファイル名に使えない記号があります (/ : * ? < > | など。最後の「.」も)。");
            case ExportProblem::FolderEmpty: return Tr(L"保存先を入れるか、「参照…」で選んでください。");
            case ExportProblem::FolderNotAbsolute: return Tr(L"保存先は C:\\… のようなフォルダーの場所で書いてください。");
        }
        return {};
    }

    void DrawExportTab(ui::Context& c, const Rect& r) {
        auto& p = c.P();
        const Rect area = r.Inset(16, 8, 16, 12);
        ui::TextStyle dim{12, false, ui::HAlign::Left, ui::VAlign::Center, false, true, theme::TextDim};
        if (!pic_) {
            p.Text({area.x, area.y, area.w, 24}, Tr(L"絵が開かれていません。"), dim);
            return;
        }
        // ファイル名の欄: 既定は絵の名前 (別の絵を開いたら入れ直す)。
        const fs::path file = CurrentFile();
        if (exportNameFor_ != file) {
            exportNameFor_ = file;
            exportName_ = PictureName();
            exportResult_.clear();
        }
        constexpr float kLabelW = 110, kRowH = 30, kGap = 10, kBrowseW = 96;
        const ui::TextStyle label{theme::FontSize, false, ui::HAlign::Left, ui::VAlign::Center, false, true, theme::Text};
        const float x = area.x + kLabelW, fw = std::max(60.f, area.w - kLabelW);
        float y = area.y;

        // ファイル形式 (今は PNG だけ。足すと区切りが増える)
        p.Text({area.x, y, kLabelW, kRowH}, Tr(L"ファイル形式"), label);
        std::vector<std::wstring> names;
        for (const ExportFormatInfo& f : ExportFormats()) names.push_back(Tr(f.name));
        std::vector<std::wstring_view> views(names.begin(), names.end());
        int chosen = 0;
        for (size_t i = 0; i < ExportFormats().size(); ++i) {
            if (ExportFormats()[i].format == export_.format) chosen = static_cast<int>(i);
        }
        const float segW = std::min(fw, w::SegmentedWidth(c, views));
        if (const int hit = w::Segmented(c, "illust.export.format", {x, y + 2, segW, kRowH - 4}, views, chosen); hit >= 0) {
            export_.format = ExportFormats()[static_cast<size_t>(hit)].format;
        }
        y += kRowH + kGap;

        // ファイル名 (拡張子は右に出す)
        const std::wstring ext = Utf8ToWide(FormatInfo(export_.format).extension);
        const float extW = p.TextWidth(ext, theme::FontSize) + 8;
        p.Text({area.x, y, kLabelW, kRowH}, Tr(L"ファイル名"), label);
        w::TextField(c, "illust.export.name", {x, y, fw - extW, kRowH}, exportName_, Tr(L"書き出すファイルの名前"));
        p.Text({x + fw - extW + 6, y, extW, kRowH}, ext, dim);
        y += kRowH + kGap;

        // アセットに保存する: オンの間、保存先の欄と「参照…」は灰色で変えられない (絵と同じフォルダーに出す)。
        w::Checkbox(c, "illust.export.assets", {x, y, fw, kRowH}, export_.toAssets, Tr(L"アセットに保存する (絵と同じフォルダー)"));
        y += kRowH + 4;
        const fs::path assets = host_.GetProject().AssetsDir();
        p.Text({area.x, y, kLabelW, kRowH}, Tr(L"保存先"), export_.toAssets ? dim : label);
        const float fieldW = std::max(40.f, fw - kBrowseW - 8);
        if (export_.toAssets) {
            std::string shown = PathToUtf8(ExportFolder(export_, file, assets));  // (見せるだけ。打っても変わらない)
            w::TextField(c, "illust.export.folder", {x, y, fieldW, kRowH}, shown, {}, false);
        } else {
            w::TextField(c, "illust.export.folder", {x, y, fieldW, kRowH}, export_.folder, Tr(L"書き出すフォルダー"));
        }
        if (w::Button(c, "illust.export.browse", {x + fieldW + 8, y, kBrowseW, kRowH}, Tr(L"参照…"), w::ButtonKind::Secondary, !export_.toAssets)) {
            const fs::path now = export_.folder.empty() ? fs::path() : PathFromUtf8(export_.folder);
            const fs::path found = now.empty() ? fs::path() : platform::ExistingFolderAtOrAbove(now);
            host_.PickFolder(Tr(L"書き出すフォルダーを選ぶ"), found.empty() ? host_.GetProject().Root() : found,
                             [this](fs::path folder) { export_.folder = PathToUtf8(folder); });
        }
        y += kRowH + kGap + 4;

        // どこに出すか / 何が足りないか
        const ExportProblem problem = CheckExport(export_, exportName_);
        const fs::path target = problem == ExportProblem::None ? ExportTarget(ExportFolder(export_, file, assets), exportName_, export_.format) : fs::path();
        ui::TextStyle note{12, false, ui::HAlign::Left, ui::VAlign::Top, true, false, theme::TextDim};
        std::wstring noteText;
        if (problem != ExportProblem::None) {
            noteText = ExportProblemText(problem);
            note.color = theme::Warn;
        } else {
            noteText = TrF(L"保存するファイル: {}\n見えているレイヤーを重ねた 1 枚を書き出します ({} x {})。", target.native(), pic_->width, pic_->height);
        }
        p.Text({area.x, y, area.w, 40}, noteText, note);
        y += 44;

        if (w::Button(c, "illust.export.go", {area.x, y, 150, 34}, Tr(L"エクスポート"), w::ButtonKind::Primary, problem == ExportProblem::None)) {
            c.ClearFocus();
            StartExport(target);
        }
        if (!exportResult_.empty()) {
            ui::TextStyle rs{12, false, ui::HAlign::Left, ui::VAlign::Top, true, false, exportOk_ ? theme::Text : theme::Danger};
            p.Text({area.x, y + 44, area.w - (exportOk_ ? 130 : 0), 40}, exportResult_, rs);
            if (exportOk_ && w::Button(c, "illust.export.reveal", {area.Right() - 124, y + 42, 124, 28}, Tr(L"フォルダーを開く"))) {
                platform::ShowInExplorer(exportDone_);
            }
        }
    }

    // エクスポート: 保存先のフォルダーが無ければ (アセットのときは作る)、同じ名前があれば上書きしてよいか聞く。
    void StartExport(const fs::path& target) {
        std::error_code ec;
        if (!fs::is_directory(target.parent_path(), ec)) {
            if (export_.toAssets) {
                fs::create_directories(target.parent_path(), ec);
            } else {
                exportOk_ = false;
                exportResult_ = TrF(L"保存先のフォルダーがありません: {}", target.parent_path().native());
                return;
            }
        }
        if (fs::exists(target, ec)) {
            host_.Ask(Tr(L"上書きしますか"), TrF(L"「{}」はもうあります。上書きしますか。", target.filename().native()), {Tr(L"上書きする"), Tr(L"やめる")},
                      [this, target](int b) {
                          if (b == 0) queued_ = [this, target] { WriteExport(target); };
                      });
            return;
        }
        WriteExport(target);
    }

    void WriteExport(const fs::path& target) {
        if (!pic_) return;
        std::string err;
        const auto bytes = EncodeExport(*pic_, export_.format, Encoder());
        if (!bytes || !platform::WriteFileAtomic(target, *bytes, &err)) {
            log::Error("書き出せませんでした: {} ({})", PathToUtf8(target), err.empty() ? std::string("変換に失敗") : err);
            exportOk_ = false;
            exportResult_ = TrF(L"書き出せませんでした: {}", target.native());
        } else {
            log::Info("書き出しました (見えているレイヤーを重ねた 1 枚): {}", PathToUtf8(target));
            exportOk_ = true;
            exportDone_ = target;
            exportResult_ = TrF(L"保存しました: {}", target.native());
        }
        if (exportWindow_) exportWindow_->Redraw();
    }

    // ---- レイヤーの操作 (Undo の 1 件ずつ) ------------------------------------------------------
    std::vector<ItemId> CurrentIds() const { return pic_ && pic_->Find(pic_->current) ? std::vector<ItemId>{pic_->current} : std::vector<ItemId>{}; }
    std::vector<ItemId> AllIds() const {
        std::vector<ItemId> ids;
        if (pic_) {
            for (const Layer& l : pic_->layers) ids.push_back(l.id);
        }
        return ids;
    }

    std::function<reflect::EditTarget()> ResolveInfo(uint64_t id) {
        return [this, id]() -> reflect::EditTarget {
            if (pic_) {
                if (Layer* l = pic_->Find(id)) return {&l->info, &l->infoUnknowns};
            }
            return {};
        };
    }

    void InspectLayer(uint64_t id) {
        if (!pic_ || !pic_->Find(id)) {
            host_.Inspect({});
            return;
        }
        host_.Inspect(editor::Inspectable::Single(reflect::TypeOf<LayerInfo>(), ResolveInfo(id), Tr(L"レイヤー")));
    }

    void SetInfoField(uint64_t id, std::string_view field, json::Value after, std::string label) {
        if (!pic_) return;
        Layer* l = pic_->Find(id);
        const auto& type = reflect::TypeOf<LayerInfo>();
        const size_t f = FieldIndex(type, field);
        if (!l || f >= type.fields.size()) return;
        json::Value before = reflect::SaveField(type.fields[f], &l->info, &l->infoUnknowns);
        host_.History().Push(std::make_unique<reflect::SetFieldCommand>(type, reflect::FieldPath{f}, std::move(before), std::move(after),
                                                                        ResolveInfo(id), std::move(label)),
                             false);
    }

    // レイヤーの並び (足す・消す・並べ替え・結合・PNG の読み込み) を `after` にする。絵そのものは共有するので軽い。
    void ChangeLayers(std::vector<Layer> after, uint64_t currentAfter, std::string label) {
        if (!pic_) return;
        auto before = std::make_shared<const std::vector<Layer>>(pic_->layers);
        auto next = std::make_shared<const std::vector<Layer>>(std::move(after));
        const uint64_t currentBefore = pic_->current;
        const size_t bytes = RasterBytesNotIn(*before, *next) + RasterBytesNotIn(*next, *before);
        auto set = [this](const std::vector<Layer>& layers, uint64_t current) {
            if (!pic_) return;
            pic_->layers = layers;
            pic_->current = pic_->Find(current) ? current : (layers.empty() ? 0 : layers.back().id);
            fileDirty_ = true;
            MarkAll();
            host_.SelectInTree({pic_->current});
            InspectLayer(pic_->current);
        };
        set(*next, currentAfter);
        host_.History().Push(std::make_unique<FnCommand>(std::move(label), [set, next, currentAfter] { set(*next, currentAfter); },
                                                         [set, before, currentBefore] { set(*before, currentBefore); }, bytes));
    }

    void NewLayer() {
        if (!pic_) return;
        Layer l;
        l.id = pic_->NewId();
        l.info.name = std::format("{} {}", TrU8("レイヤー"), pic_->layers.size());
        l.pixels = std::make_shared<paint::Raster>(pic_->width, pic_->height);
        std::vector<Layer> after = pic_->layers;
        const uint64_t id = l.id;
        after.insert(after.begin() + (pic_->IndexOf(pic_->current) + 1), std::move(l));
        ChangeLayers(std::move(after), id, "新しいレイヤー");
    }

    void DuplicateLayer() {
        if (!pic_) return;
        const int i = pic_->IndexOf(pic_->current);
        if (i < 0) return;
        Layer l = pic_->layers[static_cast<size_t>(i)];
        l.id = pic_->NewId();
        l.info.name = std::format("{} {}", l.info.name, TrU8("のコピー"));
        l.pixels = std::make_shared<paint::Raster>(*l.pixels);
        std::vector<Layer> after = pic_->layers;
        const uint64_t id = l.id;
        after.insert(after.begin() + (i + 1), std::move(l));
        ChangeLayers(std::move(after), id, "レイヤーを複製");
    }

    void DeleteLayers(const std::vector<ItemId>& ids) {
        if (!pic_) return;
        const std::unordered_set<ItemId> gone(ids.begin(), ids.end());
        std::vector<Layer> after;
        int firstGone = -1;
        for (size_t i = 0; i < pic_->layers.size(); ++i) {
            if (gone.contains(pic_->layers[i].id)) {
                if (firstGone < 0) firstGone = static_cast<int>(i);
            } else {
                after.push_back(pic_->layers[i]);
            }
        }
        if (firstGone < 0) return;
        if (after.empty()) {
            Hint(Tr(L"最後のレイヤーは消せません。"));
            return;
        }
        const uint64_t current = after[static_cast<size_t>(std::clamp(firstGone - 1, 0, static_cast<int>(after.size()) - 1))].id;
        ChangeLayers(std::move(after), current, "レイヤーを消す");
    }

    void MergeDown() {
        if (!pic_) return;
        const int i = pic_->IndexOf(pic_->current);
        if (i <= 0) return;
        const Layer& top = pic_->layers[static_cast<size_t>(i)];
        const Layer& below = pic_->layers[static_cast<size_t>(i - 1)];
        // トーンのレイヤーは網点にした絵で結合する (結合したレイヤーは普通のレイヤー。網点は絵になる)。
        auto merged = std::make_shared<paint::Raster>(LayerLook(below, pic_->dpi));
        if (top.info.visible) {
            if (const auto tone = ToneStyleOf(top.info, pic_->dpi)) {
                paint::ToneOver(*merged, *top.pixels, *tone, top.info.opacity / 100.f, merged->Bounds());
            } else {
                paint::CompositeOver(*merged, *top.pixels, top.info.opacity / 100.f, merged->Bounds());
            }
        }
        std::vector<Layer> after = pic_->layers;
        after[static_cast<size_t>(i - 1)].pixels = merged;
        after[static_cast<size_t>(i - 1)].info.tone.kind = ToneKind::None;
        after.erase(after.begin() + i);
        ChangeLayers(std::move(after), below.id, "下のレイヤーと結合");
    }

    // 反転 (絵そのもの)。2 回で元に戻るので、する / 戻すは同じ。
    void FlipLayers(std::vector<ItemId> ids, bool horizontal) {
        if (!pic_ || ids.empty()) return;
        auto flip = [this, ids, horizontal] {
            if (!pic_) return;
            for (const ItemId id : ids) {
                if (Layer* l = pic_->Find(id); l && l->pixels) {
                    if (horizontal) {
                        paint::FlipHorizontal(*l->pixels);
                    } else {
                        paint::FlipVertical(*l->pixels);
                    }
                }
            }
            fileDirty_ = true;
            MarkAll();
        };
        flip();
        host_.History().Push(std::make_unique<FnCommand>(horizontal ? "左右反転" : "上下反転", flip, flip, 0));
    }

    // 描いた結果 (触ったタイルの前と後) を Undo の 1 件に。もう絵に入っている。
    void PushPixels(uint64_t layerId, paint::TileEdit edit, std::string label) {
        if (auto cmd = PixelsCommand(layerId, std::move(edit), std::move(label))) host_.History().Push(std::move(cmd));
    }

    // 描いたピクセルの Undo のコマンド (もう描いてある。積むのは呼ぶ側。変わっていない: null)。
    std::unique_ptr<ICommand> PixelsCommand(uint64_t layerId, paint::TileEdit edit, std::string label) {
        if (edit.Empty()) return nullptr;
        fileDirty_ = true;
        auto find = [this, layerId]() -> Layer* { return pic_ ? pic_->Find(layerId) : nullptr; };
        auto applied = [this](paint::IRect r) {
            fileDirty_ = true;
            MarkDirty(r);
        };
        return MakePixelsCommand(std::move(label), std::move(find), std::move(edit), std::move(applied));
    }

    // ---- 色 -------------------------------------------------------------------------------
    void SwapColors() {
        std::swap(tools_.color, tools_.subColor);
        tools_.transparent = false;
    }

    // 色を選ぶ部品が持つ HSV と # の欄 (描く色・もう 1 つの色で 1 つずつ)。
    struct ColorEdit {
        float h = 0, s = 0, v = 0, a = 1;
        Color shown{-1, -1, -1, -1};  // (この部品が見せている色: 違えば HSV を合わせ直す)
        std::string hex;
    };

    // 色を選ぶ部品 (四角と帯・その下に見本と # の欄) を `r` に描く。「色」のパネルと、道具の列の小窓が使う。色が変わったら true。
    static constexpr float kPickerRow = 26;
    bool DrawColorEdit(ui::Context& c, std::string_view id, const Rect& r, ColorEdit& e, Color& color) {
        if (!(color == e.shown)) {
            // HSV を今の色に合わせる (灰色・黒にしても色相・彩度を忘れない)。
            const paint::Hsv h = paint::RgbToHsv(color.r, color.g, color.b);
            if (h.s > 0 && h.v > 0) e.h = h.h;
            if (h.v > 0) e.s = h.s;
            e.v = h.v;
            e.a = color.a;
            e.shown = color;
        }
        bool changed = false;
        c.PushId(id);
        const float side = std::clamp(std::min(r.w - 48, r.h - kPickerRow - 8), 40.f, 400.f);
        const Rect picker{r.x, r.y, side + 48, side};
        if (w::ColorPicker(c, "picker", picker, e.h, e.s, e.v, e.a)) {
            float cr = 0, cg = 0, cb = 0;
            paint::HsvToRgb({e.h, e.s, e.v}, cr, cg, cb);
            color = {cr, cg, cb, e.a};
            e.shown = color;
            changed = true;
        }
        const float y = picker.Bottom() + 8;
        w::DrawAlphaSwatch(c, {r.x, y, kPickerRow, kPickerRow}, color);
        const Rect field{r.x + kPickerRow + 8, y, std::min(130.f, std::max(60.f, r.w - kPickerRow - 8)), kPickerRow};
        if (c.Focused() != c.MakeId("hex")) e.hex = HexOf(color);
        if (w::TextField(c, "hex", field, e.hex, L"#RRGGBBAA")) {
            if (const auto col = ParseHex(e.hex)) {
                changed |= !(*col == color);
                color = *col;
            }
        }
        c.PopId();
        return changed;
    }

    // 道具の列の色を押したときの小窓 (外を押すか Esc で閉じる)。
    void DrawColorPopup(ui::Context& c) {
        if (!colorPopup_.open) return;
        const ui::Input& in = c.In();
        constexpr float kPad = 10, kSide = 200;
        const float bw = kSide + 48 + 2 * kPad, bh = kSide + 8 + kPickerRow + 2 * kPad;
        const Rect vp = c.Viewport();
        const Rect box{std::clamp(colorPopup_.x, vp.x + 4, std::max(vp.x + 4, vp.Right() - bw - 4)),
                       std::clamp(colorPopup_.y, vp.y + 4, std::max(vp.y + 4, vp.Bottom() - bh - 4)), bw, bh};
        const bool fresh = std::exchange(colorPopup_.fresh, false);
        if ((!fresh && (in.pressed[0] || in.pressed[1]) && !box.Contains(in.mouseX, in.mouseY)) || c.KeyPressed(ui::Key::Escape)) {
            colorPopup_.open = false;
            c.ClearFocus();
            c.RequestRedraw();
            return;
        }
        c.BeginPopup();
        w::DrawSurface(c, box, w::Surface::Popup, 6.f);
        if (colorPopupSub_) {
            DrawColorEdit(c, "illust.pickSub", box.Inset(kPad, kPad, kPad, kPad), subEdit_, tools_.subColor);
        } else if (DrawColorEdit(c, "illust.pickMain", box.Inset(kPad, kPad, kPad, kPad), mainEdit_, tools_.color)) {
            tools_.transparent = false;
        }
        c.EndPopup();
        c.BlockInputUnder(box);  // (次のフレーム: 下のボタンやキャンバスはこの上のクリックを受けない)
    }

    void PickColor(Pt p) {
        if (!pic_) return;
        CompositeDirty();
        const int x = static_cast<int>(std::floor(p.x)), y = static_cast<int>(std::floor(p.y));
        if (x < 0 || y < 0 || x >= composite_.Width() || y >= composite_.Height()) return;
        const paint::Rgba8 px = composite_.At(x, y);
        if (px.a == 0) {
            Hint(Tr(L"透明な所なので、色を取りませんでした。"));
            return;
        }
        tools_.color = FromRgba8(px);
        tools_.transparent = false;
    }

    // ---- 合成と表示 ---------------------------------------------------------------------------
    void MarkDirty(paint::IRect r) {
        if (!r.Empty()) dirty_ = dirty_.Union(r);
    }
    void MarkAll() {
        if (pic_) dirty_ = {0, 0, pic_->width, pic_->height};
    }

    uint64_t InfoSignature() const {
        uint64_t h = 1469598103934665603ull;
        auto mix = [&h](uint64_t v) { h = (h ^ v) * 1099511628211ull; };
        mix(pic_->layers.size());
        mix(static_cast<uint64_t>(pic_->dpi));
        for (const Layer& l : pic_->layers) {
            mix(l.id);
            mix(std::hash<std::string>{}(l.info.name));
            mix(l.info.visible ? 1 : 0);
            mix(static_cast<uint64_t>(std::lround(l.info.opacity * 10.f)));
            mix(l.info.lockAlpha ? 1 : 0);
            const LayerTone& t = l.info.tone;  // (トーンの欄を変えると網点が変わる)
            mix(static_cast<uint64_t>(t.kind) * 8 + static_cast<uint64_t>(t.unit));
            for (const float v : {t.lpi, t.pixels, t.density, t.angle, t.color.r, t.color.g, t.color.b}) mix(static_cast<uint64_t>(std::llround(v * 1000.f)));
            mix(reinterpret_cast<uintptr_t>(l.pixels.get()));
        }
        return h;
    }

    // 変わった所だけ合成し直す (GPU へは UploadComposite で)。
    void CompositeDirty() {
        if (!pic_) return;
        if (composite_.Width() != pic_->width || composite_.Height() != pic_->height) {
            composite_ = paint::Raster(pic_->width, pic_->height);
            MarkAll();
        }
        const paint::IRect d = dirty_.Intersect(composite_.Bounds());
        dirty_ = {};
        if (d.Empty()) return;
        // 確定する前のグラデーション・変形は、そのレイヤーを見本の絵に差し替えて見せる。
        const LayerOverride over = xf_       ? LayerOverride{xf_->layer, &xf_->preview}
                                   : adjust_ ? LayerOverride{adjust_->layer, &adjust_->preview}
                                   : grad_   ? LayerOverride{grad_->layer, &grad_->preview}
                                             : LayerOverride{};
        Composite(*pic_, composite_, d, over.pixels ? &over : nullptr);
        gpuDirty_ = gpuDirty_.Union(d);
    }

    void UploadComposite(ui::Context& c) {
        CompositeDirty();
        ID2D1DeviceContext* dc = c.P().DC();
        const uint64_t gen = host_.Graphics().Generation();
        if (!bitmap_ || bitmapGen_ != gen || bitmapW_ != pic_->width || bitmapH_ != pic_->height) {
            bitmap_.Reset();
            const auto props = D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
            if (!dc || FAILED(dc->CreateBitmap(D2D1::SizeU(static_cast<UINT32>(pic_->width), static_cast<UINT32>(pic_->height)), nullptr, 0, props,
                                               &bitmap_))) {
                bitmap_.Reset();
                return;
            }
            bitmapGen_ = gen;
            bitmapW_ = pic_->width;
            bitmapH_ = pic_->height;
            gpuDirty_ = composite_.Bounds();
        }
        const paint::IRect d = gpuDirty_.Intersect(composite_.Bounds());
        gpuDirty_ = {};
        if (d.Empty()) return;
        const size_t stride = static_cast<size_t>(d.Width()) * 4;
        upload_.resize(stride * static_cast<size_t>(d.Height()));
        paint::ToPremultipliedBgra(composite_, d, upload_.data(), stride);
        const D2D1_RECT_U dst{static_cast<UINT32>(d.x0), static_cast<UINT32>(d.y0), static_cast<UINT32>(d.x1), static_cast<UINT32>(d.y1)};
        bitmap_->CopyFromMemory(&dst, upload_.data(), static_cast<UINT32>(stride));
    }

    // (式は CanvasView.h: 絵を描くのと同じ)
    Rect PictureRect() const { return illustration::PictureRect(view_, canvasArea_, pic_->width, pic_->height); }
    Pt ToPicture(float sx, float sy) const { return illustration::ToPicture(view_, canvasArea_, pic_->width, pic_->height, sx, sy); }
    Pt ToScreen(float px, float py) const { return illustration::ToScreen(view_, canvasArea_, pic_->width, pic_->height, px, py); }
    void FitView() {
        if (pic_) illustration::FitView(view_, canvasArea_, pic_->width, pic_->height);
    }
    void ZoomAt(float mx, float my, float factor) { illustration::ZoomAt(view_, canvasArea_, pic_->width, pic_->height, mx, my, factor); }

    void Hint(std::wstring text) {
        hint_ = std::move(text);
        hintUntil_ = -1;  // (次に描くときに、そこから 3 秒)
        host_.Redraw();
    }

    // ---- 描く -----------------------------------------------------------------------------
    paint::MaskedPaint::Paint PaintFor(const Layer& layer, int opacity, bool erase) const {
        paint::MaskedPaint::Paint p;
        p.color = ToRgba8(tools_.color);
        p.opacity = std::clamp(opacity, 0, 100) / 100.f;
        p.erase = erase;
        p.lockAlpha = layer.info.lockAlpha;
        p.clip = Clip();
        return p;
    }

    // ---- 範囲選択 (docs/PAINT.md 4 章) -----------------------------------------------------------
    // 描く道具はみな範囲の中だけに描く (MaskedPaint::Paint::clip・グラデーションの clip)。選ぶ・解除・反転・中を消す
    // は Undo に積む。範囲は絵に保存しない。
    const std::vector<uint8_t>* Clip() const {
        return pic_ && !sel_.Empty() && sel_.w == pic_->width && sel_.h == pic_->height ? &sel_.v : nullptr;
    }

    // 範囲を変える (Undo 1 件)。同じなら積まない。
    void SetSelection(paint::SelectionMask next, std::string label) {
        if (auto cmd = SelectionCommand(std::move(next), std::move(label))) host_.History().Push(std::move(cmd));
    }

    // 範囲を変えて、その Undo のコマンドを返す (積むのは呼ぶ側。同じ: null)。
    std::unique_ptr<ICommand> SelectionCommand(paint::SelectionMask next, std::string label) {
        if (next.v == sel_.v) return nullptr;
        auto before = std::make_shared<paint::SelectionMask>(sel_);
        auto after = std::make_shared<paint::SelectionMask>(std::move(next));
        const size_t bytes = before->v.size() + after->v.size();
        ApplySelection(*after);
        return std::make_unique<FnCommand>(std::move(label), [this, after] { ApplySelection(*after); }, [this, before] { ApplySelection(*before); },
                                           bytes);
    }

    void ApplySelection(const paint::SelectionMask& m) {
        sel_ = m;
        selOutline_ = paint::MaskOutline(sel_);
        if (grad_) RenderGradient();
        host_.Redraw();
    }

    void SelectAll() {
        if (pic_) SetSelection(paint::AllMask(pic_->width, pic_->height), "全部を選ぶ");
    }
    void Deselect() {
        if (pic_) SetSelection({}, "選択を解除");
    }
    void InvertSelection() {
        if (!pic_) return;
        paint::SelectionMask m = Clip() ? sel_ : paint::SelectionMask{};
        paint::InvertMask(m, pic_->width, pic_->height);
        SetSelection(std::move(m), "選択を反転");
    }

    // 範囲を広げる / 狭める (ピクセル数)・絵の解像度 (dpi) を聞く小さな窓。決定で Undo 1 件。
    void DrawGrowDialog(ui::Context& c) {
        if (!growDialog_) return;
        const bool was = c.InputEnabled();
        c.SetInputEnabled(true);
        auto& p = c.P();
        GrowDialog& d = *growDialog_;
        const bool dpi = d.ask == NumberAsk::Dpi;
        const int lo = dpi ? kMinDpi : 1, hi = dpi ? kMaxDpi : kMaxGrow;
        constexpr float kField = 32;
        const std::wstring title = dpi ? Tr(L"絵の解像度") : d.ask == NumberAsk::Grow ? Tr(L"範囲を広げる") : Tr(L"範囲を狭める");
        const Rect cr = w::BeginModal(c, 420, 20 + 4 + kField + 12 + 36 + 36 + 20, title);
        const ui::TextStyle label{12, true, ui::HAlign::Left, ui::VAlign::Center, false, true, theme::TextDim};
        const ui::TextStyle unit{theme::FontSize, false, ui::HAlign::Left, ui::VAlign::Center, false, true, theme::TextDim};
        float y = cr.y;
        p.Text({cr.x, y, cr.w, 20},
               dpi ? TrF(L"1 インチのピクセル数 ({}〜{} dpi。トーンの線数に使います)", lo, hi)
                   : d.ask == NumberAsk::Grow ? TrF(L"広げる幅 (1〜{} ピクセル)", hi) : TrF(L"狭める幅 (1〜{} ピクセル)", hi),
               label);
        y += 24;
        if (d.focus) {
            c.FocusText(c.MakeId("illust.grow.px"), Utf8ToWide(d.pixels), true);
            d.focus = false;
        }
        w::TextField(c, "illust.grow.px", {cr.x, y, 150, kField}, d.pixels, {}, true, true);
        p.Text({cr.x + 158, y, 40, kField}, dpi ? L"dpi" : L"px", unit);
        const std::optional<int> px = ParsePixels(d.pixels);
        const bool ok = px && *px >= lo && *px <= hi;
        const Rect okRect{cr.Right() - 120, cr.Bottom() - 36, 120, 36};
        const Rect back{cr.x, okRect.y, 110, 36};
        if (w::Button(c, "illust.grow.back", back, Tr(L"やめる")) || c.KeyPressed(ui::Key::Escape)) {
            c.ClearFocus();
            growDialog_.reset();
        } else if (w::Button(c, "illust.grow.ok", okRect, Tr(L"決定"), w::ButtonKind::Primary, ok) || (ok && c.KeyPressed(ui::Key::Enter))) {
            c.ClearFocus();
            const NumberAsk ask = d.ask;
            const int value = *px;
            if (!dpi) lastGrow_ = d.pixels;
            growDialog_.reset();
            if (ask == NumberAsk::Dpi) {
                SetDpi(value);
            } else if (Clip()) {
                const int amount = ask == NumberAsk::Grow ? value : -value;
                paint::SelectionMask m = sel_;
                paint::GrowMask(m, amount);
                SetSelection(std::move(m), amount > 0 ? "範囲を広げる" : "範囲を狭める");
            }
        }
        c.RequestRedraw();
        c.SetInputEnabled(was);
    }

    // 絵の解像度 (トーンの線数をピクセルにする)。Undo に積む (ファイルに入る)。
    void SetDpi(int dpi) {
        if (!pic_ || pic_->dpi == dpi) return;
        auto set = [this](int v) {
            if (!pic_) return;
            pic_->dpi = v;
            fileDirty_ = true;
            MarkAll();
        };
        const int before = pic_->dpi;
        set(dpi);
        host_.History().Push(std::make_unique<FnCommand>("絵の解像度", [set, dpi] { set(dpi); }, [set, before] { set(before); }, 0));
    }

    // ---- トーン (docs/PAINT.md 7 章・NEXT_DESIGN 17-d) ------------------------------------------
    // トーンのレイヤー = 普通の絵 + LayerInfo::tone。描いた所が網点で見える (合成は Picture.cpp の Composite)。
    Layer MakeToneLayer(ToneKind kind, int density) const {
        Layer l;
        l.id = 0;
        l.info.tone.kind = kind == ToneKind::None ? ToneKind::Dot : kind;
        l.info.tone.density = static_cast<float>(std::clamp(density, 1, 100));
        l.info.name = std::format("{} {}%", TrU8("トーン"), std::clamp(density, 1, 100));
        l.pixels = std::make_shared<paint::Raster>(pic_->width, pic_->height);
        return l;
    }

    // 新しいトーンのレイヤーを今のレイヤーの上に入れる (Undo 1 件)。mask があれば、その所を黒で塗って入れる。
    void InsertToneLayer(Layer l, const std::vector<uint8_t>* mask, paint::IRect bounds, int opacity, std::string label) {
        if (!pic_) return;
        l.id = pic_->NewId();
        if (mask && !bounds.Empty()) {
            paint::MaskedPaint::Paint paint;
            paint.color = {0, 0, 0, 255};
            paint.opacity = std::clamp(opacity, 0, 100) / 100.f;
            paint.clip = Clip();  // (塗りつぶしと同じく、選択範囲の中だけ)
            painter_.Begin(l.pixels.get(), paint);
            painter_.CoverMask(*mask, bounds);
            painter_.TakeDirty();
            painter_.End();  // (新しいレイヤーなので、描いた所の Undo は要らない: レイヤーごと消える)
        }
        std::vector<Layer> after = pic_->layers;
        const uint64_t id = l.id;
        after.insert(after.begin() + (pic_->IndexOf(pic_->current) + 1), std::move(l));
        ChangeLayers(std::move(after), id, std::move(label));
    }

    void NewToneLayer() {
        if (!pic_) return;
        InsertToneLayer(MakeToneLayer(ToneKind::Dot, 30), nullptr, {}, 100, "新しいトーンのレイヤー");
    }

    // 選択範囲にトーンを貼る: 範囲の所を塗った、新しいトーンのレイヤー。
    void ToneFromSelection() {
        if (!pic_ || !Clip()) return;
        const paint::IRect bounds = paint::MaskBounds(sel_);
        if (bounds.Empty()) return;
        InsertToneLayer(MakeToneLayer(ToneKind::Dot, 30), &sel_.v, bounds, 100, "選択範囲にトーンを貼る");
    }

    // 塗りつぶしの「トーンで塗る」の囲みを探す絵: 見えているレイヤーから、トーンのレイヤーを除いて重ねた 1 枚
    // (網点はすき間だらけで、囲みにならない)。
    paint::Raster FlattenWithoutTones() const {
        Picture lines;
        lines.width = pic_->width;
        lines.height = pic_->height;
        lines.dpi = pic_->dpi;
        for (const Layer& l : pic_->layers) {
            if (l.info.tone.kind == ToneKind::None) lines.layers.push_back(l);
        }
        return Flatten(lines);
    }

    // ---- 色を変える (docs/PAINT.md 4 章) ----------------------------------------------------------
    // 範囲の中 (選んでいなければレイヤー全部) の色を変える。透明度は変えない。色相・彩度・明度と、明るさ・コントラストは
    // 小さな窓のスライダーで、動かすたびにキャンバスで見られる (レイヤーは変えず、合成で差し替え)。決定で Undo 1 件。
    // 描く色に塗り替える・色を反転はすぐ (Undo 1 件)。
    enum class AdjustKind { Hsv, BrightnessContrast };
    struct AdjustEdit {
        AdjustKind kind = AdjustKind::Hsv;
        uint64_t layer = 0;
        paint::IRect region;
        paint::Raster base;     // 変える前のレイヤー
        paint::Raster preview;  // 変えた見本
        float values[3] = {0, 0, 0};  // 色相・彩度・明度 / 明るさ・コントラスト
        float shown[3] = {0, 0, 0};   // preview を作った値
        std::pair<size_t, size_t> history;
    };

    // 色を変える所 (範囲の囲み / レイヤー全部) と、そのレイヤー。描けないときは null (理由をヒントに)。
    Layer* AdjustTarget(paint::IRect* region) {
        Layer* l = pic_ ? pic_->Current() : nullptr;
        if (!l || !l->pixels) return nullptr;
        if (!l->info.visible) {
            Hint(Tr(L"隠しているレイヤーの色は変えられません (階層の目で表示してください)。"));
            return nullptr;
        }
        *region = Clip() ? paint::MaskBounds(sel_) : l->pixels->Bounds();
        return region->Empty() ? nullptr : l;
    }

    std::function<paint::Rgba8(paint::Rgba8)> AdjustFn(AdjustKind kind, const float* v) const {
        if (kind == AdjustKind::Hsv) {
            const paint::HsvShift s{v[0], v[1], v[2]};
            return [s](paint::Rgba8 p) { return paint::ShiftHsv(p, s); };
        }
        const float b = v[0], k = v[1];
        return [b, k](paint::Rgba8 p) { return paint::BrightnessContrast(p, b, k); };
    }

    void OpenAdjust(AdjustKind kind) {
        if (grad_) CommitGradient();
        if (xf_) CommitTransform(true);
        paint::IRect r;
        Layer* l = AdjustTarget(&r);
        if (!l) return;
        AdjustEdit e;
        e.kind = kind;
        e.layer = l->id;
        e.region = r;
        e.base = *l->pixels;
        e.preview = e.base;
        e.history = HistoryCounts();
        adjust_ = std::move(e);
        MarkDirty(r);
    }

    // 値が変わった所だけ見本を作り直す。
    void UpdateAdjust() {
        if (!adjust_) return;
        AdjustEdit& e = *adjust_;
        Layer* l = pic_ ? pic_->Find(e.layer) : nullptr;
        if (!l || !l->pixels || HistoryCounts() != e.history) {  // (レイヤーが無くなった・変わった: やめる)
            adjust_.reset();
            MarkAll();
            return;
        }
        if (std::equal(std::begin(e.values), std::end(e.values), std::begin(e.shown))) return;
        std::copy(std::begin(e.values), std::end(e.values), std::begin(e.shown));
        paint::AdjustColors(e.base, e.preview, Clip(), e.region, AdjustFn(e.kind, e.values));
        MarkDirty(e.region);
    }

    void DrawAdjustDialog(ui::Context& c) {
        if (!adjust_) return;
        const bool was = c.InputEnabled();
        c.SetInputEnabled(true);
        auto& p = c.P();
        AdjustEdit& e = *adjust_;
        struct Row {
            const wchar_t* label;
            float min, max;
        };
        static constexpr Row kHsv[] = {{TrKey(L"色相"), -180, 180}, {TrKey(L"彩度"), -100, 100}, {TrKey(L"明度"), -100, 100}};
        static constexpr Row kBc[] = {{TrKey(L"明るさ"), -100, 100}, {TrKey(L"コントラスト"), -100, 100}};
        const std::span<const Row> rows = e.kind == AdjustKind::Hsv ? std::span<const Row>(kHsv) : std::span<const Row>(kBc);
        constexpr float kRow = 34;
        const Rect cr = w::BeginModal(c, 520, static_cast<float>(rows.size()) * kRow + 12 + 36 + 34,
                                      e.kind == AdjustKind::Hsv ? Tr(L"色相・彩度・明度") : Tr(L"明るさ・コントラスト"));
        const ui::TextStyle label{12, true, ui::HAlign::Left, ui::VAlign::Center, false, true, theme::TextDim};
        const ui::TextStyle num{theme::FontSize, false, ui::HAlign::Right, ui::VAlign::Center, false, true, theme::Text};
        float y = cr.y;
        for (size_t i = 0; i < rows.size(); ++i) {
            p.Text({cr.x, y, 110, kRow}, Tr(rows[i].label), label);
            float& v = e.values[i];
            w::Slider(c, std::format("illust.adjust.{}", i), {cr.x + 112, y + 6, cr.w - 112 - 60, kRow - 12}, v, rows[i].min, rows[i].max);
            v = std::round(v);
            p.Text({cr.Right() - 52, y, 52, kRow}, std::format(L"{:.0f}", v), num);
            y += kRow;
        }
        const Rect okRect{cr.Right() - 120, cr.Bottom() - 36, 120, 36};
        const Rect back{cr.x, okRect.y, 110, 36};
        const Rect zero{back.Right() + 10, okRect.y, 130, 36};
        if (w::Button(c, "illust.adjust.zero", zero, Tr(L"0 に戻す"))) std::fill(std::begin(e.values), std::end(e.values), 0.f);
        if (w::Button(c, "illust.adjust.back", back, Tr(L"やめる")) || c.KeyPressed(ui::Key::Escape)) {
            adjust_.reset();
            MarkAll();
        } else if (w::Button(c, "illust.adjust.ok", okRect, Tr(L"決定"), w::ButtonKind::Primary) || c.KeyPressed(ui::Key::Enter)) {
            UpdateAdjust();  // (最後に動かした値の見本)
            if (adjust_) {
                AdjustEdit done = std::move(*adjust_);
                adjust_.reset();
                Layer* l = pic_ ? pic_->Find(done.layer) : nullptr;
                const bool changed = !std::all_of(std::begin(done.values), std::end(done.values), [](float v) { return v == 0.f; });
                if (l && l->pixels && changed) {
                    const paint::IRect r = done.region;
                    auto before = paint::SnapshotTiles(*l->pixels, r);
                    for (int yy = r.y0; yy < r.y1; ++yy) {
                        std::memcpy(l->pixels->Row(yy) + static_cast<size_t>(r.x0) * 4, done.preview.Row(yy) + static_cast<size_t>(r.x0) * 4,
                                    static_cast<size_t>(r.Width()) * 4);
                    }
                    PushPixels(l->id, paint::FinishTiles(*l->pixels, std::move(before)),
                               done.kind == AdjustKind::Hsv ? "色相・彩度・明度" : "明るさ・コントラスト");
                }
                MarkAll();
            }
        }
        c.RequestRedraw();
        c.SetInputEnabled(was);
    }

    // 描く色に塗り替える (invert: false) / 色を反転 (true)。すぐ Undo 1 件。
    void AdjustNow(bool invert) {
        if (grad_) CommitGradient();
        if (xf_) CommitTransform(true);
        paint::IRect r;
        Layer* l = AdjustTarget(&r);
        if (!l) return;
        auto before = paint::SnapshotTiles(*l->pixels, r);
        const paint::Rgba8 color = ToRgba8(tools_.color);
        if (invert) {
            paint::AdjustColors(*l->pixels, *l->pixels, Clip(), r, paint::InvertRgb);
        } else {
            paint::AdjustColors(*l->pixels, *l->pixels, Clip(), r, [color](paint::Rgba8 p) { return paint::Recolor(p, color); });
        }
        MarkDirty(r);
        PushPixels(l->id, paint::FinishTiles(*l->pixels, std::move(before)), invert ? "色を反転" : "描く色に塗り替える");
    }

    void ClearSelection() {
        if (!pic_) return;
        Layer* l = pic_->Current();
        if (!Clip()) {
            Hint(Tr(L"範囲を選んでいません (範囲選択の道具 M・Ctrl+A)。"));
            return;
        }
        if (!l || !l->pixels) return;
        const paint::IRect r = paint::MaskBounds(sel_);
        auto before = paint::SnapshotTiles(*l->pixels, r);
        paint::ClearInside(*l->pixels, sel_, r);
        MarkDirty(r);
        PushPixels(l->id, paint::FinishTiles(*l->pixels, std::move(before)), "範囲の中を消す");
    }

    void BeginSelect(ui::Context& c, Pt p) {
        const SelectSettings& ss = tools_.select;
        selOp_ = ss.mode == SelectMode::Add ? paint::SelectOp::Add : ss.mode == SelectMode::Subtract ? paint::SelectOp::Subtract : paint::SelectOp::Replace;
        if (selOp_ == paint::SelectOp::Replace && c.In().shift) selOp_ = paint::SelectOp::Add;
        drag_ = Drag::Select;
        dragStart_ = dragEnd_ = p;
        lasso_ = {p.x, p.y};
    }

    // 四角の終わり (Shift: 正方形)。
    Pt SelectRectEnd(bool shift) const {
        Pt e = dragEnd_;
        if (shift) {
            const float s = std::max(std::fabs(e.x - dragStart_.x), std::fabs(e.y - dragStart_.y));
            e.x = dragStart_.x + (e.x < dragStart_.x ? -s : s);
            e.y = dragStart_.y + (e.y < dragStart_.y ? -s : s);
        }
        return e;
    }

    void FinishSelect(bool shift) {
        drag_ = Drag::None;
        if (!pic_) return;
        paint::SelectionMask shape;
        if (tools_.select.shape == SelectShape::Lasso) {
            shape = paint::PolygonMask(pic_->width, pic_->height, lasso_);
        } else {
            const Pt e = SelectRectEnd(shift);
            shape = paint::RectMask(pic_->width, pic_->height, dragStart_.x, dragStart_.y, e.x, e.y);
        }
        lasso_.clear();
        paint::SelectionMask next = Clip() ? sel_ : paint::SelectionMask{};
        paint::Combine(next, shape, selOp_);  // (新しく選ぶで何も囲まなかった = クリック: 解除)
        SetSelection(std::move(next), selOp_ == paint::SelectOp::Add ? "範囲を足す" : selOp_ == paint::SelectOp::Subtract ? "範囲を引く" : "範囲を選ぶ");
    }

    // 選んでいる範囲の縁と、ドラッグ中の形を点線で。点線は動き続ける (少しずつ描き直す)。
    void DrawSelection(ui::Context& c) {
        const float phase = static_cast<float>(std::fmod(c.Time() * 10.0, 8.0));
        bool any = false;
        if (Clip() && !selOutline_.empty() && !xf_) {  // (変形の間は枠を出す)
            std::vector<float> s;
            s.reserve(selOutline_.size());
            for (size_t i = 0; i + 3 < selOutline_.size(); i += 4) {
                const Pt a = ToScreen(selOutline_[i], selOutline_[i + 1]), b = ToScreen(selOutline_[i + 2], selOutline_[i + 3]);
                s.insert(s.end(), {a.x, a.y, b.x, b.y});
            }
            w::DrawMarchingAnts(c, s, phase);
            any = true;
        }
        if (drag_ == Drag::Paint && stroke_.Lasso()) {
            // 囲んで塗る / 消すの筆: なぞっている線 (離すと閉じて塗る)。
            const std::vector<float>& pts = stroke_.LassoPoints();
            std::vector<float> s;
            for (size_t i = 0; i + 3 < pts.size(); i += 2) {
                const Pt a = ToScreen(pts[i], pts[i + 1]), b = ToScreen(pts[i + 2], pts[i + 3]);
                s.insert(s.end(), {a.x, a.y, b.x, b.y});
            }
            w::DrawMarchingAnts(c, s, phase);
            any = true;
        }
        if (drag_ == Drag::Select) {
            std::vector<float> s;
            auto seg = [&](Pt a, Pt b) {
                const Pt sa = ToScreen(a.x, a.y), sb = ToScreen(b.x, b.y);
                s.insert(s.end(), {sa.x, sa.y, sb.x, sb.y});
            };
            if (tools_.select.shape == SelectShape::Lasso) {
                for (size_t i = 0; i + 3 < lasso_.size(); i += 2) seg({lasso_[i], lasso_[i + 1]}, {lasso_[i + 2], lasso_[i + 3]});
                if (lasso_.size() >= 4) seg({lasso_[lasso_.size() - 2], lasso_.back()}, {lasso_[0], lasso_[1]});
            } else {
                const Pt e = SelectRectEnd(c.In().shift);
                seg(dragStart_, {e.x, dragStart_.y}), seg({e.x, dragStart_.y}, e), seg(e, {dragStart_.x, e.y}), seg({dragStart_.x, e.y}, dragStart_);
            }
            w::DrawMarchingAnts(c, s, phase);
            any = true;
        }
        if (any) c.RequestFrameAfter(0.1);
    }

    void StartTool(ui::Context& c, Pt p) {
        if (tools_.tool == Tool::Select) {  // (範囲はレイヤーに描かない: 隠しているレイヤーでも選べる)
            BeginSelect(c, p);
            return;
        }
        Layer* layer = pic_->Current();
        if (!layer || !layer->pixels) return;
        if (!layer->info.visible) {
            Hint(Tr(L"隠しているレイヤーには描けません (階層の目で表示してください)。"));
            return;
        }
        switch (tools_.tool) {
            case Tool::Pen:
            case Tool::Eraser: BeginPaint(c, *layer, p); break;
            case Tool::Fill: FillAt(*layer, p); break;
            case Tool::Shape:
            case Tool::Line: BeginShape(*layer, p, tools_.tool == Tool::Line ? Drag::Line : Drag::Shape, c.In().shift); break;
            case Tool::Gradient: BeginGradient(c, *layer, p); break;
            case Tool::Transform: BeginTransformDrag(p); break;
            case Tool::Select:
            case Tool::Hand: break;
        }
    }

    // ---- 変形 (docs/PAINT.md 4 章) ---------------------------------------------------------------
    // 範囲の中身 (選んでいなければレイヤーの描いてある所) を持ち上げ、枠のつまみで動かす・大きさ・回す。確定するまで
    // レイヤーの絵は変えず、合成のときだけ見本 (持ち上げた後 + 動かした物) に差し替える。Enter で確定 (範囲も一緒に
    // 動き、Undo 1 件)、Esc でやめる。ほかの道具・レイヤーに替えても確定。途中で Undo などで履歴が動いたらやめる。
    struct TransformEdit {
        uint64_t layer = 0;
        paint::IRect source;     // 持ち上げた四角
        paint::Raster rest;      // 持ち上げた後のレイヤー
        paint::Raster floating;  // 動かす物 (source の左上が (0, 0))
        paint::Raster preview;   // rest + 動かした物
        paint::TransformBox box;
        paint::IRect shown;  // preview に動かした物を描いた所
        std::pair<size_t, size_t> history;
        Tool previous = Tool::Pen;  // 終わったら戻る道具
    };

    // 道具が「変形」になった: 始める (始められない: 前の道具に戻す)。
    bool BeginTransform(Tool previous) {
        Layer* l = pic_ ? pic_->Current() : nullptr;
        if (!l || !l->pixels) return false;
        if (!l->info.visible) {
            Hint(Tr(L"隠しているレイヤーは変形できません (階層の目で表示してください)。"));
            return false;
        }
        if (grad_) CommitGradient();
        const paint::IRect r = Clip() ? paint::MaskBounds(sel_) : paint::OpaqueBounds(*l->pixels);
        if (r.Empty()) {
            Hint(Tr(L"動かす物がありません (このレイヤーは空です)。"));
            return false;
        }
        TransformEdit e;
        e.layer = l->id;
        e.source = r;
        e.rest = *l->pixels;
        e.floating = paint::LiftOut(e.rest, Clip() ? &sel_ : nullptr, r);
        e.preview = e.rest;
        e.box = paint::TransformBox::Of(r);
        e.history = HistoryCounts();
        e.previous = previous;
        xf_ = std::move(e);
        RenderTransform();
        return true;
    }

    void RenderTransform() {
        if (!xf_) return;
        const paint::IRect old = xf_->shown.Intersect(xf_->preview.Bounds());
        for (int y = old.y0; y < old.y1; ++y) {  // (前に描いた所を、持ち上げた後の絵に戻す)
            std::memcpy(xf_->preview.Row(y) + static_cast<size_t>(old.x0) * 4, xf_->rest.Row(y) + static_cast<size_t>(old.x0) * 4,
                        static_cast<size_t>(old.Width()) * 4);
        }
        const paint::IRect drawn = paint::DrawTransformed(xf_->floating, xf_->box, xf_->preview);
        MarkDirty(old.Union(drawn).Union(xf_->source));
        xf_->shown = drawn;
    }

    // 毎フレーム: 始める・確定する・やめる。
    void UpdateTransform() {
        if (tools_.tool == Tool::Transform && !xf_ && drag_ == Drag::None) {
            const Tool prev = lastTool_ == Tool::Transform ? Tool::Pen : lastTool_;
            if (!BeginTransform(prev)) tools_.tool = prev;
        } else if (xf_ && drag_ == Drag::None && (tools_.tool != Tool::Transform || !pic_ || pic_->current != xf_->layer)) {
            CommitTransform(false);
        } else if (xf_ && HistoryCounts() != xf_->history) {
            CancelTransform(true);  // (Undo などでレイヤーが変わった)
        }
        lastTool_ = tools_.tool;
    }

    void CommitTransform(bool backToTool) {
        if (!xf_) return;
        TransformEdit e = std::move(*xf_);
        xf_.reset();
        if (drag_ == Drag::Transform) drag_ = Drag::None;
        if (backToTool && tools_.tool == Tool::Transform) tools_.tool = e.previous;
        Layer* l = pic_ ? pic_->Find(e.layer) : nullptr;
        const paint::TransformBox start = paint::TransformBox::Of(e.source);
        const bool moved = e.box.cx != start.cx || e.box.cy != start.cy || e.box.sx != start.sx || e.box.sy != start.sy || e.box.angle != start.angle;
        if (l && l->pixels && moved && l->pixels->Width() == e.preview.Width() && l->pixels->Height() == e.preview.Height()) {
            const paint::IRect r = e.source.Union(e.shown).Intersect(l->pixels->Bounds());
            auto before = paint::SnapshotTiles(*l->pixels, r);
            for (int y = r.y0; y < r.y1; ++y) {
                std::memcpy(l->pixels->Row(y) + static_cast<size_t>(r.x0) * 4, e.preview.Row(y) + static_cast<size_t>(r.x0) * 4,
                            static_cast<size_t>(r.Width()) * 4);
            }
            auto group = std::make_unique<CommandGroup>("変形");
            group->Add(PixelsCommand(l->id, paint::FinishTiles(*l->pixels, std::move(before)), "変形"));
            if (Clip()) group->Add(SelectionCommand(paint::TransformMask(sel_, e.box), "変形"));  // (範囲も一緒に動く)
            if (!group->Empty()) host_.History().Push(std::move(group));
        }
        MarkAll();
        host_.Redraw();
    }

    void CancelTransform(bool backToTool) {
        if (!xf_) return;
        const Tool prev = xf_->previous;
        xf_.reset();
        if (drag_ == Drag::Transform) drag_ = Drag::None;
        if (backToTool && tools_.tool == Tool::Transform) tools_.tool = prev;
        MarkAll();
        host_.Redraw();
    }

    void BeginTransformDrag(Pt p) {
        if (!xf_ || pic_->current != xf_->layer) return;
        xfPart_ = paint::HitBox(xf_->box, {p.x, p.y}, 9.f / std::max(view_.zoom, 0.01f));
        xfFrom_ = {p.x, p.y};
        xfStart_ = xf_->box;
        drag_ = Drag::Transform;
    }

    // 枠の 4 つの角 (画面の座標) と、マウスの下のつまみ (DrawTransformBox の番号)。
    void DrawTransformFrame(ui::Context& c) {
        if (!xf_) return;
        const auto k = xf_->box.Corners();
        Vec2 s[4];
        for (int i = 0; i < 4; ++i) {
            const Pt q = ToScreen(k[static_cast<size_t>(i)].x, k[static_cast<size_t>(i)].y);
            s[i] = {q.x, q.y};
        }
        paint::BoxPart part = xfPart_;
        if (drag_ != Drag::Transform) {
            const Pt m = ToPicture(c.In().mouseX, c.In().mouseY);
            part = paint::HitBox(xf_->box, {m.x, m.y}, 9.f / std::max(view_.zoom, 0.01f));
        }
        int hot = -1;
        switch (part) {
            case paint::BoxPart::TopLeft: hot = 0; break;
            case paint::BoxPart::TopRight: hot = 1; break;
            case paint::BoxPart::BottomRight: hot = 2; break;
            case paint::BoxPart::BottomLeft: hot = 3; break;
            case paint::BoxPart::Top: hot = 4; break;
            case paint::BoxPart::Right: hot = 5; break;
            case paint::BoxPart::Bottom: hot = 6; break;
            case paint::BoxPart::Left: hot = 7; break;
            default: break;
        }
        w::DrawTransformBox(c, s, hot);
    }

    // ---- グラデーション (docs/PAINT.md 4 章) ------------------------------------------------------
    // ドラッグで始めと終わりを決める。離しても確定せず、2 つのつまみで動かせる (見本は合成のときだけ差し替え、レイヤーの
    // 絵はまだ変えない)。Enter・道具を替える・別のレイヤー・つまみの外を押して次のグラデーションで確定 (Undo 1 件)。
    // Esc でやめる。確定するまでは保存に入らない。
    struct GradientEdit {
        uint64_t layer = 0;
        paint::Raster base;     // 描く前のレイヤー (履歴が動いたら取り直す)
        paint::Raster preview;  // base + グラデーション (合成で差し替える)
        paint::Gradient g;
        float opacity = 1.f;
        bool lockAlpha = false;
        std::pair<size_t, size_t> history;
    };

    std::pair<size_t, size_t> HistoryCounts() const { return {host_.History().UndoCount(), host_.History().RedoCount()}; }

    paint::Gradient GradientNow() const {
        const GradientSettings& gs = tools_.gradient;
        const auto& sets = Store().s.gradients;
        const GradientSet* set = gs.set >= 0 && static_cast<size_t>(gs.set) < sets.size() ? &sets[static_cast<size_t>(gs.set)] : nullptr;
        paint::Gradient g;
        g.shape = gs.shape == GradientKind::Radial ? paint::GradientShape::Radial : paint::GradientShape::Linear;
        g.stops = GradientStops(gs.colors, GradientFrom(), tools_.subColor, set);
        return g;
    }
    // グラデーションの始めの色。「透明」で描いているとき、描く色 → もう 1 つの色 は 透明 → もう 1 つの色 になる。
    Color GradientFrom() const {
        return tools_.transparent && tools_.gradient.colors == GradientColors::ToSub ? tools_.subColor.Alpha(0) : tools_.color;
    }

    void BeginGradient(ui::Context& c, Layer& layer, Pt p) {
        const ui::Input& in = c.In();
        if (grad_ && grad_->layer == layer.id) {
            // つまみを押した: それを動かす。
            const Pt s0 = ToScreen(grad_->g.x0, grad_->g.y0), s1 = ToScreen(grad_->g.x1, grad_->g.y1);
            const float d0 = std::hypot(in.mouseX - s0.x, in.mouseY - s0.y), d1 = std::hypot(in.mouseX - s1.x, in.mouseY - s1.y);
            if (std::min(d0, d1) <= 10.f) {
                gradHandle_ = d1 <= d0 ? 1 : 0;
                drag_ = Drag::Gradient;
                dragLayer_ = layer.id;
                return;
            }
        }
        if (grad_) CommitGradient();
        GradientEdit e;
        e.layer = layer.id;
        e.base = *layer.pixels;
        e.preview = e.base;
        e.g = GradientNow();
        e.g.x0 = e.g.x1 = p.x;
        e.g.y0 = e.g.y1 = p.y;
        e.opacity = std::clamp(tools_.gradient.opacity, 1, 100) / 100.f;
        e.lockAlpha = layer.info.lockAlpha;
        e.history = HistoryCounts();
        grad_ = std::move(e);
        gradHandle_ = 1;
        drag_ = Drag::Gradient;
        dragLayer_ = layer.id;
        RenderGradient();
    }

    void RenderGradient() {
        if (!grad_) return;
        paint::DrawGradient(grad_->base, grad_->preview, grad_->g, grad_->opacity, grad_->lockAlpha, Clip(), grad_->preview.Bounds());
        MarkAll();
    }

    // 毎フレーム: 確定する時か (道具・レイヤー・絵が替わった)、設定や履歴が変わって描き直す時か。
    void UpdateGradient() {
        if (!grad_) return;
        Layer* l = pic_ ? pic_->Find(grad_->layer) : nullptr;
        if (!l || !l->pixels || l->pixels->Width() != grad_->base.Width() || l->pixels->Height() != grad_->base.Height()) {
            grad_.reset();
            MarkAll();
            return;
        }
        if (drag_ == Drag::None && (tools_.tool != Tool::Gradient || pic_->current != grad_->layer)) {
            CommitGradient();
            return;
        }
        bool again = false;
        if (HistoryCounts() != grad_->history) {  // (Undo などでレイヤーの絵が変わった: 描く前を取り直す)
            grad_->base = *l->pixels;
            grad_->history = HistoryCounts();
            again = true;
        }
        const paint::Gradient now = GradientNow();
        const float opacity = std::clamp(tools_.gradient.opacity, 1, 100) / 100.f;
        auto sameStops = [](const std::vector<paint::GradientStop>& a, const std::vector<paint::GradientStop>& b) {
            if (a.size() != b.size()) return false;
            for (size_t i = 0; i < a.size(); ++i) {
                if (a[i].pos != b[i].pos || a[i].r != b[i].r || a[i].g != b[i].g || a[i].b != b[i].b || a[i].a != b[i].a) return false;
            }
            return true;
        };
        if (now.shape != grad_->g.shape || !sameStops(now.stops, grad_->g.stops) || opacity != grad_->opacity || l->info.lockAlpha != grad_->lockAlpha) {
            grad_->g.shape = now.shape;
            grad_->g.stops = now.stops;
            grad_->opacity = opacity;
            grad_->lockAlpha = l->info.lockAlpha;
            again = true;
        }
        if (again) RenderGradient();
    }

    void CommitGradient() {
        if (!grad_) return;
        Layer* l = pic_ ? pic_->Find(grad_->layer) : nullptr;
        if (l && l->pixels && l->pixels->Width() == grad_->preview.Width() && l->pixels->Height() == grad_->preview.Height()) {
            auto before = paint::SnapshotTiles(*l->pixels, l->pixels->Bounds());
            l->pixels->Bytes() = grad_->preview.Bytes();
            PushPixels(l->id, paint::FinishTiles(*l->pixels, std::move(before)), "グラデーション");
        }
        grad_.reset();
        if (drag_ == Drag::Gradient) drag_ = Drag::None;
        MarkAll();
    }

    void CancelGradient() {
        grad_.reset();
        if (drag_ == Drag::Gradient) drag_ = Drag::None;
        MarkAll();
    }

    void BeginPaint(ui::Context& c, Layer& layer, Pt p) {
        const auto& pen = c.In().pen;
        const bool eraser = tools_.tool == Tool::Eraser || (!pen.empty() && pen.back().eraser);  // (ペンの後ろの消しゴム)
        const Brush& b = CurrentBrush(Store().s, eraser);
        // 「透明」で描く: ペンの筆のまま消す (色を使わない 指先・ぼかす・色を混ぜる は、そのまま混ぜる)。
        const bool clear = !eraser && tools_.transparent && (b.kind == BrushKind::Paint || b.kind == BrushKind::LassoFill);
        const bool erase = eraser || clear;
        // 筆 (BrushStroke.h): 紐の長さは画面のピクセル。かすれの筋の並びは線ごとに変える。
        stroke_.Begin(b, painter_, layer.pixels.get(), PaintFor(layer, b.opacity, erase), 1.f / std::max(view_.zoom, 1e-3f), ++strokeSeed_,
                      ScatterImageFor(b));
        drag_ = Drag::Paint;
        dragLayer_ = layer.id;
        dragErase_ = erase;
        dragClear_ = clear;
        hasSample_ = false;
        speed_ = 0;
        holdAt_ = c.Time();
        // このフレームの、押してからの点を全部 (押す前の動きは入れない)。無ければ押した所。
        if (!AddDownSamples(pen)) AddPoint(p, 1.f, c.In().mouseX, c.In().mouseY);
        MarkDirty(painter_.TakeDirty());
    }

    // 点を 1 つ (sx, sy: 画面の位置。速さ = 前の点からの画面のピクセル。かすれに使う。少しならす)。
    void AddPoint(Pt p, float pressure, float sx, float sy) {
        if (hasSample_) speed_ = speed_ * 0.6f + std::hypot(sx - lastSample_.x, sy - lastSample_.y) * 0.4f;
        lastSample_ = {sx, sy};
        hasSample_ = true;
        stroke_.Add({p.x, p.y, pressure, 1.f, speed_});
    }

    // 押している間の点 (ui::PenSample::down) を足す。足したら true。
    bool AddDownSamples(const std::vector<ui::PenSample>& pen) {
        bool any = false;
        for (const ui::PenSample& s : pen) {
            if (!s.down) continue;
            // (筆圧のカーブはペンだけ: マウスはいつも 1)
            AddPoint(ToPicture(s.x, s.y), s.source == ui::PenSource::Pen ? paint::EvalCurve(Store().curve, s.pressure) : s.pressure, s.x, s.y);
            any = true;
        }
        return any;
    }

    void FinishPaint() {
        const bool lasso = stroke_.Lasso();
        stroke_.Finish();
        MarkDirty(painter_.TakeDirty());
        PushPixels(dragLayer_, painter_.End(), dragClear_ ? "透明で描く" : dragErase_ ? (lasso ? "囲んで消す" : "消しゴムで消す") : (lasso ? "囲んで塗る" : "ペンで描く"));
        drag_ = Drag::None;
    }

    void FillAt(Layer& layer, Pt p) {
        const int x = static_cast<int>(std::floor(p.x)), y = static_cast<int>(std::floor(p.y));
        if (x < 0 || y < 0 || x >= pic_->width || y >= pic_->height) return;
        const FillSettings& fs = tools_.fill;
        paint::Raster flat;
        const paint::Raster* ref = layer.pixels.get();
        if (fs.tone) {
            flat = FlattenWithoutTones();  // (トーンで塗る: いつも見えている線で囲みを探す)
            ref = &flat;
        } else if (fs.reference == FillReference::Visible) {
            flat = Flatten(*pic_);
            ref = &flat;
        }
        paint::IRect bounds;
        const std::vector<uint8_t> mask = paint::FloodMask(*ref, x, y, fs.tolerance, fs.expand, &bounds);
        if (bounds.Empty()) return;
        if (fs.tone && layer.info.tone.kind == ToneKind::None && !tools_.transparent) {
            InsertToneLayer(MakeToneLayer(fs.toneKind, fs.toneDensity), &mask, bounds, fs.opacity, "トーンで塗る");
            return;
        }
        paint::MaskedPaint::Paint paint = PaintFor(layer, fs.opacity, tools_.transparent);
        if (fs.tone) paint.color = {0, 0, 0, 255};  // (トーンのレイヤーには黒で塗る = 欄の濃さの網点)
        painter_.Begin(layer.pixels.get(), paint);
        painter_.CoverMask(mask, bounds);
        MarkDirty(painter_.TakeDirty());
        PushPixels(layer.id, painter_.End(), fs.tone ? "トーンで塗る" : "塗りつぶし");
    }

    void BeginShape(Layer& layer, Pt p, Drag kind, bool shift) {
        const int opacity = kind == Drag::Line ? tools_.line.opacity : tools_.shape.opacity;
        painter_.Begin(layer.pixels.get(), PaintFor(layer, opacity, tools_.transparent));
        drag_ = kind;
        dragLayer_ = layer.id;
        dragStart_ = dragEnd_ = p;
        RenderShape(shift);
    }

    void StampOutline(float width, const std::vector<paint::StrokePoint>& points, bool closed) {
        paint::StrokeShape s;
        s.size = width;
        s.pressureSize = false;
        const paint::RoundTip tip(1.f);
        for (const paint::Dab& d : paint::PolylineDabs(s, points, closed)) tip.Stamp(painter_, d);
    }

    // 図形・直線を、描く前の絵に描き直す (ドラッグの間ずっと)。Shift: 正方形・円 / 45 度ごと。
    void RenderShape(bool shift) {
        painter_.Reset();
        float x0 = dragStart_.x, y0 = dragStart_.y, x1 = dragEnd_.x, y1 = dragEnd_.y;
        if (drag_ == Drag::Line) {
            if (shift) paint::SnapTo45(x0, y0, x1, y1);
            const float wdt = tools_.line.width;
            StampOutline(wdt, {{SnapToPixel(x0, wdt), SnapToPixel(y0, wdt), 1.f}, {SnapToPixel(x1, wdt), SnapToPixel(y1, wdt), 1.f}}, false);
        } else {
            // 正の形は縦横比を保つ。長方形・楕円・三角形は Shift で正の形 (docs/PAINT.md 4 章)。
            const ShapeSettings& st = tools_.shape;
            const ShapeKind k = st.kind;
            float aspect = 0;
            switch (k) {
                case ShapeKind::Square:
                case ShapeKind::Circle: aspect = 1.f; break;
                case ShapeKind::RegularTriangle: aspect = paint::kRegularTriangleAspect; break;
                case ShapeKind::Pentagon: aspect = paint::kPentagonAspect; break;
                case ShapeKind::Rect:
                case ShapeKind::Ellipse: aspect = shift ? 1.f : 0.f; break;
                case ShapeKind::Triangle: aspect = shift ? paint::kRegularTriangleAspect : 0.f; break;
            }
            if (aspect > 0) paint::FitAspect(x0, y0, x1, y1, aspect);
            const bool round = k == ShapeKind::Circle || k == ShapeKind::Ellipse;
            auto outline = [&] {
                if (k == ShapeKind::Square || k == ShapeKind::Rect) return paint::RectOutline(x0, y0, x1, y1);
                if (k == ShapeKind::Pentagon) return paint::PentagonOutline(x0, y0, x1, y1);
                return paint::TriangleOutline(x0, y0, x1, y1);
            };
            if (st.fill) {
                x0 = std::round(x0), y0 = std::round(y0), x1 = std::round(x1), y1 = std::round(y1);
                if (round) {
                    painter_.FillEllipse((x0 + x1) * 0.5f, (y0 + y1) * 0.5f, std::abs(x1 - x0) * 0.5f, std::abs(y1 - y0) * 0.5f);
                } else if (k == ShapeKind::Square || k == ShapeKind::Rect) {
                    painter_.FillRect(x0, y0, x1, y1);
                } else {
                    std::vector<float> xy;
                    for (const paint::StrokePoint& q : outline()) xy.insert(xy.end(), {q.x, q.y});
                    painter_.FillPolygon(xy);
                }
            } else {
                const float wdt = st.width;
                x0 = SnapToPixel(x0, wdt), y0 = SnapToPixel(y0, wdt), x1 = SnapToPixel(x1, wdt), y1 = SnapToPixel(y1, wdt);
                if (round) {
                    StampOutline(wdt, paint::EllipseOutline((x0 + x1) * 0.5f, (y0 + y1) * 0.5f, std::abs(x1 - x0) * 0.5f, std::abs(y1 - y0) * 0.5f),
                                 true);
                } else {
                    StampOutline(wdt, outline(), true);
                }
            }
        }
        MarkDirty(painter_.TakeDirty());
    }

    void CancelDrag() {
        if (grad_) CancelGradient();
        if (xf_) CancelTransform(false);
        lasso_.clear();
        stroke_ = BrushStroke{};
        if (painter_.Active()) {
            painter_.Cancel();
            MarkDirty(painter_.TakeDirty());
        }
        drag_ = Drag::None;
    }

    // 押している間 (2 フレーム目から。最初のフレームはキャンバスが始める): 点を足し、離したら Undo の 1 件に。
    void ContinueDrag(ui::Context& c) {
        if (drag_ == Drag::None) return;
        const ui::Input& in = c.In();
        if (!pic_ || (drag_ != Drag::Pan && !pic_->Find(dragLayer_))) {
            CancelDrag();
            return;
        }
        c.RequestRedraw();
        switch (drag_) {
            case Drag::Pan:
                view_.panX += in.mouseDX;
                view_.panY += in.mouseDY;
                if (!in.down[dragButton_]) drag_ = Drag::None;
                break;
            case Drag::Paint: {
                AddDownSamples(in.pen);
                // 止めていても濃くなる筆 (エアブラシ・スプレー): 経った時間の分だけ押す。
                const double now = c.Time();
                stroke_.Hold(static_cast<float>(now - holdAt_));
                holdAt_ = now;
                MarkDirty(painter_.TakeDirty());
                if (c.KeyPressed(ui::Key::Escape)) {
                    CancelDrag();
                } else if (!in.down[0]) {
                    FinishPaint();
                }
                break;
            }
            case Drag::Gradient: {
                if (!grad_) {
                    drag_ = Drag::None;
                    break;
                }
                const Pt q = ToPicture(in.mouseX, in.mouseY);
                float& hx = gradHandle_ == 0 ? grad_->g.x0 : grad_->g.x1;
                float& hy = gradHandle_ == 0 ? grad_->g.y0 : grad_->g.y1;
                float nx = q.x, ny = q.y;
                if (in.shift) paint::SnapTo45(gradHandle_ == 0 ? grad_->g.x1 : grad_->g.x0, gradHandle_ == 0 ? grad_->g.y1 : grad_->g.y0, nx, ny);
                if (nx != hx || ny != hy) {
                    hx = nx, hy = ny;
                    RenderGradient();
                }
                if (c.KeyPressed(ui::Key::Escape)) {
                    CancelGradient();
                } else if (!in.down[0]) {
                    drag_ = Drag::None;  // (確定はまだ: つまみで直せる)
                }
                break;
            }
            case Drag::Transform: {
                if (!xf_) {
                    drag_ = Drag::None;
                    break;
                }
                const Pt q = ToPicture(in.mouseX, in.mouseY);
                const paint::TransformBox next = paint::DragBox(xfStart_, xfPart_, xfFrom_, {q.x, q.y}, in.shift);
                const paint::TransformBox& cur = xf_->box;
                if (next.cx != cur.cx || next.cy != cur.cy || next.sx != cur.sx || next.sy != cur.sy || next.angle != cur.angle) {
                    xf_->box = next;
                    RenderTransform();
                }
                if (c.KeyPressed(ui::Key::Escape)) {
                    CancelTransform(true);
                } else if (!in.down[0]) {
                    drag_ = Drag::None;  // (確定はまだ: Enter で)
                }
                break;
            }
            case Drag::Select: {
                dragEnd_ = ToPicture(in.mouseX, in.mouseY);
                if (lasso_.size() >= 2) {
                    const Pt last = ToScreen(lasso_[lasso_.size() - 2], lasso_.back());
                    if (std::hypot(in.mouseX - last.x, in.mouseY - last.y) >= 2.f) lasso_.insert(lasso_.end(), {dragEnd_.x, dragEnd_.y});
                }
                if (c.KeyPressed(ui::Key::Escape)) {
                    drag_ = Drag::None;
                    lasso_.clear();
                } else if (!in.down[0]) {
                    FinishSelect(in.shift);
                }
                c.RequestRedraw();
                break;
            }
            case Drag::Shape:
            case Drag::Line: {
                dragEnd_ = ToPicture(in.mouseX, in.mouseY);
                RenderShape(in.shift);
                if (c.KeyPressed(ui::Key::Escape)) {
                    CancelDrag();
                } else if (!in.down[0]) {
                    const bool line = drag_ == Drag::Line;
                    PushPixels(dragLayer_, painter_.End(), line ? "直線を引く" : "図形を描く");
                    drag_ = Drag::None;
                }
                break;
            }
            case Drag::None: break;
        }
    }

    void ResizeBrush(bool bigger) {
        float* size = nullptr;
        switch (tools_.tool) {
            case Tool::Pen:
            case Tool::Eraser: {
                float& s = CurrentBrush(Store().s, tools_.tool == Tool::Eraser).size;
                s = NextBrushSize(s, bigger, 500.f);
                PrefsChanged();  // (筆はこの PC の設定)
                return;
            }
            case Tool::Shape: size = &tools_.shape.width; break;
            case Tool::Line: size = &tools_.line.width; break;
            default: return;
        }
        *size = NextBrushSize(*size, bigger, 200.f);
    }

    void HandleKeys(ui::Context& c) {
        if (c.Focused() != 0 || drag_ != Drag::None) return;
        const ui::Input& in = c.In();
        if (canvasKeys_ && pic_ && !in.alt) {  // 範囲選択 (最後に押したのがキャンバスのとき: 階層の Ctrl+A・Delete と分ける)
            if (c.KeyPressed(ui::Key::A, true)) SelectAll();
            if (c.KeyPressed(ui::Key::D, true)) Deselect();
            if (c.KeyPressed(ui::Key::I, true, true)) InvertSelection();
            if (c.KeyPressed(ui::Key::Delete) || c.KeyPressed(ui::Key::Backspace)) ClearSelection();
        }
        if (pic_ && c.KeyPressed(ui::Key::T, true)) tools_.tool = Tool::Transform;
        if (in.ctrl || in.alt) return;
        if (grad_) {  // グラデーション: Enter で確定・Esc でやめる
            if (c.KeyPressed(ui::Key::Enter)) CommitGradient();
            if (c.KeyPressed(ui::Key::Escape)) CancelGradient();
        }
        if (xf_) {  // 変形: Enter で確定・Esc でやめる (どちらも前の道具に戻る)
            if (c.KeyPressed(ui::Key::Enter)) CommitTransform(true);
            if (c.KeyPressed(ui::Key::Escape)) CancelTransform(true);
        }
        static constexpr std::pair<ui::Key, Tool> kKeys[]{{ui::Key::B, Tool::Pen},   {ui::Key::E, Tool::Eraser}, {ui::Key::G, Tool::Fill},
                                                          {ui::Key::U, Tool::Shape}, {ui::Key::L, Tool::Line},   {ui::Key::D, Tool::Gradient},
                                                          {ui::Key::M, Tool::Select}, {ui::Key::H, Tool::Hand}};
        for (const auto& [key, tool] : kKeys) {
            if (c.KeyPressed(key)) tools_.tool = tool;
        }
        if (c.KeyPressed(ui::Key::X)) SwapColors();
        if (c.KeyPressed(ui::Key::C)) tools_.transparent = !tools_.transparent;
        if (c.KeyPressed(ui::Key::BracketLeft)) ResizeBrush(false);
        if (c.KeyPressed(ui::Key::BracketRight)) ResizeBrush(true);
    }

    // ---- パネル: キャンバス -------------------------------------------------------------------
    void DrawCanvas(ui::Context& c, const Rect& r) {
        constexpr float kBar = 34;
        const Rect area{r.x, r.y + kBar, r.w, std::max(0.f, r.h - kBar)};
        canvasArea_ = area;
        if (!pic_) {
            w::DrawCanvasBack(c, r);
            DrawEmpty(c, r);
            HandleAssetDrop(c, r);
            return;
        }
        DrawCanvasBar(c, {r.x, r.y, r.w, kBar});
        w::DrawCanvasBack(c, area);
        if (view_.fit) FitView();
        UploadComposite(c);
        c.PushClip(area);
        w::DrawCanvasPicture(c, PictureRect(), bitmap_.Get(), view_.zoom >= 2.f, view_.flipH, view_.flipV);
        if (c.MousePressed() || c.MousePressed(ui::Mouse::Right) || c.MousePressed(ui::Mouse::Middle)) canvasKeys_ = c.IsHovered(area);
        HandleCanvasInput(c, area);
        DrawSelection(c);
        DrawTransformFrame(c);
        DrawCursor(c, area);
        if (grad_) {
            const Pt s0 = ToScreen(grad_->g.x0, grad_->g.y0), s1 = ToScreen(grad_->g.x1, grad_->g.y1);
            const ui::Input& in = c.In();
            const int hot = drag_ == Drag::Gradient ? gradHandle_
                          : std::hypot(in.mouseX - s1.x, in.mouseY - s1.y) <= 10.f ? 1
                          : std::hypot(in.mouseX - s0.x, in.mouseY - s0.y) <= 10.f ? 0
                                                                                   : -1;
            w::DrawGradientHandles(c, s0.x, s0.y, s1.x, s1.y, hot);
        }
        DrawHint(c, area);
        c.PopClip();
        HandleAssetDrop(c, area);
    }

    // アセットのパネルから落とした絵 (.rmillust) に切り替える (.png は「新しい絵にする / 今の絵のレイヤーにする」を聞く)。
    // 落とせる間は、アセットをシーンに落とすときと同じ枠 (w::DropTarget) が出る。同じ絵・絵でないものは受け付けない
    // (枠が出ず、マウスの横の札も薄い文字のまま)。開くのはダブルクリックと同じ OpenAsset。
    // アセットのパネルから運んできた 1 つのファイル (それ以外: 空)。
    std::pair<fs::path, AssetRef> DroppedFile(const w::DragThing& t) const {
        if (t.kind != "asset" || t.values.size() != 1) return {};
        const AssetRef ref{t.values[0]};
        return {host_.AssetFile(ref), ref};
    }

    void HandleAssetDrop(ui::Context& c, const Rect& r) {
        const auto accepts = [&](const w::DragThing& t) {
            const auto [file, ref] = DroppedFile(t);
            return !file.empty() && DecideDrop(file, DropPlace::Canvas, pic_ && ref == ref_, pic_.has_value()) != OpenAction::Ignore;
        };
        const w::DragThing* dropped = w::DropTarget(c, r.Inset(3), accepts);
        if (!dropped) return;
        queued_ = [this, dropped = DroppedFile(*dropped)] { OpenAsset(dropped.first, dropped.second); };  // (描画の外で: 次の Tick)
        c.RequestRedraw();
    }

    void DrawCanvasBar(ui::Context& c, const Rect& bar) {
        auto& p = c.P();
        const float h = 26, y = bar.y + (bar.h - h) * 0.5f;
        float x = bar.x + 8;
        // 元に戻す / やり直し (ゲームの ▶ ■ と同じ部品。押せないときは灰色)。Ctrl+Z / Ctrl+Y と同じ処理を通す。
        const UndoHistory& history = host_.History();
        if (w::IconToggle(c, "illust.undo", {x, y, 30, h}, w::Icon::Undo, false, history.CanUndo() && drag_ == Drag::None, Tr(L"元に戻す (Ctrl+Z)"))) {
            host_.UndoRedo(false);
        }
        x += 34;
        if (w::IconToggle(c, "illust.redo", {x, y, 30, h}, w::Icon::Redo, false, history.CanRedo() && drag_ == Drag::None, Tr(L"やり直し (Ctrl+Y)"))) {
            host_.UndoRedo(true);
        }
        x += 30 + 12;
        p.Text({x, y, 56, h}, std::format(L"{}%", std::lround(view_.zoom * 100)), {theme::FontSize, false, ui::HAlign::Left, ui::VAlign::Center, false, true, theme::TextDim});
        x += 56;
        auto button = [&](std::string_view id, std::wstring label, bool on) {
            const float bw = w::ButtonWidth(c, label);
            const bool hit = w::Button(c, id, {x, y, bw, h}, label, on ? w::ButtonKind::Primary : w::ButtonKind::Secondary);
            x += bw + 6;
            return hit;
        };
        if (button("illust.fit", Tr(L"画面に合わせる"), false)) view_.fit = true;
        if (button("illust.100", L"100%", false)) {
            ZoomAt(canvasArea_.x + canvasArea_.w * 0.5f, canvasArea_.y + canvasArea_.h * 0.5f, 1.f / view_.zoom);
        }
        if (button("illust.flipH", Tr(L"表示を左右反転"), view_.flipH)) view_.flipH = !view_.flipH;
        if (button("illust.flipV", Tr(L"表示を上下反転"), view_.flipV)) view_.flipV = !view_.flipV;
        const std::wstring name = std::format(L"{}{}   {} x {}", Utf8ToWide(PictureName()), fileDirty_ ? L" ●" : L"", pic_->width, pic_->height);
        p.Text({x + 8, y, std::max(0.f, bar.Right() - x - 16), h}, name,
               {theme::FontSize, false, ui::HAlign::Right, ui::VAlign::Center, false, true, theme::TextDim});
    }

    void DrawEmpty(ui::Context& c, const Rect& r) {
        auto& p = c.P();
        const float cy = r.y + r.h * 0.42f;
        p.Text({r.x + 20, cy - 52, r.w - 40, 24}, Tr(L"絵が開かれていません"),
               {theme::FontSize + 2, true, ui::HAlign::Center, ui::VAlign::Center, false, true, theme::Text});
        p.Text({r.x + 20, cy - 26, r.w - 40, 40}, Tr(L"新しい絵を作るか、絵のファイルを開きます (アセットの .rmillust・.png をダブルクリックするか、ここに落としても開けます)。"),
               {theme::FontSize, false, ui::HAlign::Center, ui::VAlign::Top, true, false, theme::TextDim});
        const std::wstring create = Tr(L"新規作成…"), open = Tr(L"ファイルから開く…");
        const float bw = std::max({w::ButtonWidth(c, create), w::ButtonWidth(c, open), 140.f});
        constexpr float kGap = 12, kH = 32;
        const float x0 = r.x + (r.w - (2 * bw + kGap)) * 0.5f;
        if (w::Button(c, "illust.new", {x0, cy + 22, bw, kH}, create, w::ButtonKind::Primary)) AskNewPicture();
        if (w::Button(c, "illust.open", {x0 + bw + kGap, cy + 22, bw, kH}, open)) PickOpen();
    }

    // ---- 新規作成のポップアップ -------------------------------------------------------------------
    static std::wstring ProblemText(const FormCheck& chk) {
        switch (chk.problem) {
            case FormProblem::None: return {};
            case FormProblem::NameEmpty: return Tr(L"名前を入れてください。");
            case FormProblem::NameBadChar: return Tr(L"名前に、ファイル名に使えない記号があります (/ : * ? < > | など。最後の「.」も)。");
            case FormProblem::HeightNotNumber: return Tr(L"縦に数を入れてください。");
            case FormProblem::WidthNotNumber: return Tr(L"横に数を入れてください。");
            case FormProblem::HeightTooSmall: return Tr(L"縦は 1 px 以上にしてください。");
            case FormProblem::WidthTooSmall: return Tr(L"横は 1 px 以上にしてください。");
            case FormProblem::HeightTooLarge: return TrF(L"縦は {} px までです。", paint::Raster::kMaxSide);
            case FormProblem::WidthTooLarge: return TrF(L"横は {} px までです。", paint::Raster::kMaxSide);
        }
        return {};
    }

    void DrawNewDialog(ui::Context& c) {
        if (!newDialog_) return;
        const bool was = c.InputEnabled();
        c.SetInputEnabled(true);
        auto& p = c.P();
        NewDialog& d = *newDialog_;
        NewPictureForm& f = d.form;
        constexpr float kField = 32, kRowGap = 8;
        const auto presets = SizePresets();
        const float height = 20 + 4 + kField + 14 + 2 * kField + kRowGap + 16 + 20 + 4 + kField + 14 + 40 + 12 + 36 + 56;
        const Rect cr = w::BeginModal(c, 580, height, Tr(L"新しい絵"));
        const ui::TextStyle label{12, true, ui::HAlign::Left, ui::VAlign::Center, false, true, theme::TextDim};
        const ui::TextStyle unit{theme::FontSize, false, ui::HAlign::Left, ui::VAlign::Center, false, true, theme::TextDim};
        float y = cr.y;

        // 名前 (ファイル名)
        p.Text({cr.x, y, cr.w, 20}, Tr(L"名前"), label);
        y += 24;
        if (d.focusName) {
            c.FocusText(c.MakeId("illust.new.name"), Utf8ToWide(f.name), true);
            d.focusName = false;
        }
        w::TextField(c, "illust.new.name", {cr.x, y, cr.w, kField}, f.name, Tr(L"絵の名前"));
        y += kField + 14;

        // 縦・横 (上が縦、下が横)
        constexpr float kLabelW = 36, kFieldW = 150;
        p.Text({cr.x, y, kLabelW, kField}, Tr(L"縦"), label);
        w::TextField(c, "illust.new.h", {cr.x + kLabelW, y, kFieldW, kField}, f.height, {}, true, true);
        p.Text({cr.x + kLabelW + kFieldW + 8, y, 30, kField}, L"px", unit);
        const float y2 = y + kField + kRowGap;
        p.Text({cr.x, y2, kLabelW, kField}, Tr(L"横"), label);
        w::TextField(c, "illust.new.w", {cr.x + kLabelW, y2, kFieldW, kField}, f.width, {}, true, true);
        p.Text({cr.x + kLabelW + kFieldW + 8, y2, 30, kField}, L"px", unit);
        const std::wstring swap = Tr(L"縦と横を入れ替える");
        const float sx = cr.x + kLabelW + kFieldW + 52;
        if (w::Button(c, "illust.new.swap", {sx, y + (kField + kRowGap) * 0.5f, std::min(w::ButtonWidth(c, swap), cr.Right() - sx), kField}, swap)) {
            c.ClearFocus();  // (打ちかけの欄の文字ごと入れ替える)
            f.Swap();
        }
        y = y2 + kField + 16;

        // 大きさのテンプレート: 「▼」を押すと一覧 (FIX_LIST 4)。選ぶと縦横の欄に入り、そのあとも欄は直せる。
        // 顔には、今の欄と同じ大きさのテンプレートの名前 (無ければ「選ぶ…」)。
        p.Text({cr.x, y, cr.w, 20}, Tr(L"大きさのテンプレート"), label);
        y += 24;
        const int matching = f.MatchingPreset();
        const std::wstring face = matching >= 0 ? TrF(L"{} (横 {} x 縦 {})", Tr(presets[static_cast<size_t>(matching)].name),
                                                      presets[static_cast<size_t>(matching)].width, presets[static_cast<size_t>(matching)].height)
                                                : Tr(L"選ぶ…");
        const Rect combo{cr.x, y, std::min(360.f, cr.w), kField};
        if (w::ComboBox(c, "illust.new.preset", combo, face).clicked) {
            c.ClearFocus();
            d.presetMenu.OpenAt(combo.x, combo.Bottom() + 2);
        }
        const bool menuWasOpen = d.presetMenu.open;  // (一覧を Esc で閉じたフレームに、窓まで閉じない)
        if (d.presetMenu.open) {
            std::vector<w::MenuItem> items;
            for (const SizePreset& sp : presets) {
                w::MenuItem m;
                m.label = Tr(sp.name);
                m.shortcut = TrF(L"横 {} x 縦 {}", sp.width, sp.height);
                m.checked = f.Matches(sp);
                items.push_back(std::move(m));
            }
            if (const int chosen = w::MenuPopup(c, d.presetMenu, items, combo.w); chosen >= 0 && static_cast<size_t>(chosen) < presets.size()) {
                f.Apply(presets[static_cast<size_t>(chosen)]);
                c.RequestRedraw();
            }
        }
        y += kField + 14;

        // 作れるか・どこに作るか
        const FormCheck chk = CheckForm(f);
        std::wstring note;
        ui::TextStyle noteStyle{12, false, ui::HAlign::Left, ui::VAlign::Top, true, false, theme::TextDim};
        fs::path target;
        if (!chk.Ok()) {
            note = ProblemText(chk);
            noteStyle.color = theme::Warn;
        } else {
            target = UniqueFile(IllustrationsDir(), chk.name, kIllustExtension);
            const std::string stem = PathToUtf8(target.stem());
            const uint64_t mb = (LayerBytes(chk.width, chk.height) + (1u << 20) - 1) >> 20;
            note = TrF(L"Assets/Illustrations/{}.rmillust に作ります (白い用紙の上に透明なレイヤー)。レイヤー 1 枚で {} MB。", Utf8ToWide(stem), mb);
            if (stem != chk.name) note += L" " + TrF(L"同じ名前の絵があるので「{}」にします。", Utf8ToWide(stem));
            if (mb >= 64) {
                note += L" " + Tr(L"大きな絵です。レイヤーを足すほどメモリを使い、描くのが重くなることがあります。");
                noteStyle.color = theme::Warn;
            }
        }
        p.Text({cr.x, y, cr.w, 40}, note, noteStyle);

        // 戻る (左)・作成 (右)
        const Rect create{cr.Right() - 120, cr.Bottom() - 36, 120, 36};
        const Rect back{cr.x, create.y, 110, 36};
        if (w::Button(c, "illust.new.back", back, Tr(L"戻る")) || (!menuWasOpen && c.KeyPressed(ui::Key::Escape))) {
            c.ClearFocus();
            newDialog_.reset();
            c.RequestRedraw();
        } else if ((w::Button(c, "illust.new.create", create, Tr(L"作成"), w::ButtonKind::Primary, chk.Ok()) || (chk.Ok() && c.KeyPressed(ui::Key::Enter)))) {
            c.ClearFocus();
            Store().s.lastNewSize = {chk.width, chk.height};  // (次の新しい絵の欄に。「戻る」では覚えない)
            PrefsChanged();
            newDialog_.reset();
            queued_ = [this, pw = chk.width, ph = chk.height, target] {
                CreateAndOpen(NewPicture(pw, ph, TrU8("用紙"), TrU8("レイヤー 1")), target);
            };
            c.RequestRedraw();
        }
        c.SetInputEnabled(was);
    }

    void HandleCanvasInput(ui::Context& c, const Rect& area) {
        const ui::Input& in = c.In();
        const bool hovered = c.IsHovered(area);
        if (hovered && in.wheel != 0 && drag_ == Drag::None) {
            ZoomAt(in.mouseX, in.mouseY, std::pow(1.25f, in.wheel));
            c.RequestRedraw();
        }
        if (!hovered || drag_ != Drag::None || colorPopup_.open || brushMenu_.open || gradSetMenu_.open) return;  // (小窓やメニューを閉じるクリックでは描かない)
        // キャンバスを押した: 文字の欄からキーを離す (# の欄・道具の設定の数のあと、Ctrl+Z が絵の Undo に届くように。
        // 欄は、離れたときに打った値を入れる)
        if (c.MousePressed(ui::Mouse::Left) || c.MousePressed(ui::Mouse::Middle)) c.ClearFocus();
        const bool space = c.Focused() == 0 && c.KeyDown(ui::Key::Space);
        if (c.MousePressed(ui::Mouse::Middle) || (c.MousePressed(ui::Mouse::Left) && (tools_.tool == Tool::Hand || space))) {
            drag_ = Drag::Pan;
            dragButton_ = c.MousePressed(ui::Mouse::Middle) ? 2 : 0;
            return;
        }
        if (!c.MousePressed(ui::Mouse::Left)) return;
        const Pt p = ToPicture(in.mouseX, in.mouseY);
        if (in.alt) {
            PickColor(p);
        } else {
            StartTool(c, p);
        }
        c.RequestRedraw();
    }

    void DrawCursor(ui::Context& c, const Rect& area) {
        const ui::Input& in = c.In();
        if (w::DraggedThing()) return;  // (アセット・レイヤーを運んでいる間は筆の丸を出さない)
        if (!c.IsHovered(area) || drag_ == Drag::Pan || (drag_ == Drag::None && (in.alt || c.KeyDown(ui::Key::Space)))) return;
        float radius = 0;
        switch (tools_.tool) {
            case Tool::Pen:
            case Tool::Eraser: {
                const Brush& b = CurrentBrush(Store().s, tools_.tool == Tool::Eraser);
                radius = b.kind == BrushKind::LassoFill ? 1.f : b.size * 0.5f * view_.zoom;
                break;
            }
            case Tool::Fill:
            case Tool::Shape:
            case Tool::Line:
            case Tool::Gradient:
            case Tool::Select: radius = 1; break;
            case Tool::Transform:
            case Tool::Hand: return;
        }
        if (const paint::StringFilter* string = stroke_.String(); drag_ == Drag::Paint && string && string->Started()) {
            // 紐で引く: 筆の位置に筆の丸、ペンまで紐。
            const Pt b = ToScreen(string->Brush().x, string->Brush().y);
            w::DrawStringGuide(c, b.x, b.y, in.mouseX, in.mouseY);
            w::DrawBrushCursor(c, b.x, b.y, radius);
            return;
        }
        w::DrawBrushCursor(c, in.mouseX, in.mouseY, radius);
        c.SetCursor(ui::Cursor::None);
    }

    void DrawHint(ui::Context& c, const Rect& area) {
        if (hint_.empty()) return;
        if (hintUntil_ < 0) hintUntil_ = c.Time() + 3.0;
        if (c.Time() >= hintUntil_) {
            hint_.clear();
            return;
        }
        w::PlateText(c, {area.x + 12, area.Bottom() - 36, area.w - 24, 26}, hint_,
                     {theme::FontSize, false, ui::HAlign::Center, ui::VAlign::Center, false, true, theme::Text});
        c.RequestFrameAfter(hintUntil_ - c.Time());
    }

    // ---- パネル: 道具 -------------------------------------------------------------------------
    void DrawTools(ui::Context& c, const Rect& r) {
        struct Item {
            Tool tool;
            w::Icon icon;
            const wchar_t* tip;
        };
        static constexpr Item kItems[]{
            {Tool::Pen, w::Icon::Brush, TrKey(L"ペン (B)")},       {Tool::Eraser, w::Icon::Eraser, TrKey(L"消しゴム (E)")},
            {Tool::Fill, w::Icon::Fill, TrKey(L"塗りつぶし (G)")}, {Tool::Shape, w::Icon::Shapes, TrKey(L"図形 (U)")},
            {Tool::Line, w::Icon::Line, TrKey(L"直線 (L)")},       {Tool::Gradient, w::Icon::Gradient, TrKey(L"グラデーション (D)")},
            {Tool::Select, w::Icon::SelectRect, TrKey(L"範囲選択 (M)")}, {Tool::Transform, w::Icon::Transform, TrKey(L"変形 (Ctrl+T)")},
            {Tool::Hand, w::Icon::Hand, TrKey(L"手のひら (H)")},
        };
        constexpr float kSq = 34, kGap = 4, kPad = 8;
        const int cols = std::max(1, static_cast<int>((r.w - 2 * kPad + kGap) / (kSq + kGap)));
        int i = 0;
        float bottom = r.y + kPad;
        for (const Item& it : kItems) {
            const Rect sq{r.x + kPad + (i % cols) * (kSq + kGap), r.y + kPad + static_cast<float>(i / cols) * (kSq + kGap), kSq, kSq};
            if (w::ToolSquare(c, std::format("illust.tool.{}", i), sq, it.icon, tools_.tool == it.tool, Tr(it.tip)).clicked) tools_.tool = it.tool;
            bottom = sq.Bottom();
            ++i;
        }
        // 色: 描く色・入れ替え・もう 1 つの色・透明 (狭ければ折り返す)。色を押すと選ぶ小窓が開く。使っている色にアクセントの縁。
        const float left = r.x + kPad;
        float x = left, y = bottom + 12;
        auto place = [&](float gap) {
            if (x > left && x + gap + kSq > r.Right() - kPad) {
                x = left;
                y += kSq + kGap;
            } else if (x > left) {
                x += gap;
            }
            const Rect at{x, y, kSq, kSq};
            x += kSq;
            return at;
        };
        auto openPicker = [&](const Rect& at, bool sub) {
            colorPopup_.OpenAt(at.x, at.Bottom() + 4);
            colorPopupSub_ = sub;
        };
        const Rect mainAt = place(0), swapAt = place(kGap), subAt = place(kGap), clearAt = place(kGap * 3);
        if (w::SwatchButton(c, "illust.color.main", mainAt, tools_.color, !tools_.transparent, Tr(L"描く色")).clicked) {
            if (!tools_.transparent) openPicker(mainAt, false);
            tools_.transparent = false;  // (透明で描いていたら、まず色に戻る)
        }
        if (w::ToolSquare(c, "illust.color.swap", swapAt, w::Icon::Swap, false, Tr(L"色を入れ替える (X)")).clicked) SwapColors();
        if (w::SwatchButton(c, "illust.color.sub", subAt, tools_.subColor, false, Tr(L"もう 1 つの色")).clicked) openPicker(subAt, true);
        if (w::SwatchButton(c, "illust.color.clear", clearAt, Color{0, 0, 0, 0}, tools_.transparent, Tr(L"透明 (C)")).clicked) {
            tools_.transparent = !tools_.transparent;
        }
        if (colorPopup_.open) c.AddOverlay([this, &c] { DrawColorPopup(c); });
    }

    // 図形の形を選ぶ絵のボタン (7 つ。形は 0..1 の線: core/paint の外形と同じ式)。幅に入らなければ折り返す。
    static constexpr float kShapeSq = 34, kShapeGap = 4;
    static int ShapeKindCols(float width) { return std::max(1, static_cast<int>((width - 8 + kShapeGap) / (kShapeSq + kShapeGap))); }
    static float ShapeKindsHeight(float width) {
        const int rows = (7 + ShapeKindCols(width) - 1) / ShapeKindCols(width);
        return 8 + static_cast<float>(rows) * (kShapeSq + kShapeGap);
    }
    void DrawShapeKinds(ui::Context& c, const Rect& row) {
        struct Kind {
            ShapeKind kind;
            const wchar_t* tip;
        };
        static constexpr Kind kKinds[]{
            {ShapeKind::Square, TrKey(L"正方形")},
            {ShapeKind::Rect, TrKey(L"長方形 (Shift で正方形)")},
            {ShapeKind::Circle, TrKey(L"正円")},
            {ShapeKind::Ellipse, TrKey(L"楕円 (Shift で正円)")},
            {ShapeKind::RegularTriangle, TrKey(L"正三角形 (頂点が上)")},
            {ShapeKind::Triangle, TrKey(L"三角形 (ドラッグした箱の中の二等辺。頂点が上。Shift で正三角形)")},
            {ShapeKind::Pentagon, TrKey(L"正五角形 (頂点が上)")},
        };
        auto unit = [](const std::vector<paint::StrokePoint>& pts) {
            std::vector<Vec2> out;
            for (const paint::StrokePoint& q : pts) out.push_back({q.x, q.y});
            return out;
        };
        const int cols = ShapeKindCols(row.w);
        for (size_t i = 0; i < std::size(kKinds); ++i) {
            std::vector<Vec2> o;
            switch (kKinds[i].kind) {
                case ShapeKind::Square: o = unit(paint::RectOutline(0.05f, 0.05f, 0.95f, 0.95f)); break;
                case ShapeKind::Rect: o = unit(paint::RectOutline(0.f, 0.2f, 1.f, 0.8f)); break;
                case ShapeKind::Circle: o = unit(paint::EllipseOutline(0.5f, 0.5f, 0.48f, 0.48f)); break;
                case ShapeKind::Ellipse: o = unit(paint::EllipseOutline(0.5f, 0.5f, 0.5f, 0.32f)); break;
                case ShapeKind::RegularTriangle: o = unit(paint::TriangleOutline(0.f, 0.07f, 1.f, 0.07f + 1.f / paint::kRegularTriangleAspect)); break;
                case ShapeKind::Triangle: o = unit(paint::TriangleOutline(0.18f, 0.f, 0.82f, 1.f)); break;
                case ShapeKind::Pentagon: o = unit(paint::PentagonOutline(0.f, 0.02f, 1.f, 0.02f + 1.f / paint::kPentagonAspect)); break;
            }
            const int col = static_cast<int>(i) % cols, line = static_cast<int>(i) / cols;
            const Rect b{row.x + 4 + static_cast<float>(col) * (kShapeSq + kShapeGap), row.y + 4 + static_cast<float>(line) * (kShapeSq + kShapeGap), kShapeSq, kShapeSq};
            if (w::OutlineToggle(c, std::format("illust.shape.{}", i), b, o, tools_.shape.kind == kKinds[i].kind, Tr(kKinds[i].tip))) {
                tools_.shape.kind = kKinds[i].kind;
            }
        }
    }

    // グラデーションの見本の帯と、保存したセットを選ぶ一覧・セットを作る / 直すボタン。
    void DrawGradientChoice(ui::Context& c, Rect r) {
        r = r.Inset(8, 4, 8, 6);
        GradientSettings& gs = tools_.gradient;
        auto& sets = Store().s.gradients;
        std::vector<w::GradientBarStop> bar;
        for (const paint::GradientStop& s : GradientNow().stops) bar.push_back({s.pos, Color{s.r, s.g, s.b, s.a}});
        w::GradientBar(c, ui::TakeTop(r, 22), bar);
        ui::TakeTop(r, 6);
        if (gs.colors == GradientColors::Set) {
            const Rect row = ui::TakeTop(r, 28);
            const bool has = gs.set >= 0 && static_cast<size_t>(gs.set) < sets.size();
            const std::wstring face = has ? Utf8ToWide(sets[static_cast<size_t>(gs.set)].name) : Tr(L"(セットがありません)");
            if (w::ComboBox(c, "illust.grad.set", row, face, !sets.empty()).clicked) gradSetMenu_.OpenAt(row.x, row.Bottom() + 2);
            if (gradSetMenu_.open) {
                std::vector<w::MenuItem> items;
                for (size_t i = 0; i < sets.size(); ++i) {
                    w::MenuItem m;
                    m.label = Utf8ToWide(sets[i].name);
                    m.checked = static_cast<int>(i) == gs.set;
                    items.push_back(std::move(m));
                }
                // (パネルの縁で切れないように、最後に重ねて描く)
                c.AddOverlay([this, &c, items = std::move(items), width = row.w] {
                    if (const int chosen = w::MenuPopup(c, gradSetMenu_, items, width); chosen >= 0) tools_.gradient.set = chosen;
                });
            }
            ui::TakeTop(r, 6);
        }
        const Rect buttons = ui::TakeTop(r, 28);
        const std::wstring make = Tr(L"今の 2 色からセットを作る"), edit = Tr(L"セットを直す…");
        float x = buttons.x;
        if (w::Button(c, "illust.grad.make", {x, buttons.y, w::ButtonWidth(c, make), buttons.h}, make)) {
            GradientSet s = GradientSetFromColors(GradientFrom(), tools_.subColor);
            s.name = TrU8("セット") + " " + std::to_string(sets.size() + 1);
            sets.push_back(std::move(s));
            gs.set = static_cast<int>(sets.size()) - 1;
            gs.colors = GradientColors::Set;
            PrefsChanged();
        }
        x += w::ButtonWidth(c, make) + 6;
        if (x + w::ButtonWidth(c, edit) <= buttons.Right()) {
            if (w::Button(c, "illust.grad.edit", {x, buttons.y, w::ButtonWidth(c, edit), buttons.h}, edit)) OpenPrefsWindow(1);
        }
    }

    // ---- パネル: 道具の設定 ---------------------------------------------------------------------
    // 欄は組に分け、見出しを押すとたたむ (たたんだ組は見え方として残す: foldedSettings_)。ペン先を選ぶのはタブ「ペン先」。
    struct SettingsGroups {
        std::vector<inspector::Block> blocks;
        std::vector<std::string> ids;  // blocks と同じ順 (たたんだ組を覚える名前)
        inspector::Block& Add(std::string id, std::wstring title, const reflect::TypeDesc& type, void* object, std::vector<std::string> fields = {}) {
            inspector::Block b;
            b.type = &type;
            b.object = object;
            b.title = std::move(title);
            b.fields = std::move(fields);
            blocks.push_back(std::move(b));
            ids.push_back(std::move(id));
            return blocks.back();
        }
        void Note(std::wstring text) {
            inspector::Block b;
            b.note = std::move(text);
            blocks.push_back(std::move(b));
            ids.emplace_back();
        }
    };

    void BrushGroups(SettingsGroups& g, Brush& b, bool eraser) {
        const bool line = b.kind != BrushKind::LassoFill, paints = b.kind == BrushKind::Paint;
        g.Add("basic", Tr(L"基本"), reflect::TypeOf<Brush>(), &b, {"name", "kind", "size", "opacity", "density", "buildUp"});
        if (line) g.Add("tip", Tr(L"筆先"), reflect::TypeOf<Brush>(), &b, {"tip", "angle", "roundness", "hardness", "dry", "spacing"});
        if (line) {
            // (筆圧のカーブはイラストの設定に: 全部の筆に共通)
            inspector::Block& p = g.Add("pressure", Tr(L"筆圧"), reflect::TypeOf<ToolPressure>(), &b.pressure);
            p.customHeight = [](ui::Context&, float) { return 34.f; };
            p.customDraw = [this](ui::Context& c, const Rect& r) {
                const std::wstring label = Tr(L"筆圧のカーブ…");
                if (w::Button(c, "illust.prefs", {r.x, r.y + 2, w::ButtonWidth(c, label), 28}, label)) OpenPrefsWindow(0);
            };
        }
        if (paints) g.Add("texture", Tr(L"質感"), reflect::TypeOf<BrushTexture>(), &b.texture);
        if (paints && !eraser) g.Add("mix", Tr(L"色の混ざり"), reflect::TypeOf<BrushMix>(), &b.mix);  // (消しゴムは混ぜない)
        if (paints) {
            inspector::Block& s = g.Add("scatter", Tr(L"散布"), reflect::TypeOf<BrushScatter>(), &b.scatter);
            if (b.scatter.shape == ScatterShape::Image) {
                // 散布の形が「画像」の筆: 形の画像を読む (と、今の画像の名前)。
                s.customHeight = [](ui::Context&, float) { return 34.f; };
                s.customDraw = [this, &b, eraser](ui::Context& c, const Rect& r) {
                    const std::wstring pick = Tr(L"形の画像を読む…");
                    const Rect pr{r.x, r.y + 2, w::ButtonWidth(c, pick), 28};
                    if (w::Button(c, "illust.brush.scatterImage", pr, pick)) {
                        host_.PickFile(Tr(L"散布の形の画像"), Tr(L"画像 (.png・.jpg・.bmp・.gif)"), L"*.png;*.jpg;*.jpeg;*.bmp;*.gif",
                                       host_.GetProject().AssetsDir(), [this, eraser](fs::path f) { LoadScatterImage(f, eraser); });
                    }
                    const std::wstring now = b.scatter.image.empty() ? Tr(L"(画像がありません)") : Utf8ToWide(b.scatter.imageName);
                    c.P().Text({pr.Right() + 8, r.y, std::max(0.f, r.Right() - pr.Right() - 8), 32}, now,
                               ui::TextStyle{theme::FontSize, false, ui::HAlign::Left, ui::VAlign::Center, false, true, theme::TextDim});
                };
            }
        }
        g.Add("correction", Tr(L"線の補正"), reflect::TypeOf<LineCorrection>(), &b.correction);
    }

    void DrawSettings(ui::Context& c, const Rect& r) {
        SettingsGroups g;
        const bool brush = tools_.tool == Tool::Pen || tools_.tool == Tool::Eraser;
        switch (tools_.tool) {
            case Tool::Pen:
            case Tool::Eraser: BrushGroups(g, CurrentBrush(Store().s, tools_.tool == Tool::Eraser), tools_.tool == Tool::Eraser); break;
            case Tool::Fill:
                g.Add("fill", Tr(L"塗りつぶし"), reflect::TypeOf<FillSettings>(), &tools_.fill, {"reference", "tolerance", "expand", "opacity"});
                g.Add("fillTone", Tr(L"トーン"), reflect::TypeOf<FillSettings>(), &tools_.fill, {"tone", "toneKind", "toneDensity"});
                break;
            case Tool::Shape: g.Add("shape", {}, reflect::TypeOf<ShapeSettings>(), &tools_.shape); break;
            case Tool::Line: g.Add("line", {}, reflect::TypeOf<LineSettings>(), &tools_.line); break;
            case Tool::Gradient: g.Add("gradient", {}, reflect::TypeOf<GradientSettings>(), &tools_.gradient); break;
            case Tool::Select: g.Add("select", {}, reflect::TypeOf<SelectSettings>(), &tools_.select); break;
            case Tool::Transform:
                g.Note(Tr(L"範囲の中身 (選んでいなければレイヤーの描いてある所) を動かします。枠の中をドラッグで動かす・角と辺のつまみで大きさ (Shift で縦横の比を保つ)・枠の外をドラッグで回す (Shift で 15 度ごと)。Enter で決定、Esc でやめる。"));
                break;
            case Tool::Hand: g.Note(Tr(L"ドラッグで表示を動かします。ホイールで拡大・縮小 (どの道具でも、中ボタンか Space を押しながらドラッグで動かせます)。")); break;
        }
        const size_t slot = static_cast<size_t>(tools_.tool);
        Rect area = r.Inset(4, 4, 4, 0);
        if (tools_.tool == Tool::Shape) DrawShapeKinds(c, ui::TakeTop(area, ShapeKindsHeight(area.w)));
        if (tools_.tool == Tool::Gradient) DrawGradientChoice(c, ui::TakeBottom(area, tools_.gradient.colors == GradientColors::Set ? 132.f : 74.f));
        inspector::State& state = settingsInspectors_[slot % settingsInspectors_.size()];
        for (size_t i = 0; i < g.blocks.size(); ++i) {
            if (foldedSettings_.contains(g.ids[i])) {
                state.folded.insert(g.blocks[i].title);
            } else {
                state.folded.erase(g.blocks[i].title);
            }
        }
        const auto edit = inspector::Draw(c, state, area, g.blocks);
        for (size_t i = 0; i < g.blocks.size(); ++i) {
            if (g.ids[i].empty() || g.blocks[i].title.empty()) continue;
            if (state.folded.contains(g.blocks[i].title)) {
                foldedSettings_.insert(g.ids[i]);
            } else {
                foldedSettings_.erase(g.ids[i]);
            }
        }
        if (edit && edit->block < g.blocks.size() && g.blocks[edit->block].type) {
            // (道具の設定は見た目の好み・筆はこの PC の設定: どちらも Undo に積まず、プロジェクトのデータにしない。
            // docs/PAINT.md 10 章)
            const inspector::Block& b = g.blocks[edit->block];
            const reflect::PathTarget pt = reflect::Resolve(*b.type, b.object, nullptr, edit->path);
            if (pt.field) reflect::LoadField(*pt.field, pt.owner, edit->after, nullptr, nullptr);
            if (brush) PrefsChanged();
            c.RequestRedraw();
        }
    }

    // ---- パネル: ペン先 -------------------------------------------------------------------------
    // 筆の一覧 (消しゴムの間は消しゴムの筆・ほかはペンの筆) と、下に「筆の操作…」。
    void DrawBrushes(ui::Context& c, const Rect& r) {
        const bool eraser = tools_.tool == Tool::Eraser;
        Rect area = r.Inset(4, 4, 4, 0);
        const Rect bar = ui::TakeBottom(area, 36);
        const std::wstring ops = Tr(L"筆の操作…");
        const Rect opsRect{bar.x + 4, bar.y + 4, w::ButtonWidth(c, ops), 28};
        if (w::Button(c, "illust.brush.ops", opsRect, ops)) {
            OpenBrushMenu(opsRect.x, opsRect.Bottom() + 2, eraser, eraser ? Store().s.eraserBrush : Store().s.penBrush);
        }
        DrawBrushList(c, area, eraser);
        if (brushMenu_.open) c.AddOverlay([this, &c] { DrawBrushMenu(c); });  // (パネルの縁で切れないように)
    }

    // 筆の一覧 (名前と線の見本)。押すと選ぶ (ほかの道具の間はペンに替わる)。
    void DrawBrushList(ui::Context& c, const Rect& view, bool eraser) {
        IllustSettings& st = Store().s;
        std::vector<Brush>& list = eraser ? st.eraserBrushes : st.penBrushes;
        int& chosen = eraser ? st.eraserBrush : st.penBrush;
        constexpr float kRow = 30;
        const float contentH = static_cast<float>(list.size()) * kRow;
        const char* id = eraser ? "illust.brushes.eraser" : "illust.brushes.pen";
        const float scroll = w::BeginScroll(c, id, view, contentH);
        c.PushClip(view);
        auto& p = c.P();
        const ui::TextStyle name{theme::FontSize, false, ui::HAlign::Left, ui::VAlign::Center, false, true, theme::Text};
        const float nameW = std::clamp(view.w * 0.42f, 60.f, 150.f);
        for (size_t i = 0; i < list.size(); ++i) {
            const Rect row{view.x, view.y + static_cast<float>(i) * kRow - scroll, view.w, kRow};
            if (row.Bottom() < view.y || row.y > view.Bottom()) continue;
            const auto press = w::Selectable(c, std::format("{}.{}", id, i), row, static_cast<int>(i) == chosen);
            if (press.clicked && !eraser) tools_.tool = Tool::Pen;
            if ((press.clicked || press.rightClicked) && chosen != static_cast<int>(i)) {
                chosen = static_cast<int>(i);
                PrefsChanged();
            }
            if (press.rightClicked) OpenBrushMenu(c.In().mouseX, c.In().mouseY, eraser, static_cast<int>(i));
            p.Text({row.x + 8, row.y, nameW - 8, kRow}, BrushTitle(list[i], eraser), name);
            const Rect look{row.x + nameW + 4, row.y + 3, std::max(10.f, row.w - nameW - 12), kRow - 6};
            w::DrawThumbnail(c, look, BrushThumb(c, list[i], look));
        }
        c.PopClip();
        w::EndScroll(c, id, view, contentH);
    }

    // ---- 筆の操作 (一覧の右クリック・「筆の操作…」): 複製・並べ替え・初期の値に戻す・消す・書き出す・読み込む ----
    // 筆はこの PC の設定なので Undo には積まない (消すときは聞く)。
    enum class BrushOp { Duplicate, Up, Down, Reset, Delete, Export, Import };
    void OpenBrushMenu(float x, float y, bool eraser, int index) {
        brushMenu_.OpenAt(x, y);
        brushMenuEraser_ = eraser;
        brushMenuIndex_ = index;
    }

    void DrawBrushMenu(ui::Context& c) {
        if (!brushMenu_.open) return;
        IllustSettings& st = Store().s;
        std::vector<Brush>& list = brushMenuEraser_ ? st.eraserBrushes : st.penBrushes;
        if (brushMenuIndex_ < 0 || static_cast<size_t>(brushMenuIndex_) >= list.size()) {
            brushMenu_.open = false;
            return;
        }
        const size_t i = static_cast<size_t>(brushMenuIndex_);
        const Brush* original = DefaultBrush(list[i].builtin, brushMenuEraser_);
        const bool changed = original && json::Write(reflect::Save(*original), false) != json::Write(reflect::Save(list[i]), false);
        struct Row {
            const wchar_t* label;
            BrushOp op;
            bool enabled;
            bool separator;
        };
        const Row rows[] = {
            {TrKey(L"複製"), BrushOp::Duplicate, true, false},
            {TrKey(L"上へ"), BrushOp::Up, i > 0, false},
            {TrKey(L"下へ"), BrushOp::Down, i + 1 < list.size(), false},
            {TrKey(L"初期の値に戻す"), BrushOp::Reset, changed, false},
            {TrKey(L"消す…"), BrushOp::Delete, list.size() > 1, false},
            {L"", BrushOp::Export, false, true},
            {TrKey(L"書き出す (.rmbrush)…"), BrushOp::Export, true, false},
            {TrKey(L"読み込む (.rmbrush)…"), BrushOp::Import, true, false},
        };
        std::vector<w::MenuItem> items;
        for (const Row& row : rows) {
            w::MenuItem m;
            if (row.separator) {
                m.separator = true;
            } else {
                m.label = Tr(row.label);
                m.enabled = row.enabled;
            }
            items.push_back(std::move(m));
        }
        const int chosen = w::MenuPopup(c, brushMenu_, items, 240.f);
        if (chosen < 0 || static_cast<size_t>(chosen) >= std::size(rows) || rows[chosen].separator || !rows[chosen].enabled) return;
        RunBrushOp(rows[chosen].op, brushMenuEraser_, i);
    }

    void RunBrushOp(BrushOp op, bool eraser, size_t i) {
        IllustSettings& st = Store().s;
        std::vector<Brush>& list = eraser ? st.eraserBrushes : st.penBrushes;
        int& chosen = eraser ? st.eraserBrush : st.penBrush;
        if (i >= list.size()) return;
        switch (op) {
            case BrushOp::Duplicate: {
                Brush copy = list[i];
                copy.builtin.clear();
                copy.name = UniqueBrushName(list, WideToUtf8(BrushTitle(list[i], eraser)));
                list.insert(list.begin() + static_cast<std::ptrdiff_t>(i) + 1, std::move(copy));
                chosen = static_cast<int>(i) + 1;
                break;
            }
            case BrushOp::Up:
            case BrushOp::Down: {
                const size_t j = op == BrushOp::Up ? i - 1 : i + 1;
                if (i == 0 && op == BrushOp::Up) return;
                if (j >= list.size()) return;
                std::swap(list[i], list[j]);
                chosen = static_cast<int>(j);
                break;
            }
            case BrushOp::Reset:
                if (const Brush* d = DefaultBrush(list[i].builtin, eraser)) list[i] = *d;
                break;
            case BrushOp::Delete: {
                const std::string builtin = list[i].builtin, name = list[i].name;
                host_.Ask(Tr(L"筆を消す"), TrF(L"筆「{}」を消しますか？ (元に戻せません)", BrushTitle(list[i], eraser)), {Tr(L"消す"), Tr(L"やめる")},
                          [this, eraser, builtin, name](int answer) {
                              if (answer != 0) return;
                              IllustSettings& s = Store().s;
                              std::vector<Brush>& l = eraser ? s.eraserBrushes : s.penBrushes;
                              if (l.size() <= 1) return;
                              // (聞いている間に並びが変わっても、同じ筆を消す)
                              auto it = std::find_if(l.begin(), l.end(), [&](const Brush& b) { return b.builtin == builtin && b.name == name; });
                              if (it == l.end()) return;
                              l.erase(it);
                              PrepareBrushes(s);
                              PrefsChanged();
                          });
                return;
            }
            case BrushOp::Export: {
                const std::string text = BrushFileText(list[i], eraser);
                const std::string file = BrushFileName(WideToUtf8(BrushTitle(list[i], eraser))) + ".rmbrush";
                host_.PickFolder(Tr(L"筆を書き出すフォルダーを選ぶ"), host_.GetProject().Root(), [this, text, file](fs::path dir) {
                    fs::path out = dir / PathFromUtf8(file);
                    std::error_code ec;
                    for (int n = 2; fs::exists(out, ec); ++n) out = dir / PathFromUtf8(file.substr(0, file.size() - 8) + " " + std::to_string(n) + ".rmbrush");
                    std::string err;
                    if (platform::WriteFileAtomic(out, text, &err)) {
                        Hint(TrF(L"筆を書き出しました: {}", out.filename().wstring()));
                    } else {
                        log::Warn("筆を書き出せませんでした: {} ({})", PathToUtf8(out), err);
                        Hint(Tr(L"筆を書き出せませんでした (ログを見てください)。"));
                    }
                });
                return;
            }
            case BrushOp::Import:
                host_.PickFile(Tr(L"筆を読み込む"), Tr(L"筆 (.rmbrush)"), L"*.rmbrush", host_.GetProject().Root(), [this](fs::path f) { ImportBrush(f); });
                return;
        }
        PrefsChanged();
    }

    // .rmbrush を一覧の後ろに足して選ぶ (ペンの筆はペン、消しゴムの筆は消しゴムの一覧へ)。
    void ImportBrush(const fs::path& f) {
        std::string err;
        const auto bytes = platform::ReadFileBytes(f, &err);
        std::optional<BrushFile> got;
        if (bytes) got = ReadBrushFile(*bytes, &err);
        if (!got) {
            log::Warn("筆を読み込めませんでした: {} ({})", PathToUtf8(f), err);
            Hint(Tr(L"筆を読み込めませんでした (ログを見てください)。"));
            return;
        }
        IllustSettings& st = Store().s;
        std::vector<Brush>& list = got->eraser ? st.eraserBrushes : st.penBrushes;
        got->brush.name = UniqueBrushName(list, got->brush.name);
        list.push_back(std::move(got->brush));
        (got->eraser ? st.eraserBrush : st.penBrush) = static_cast<int>(list.size()) - 1;
        tools_.tool = got->eraser ? Tool::Eraser : Tool::Pen;
        PrefsChanged();
        Hint(TrF(L"筆を読み込みました: {}", Utf8ToWide(list.back().name)));
    }

    // 散布の形の画像 (筆の scatter.image の PNG を読んだ絵。中身ごとに覚える)。形が「画像」でない・画像が無い: null。
    const paint::Raster* ScatterImageFor(const Brush& b) {
        if (b.scatter.shape != ScatterShape::Image || b.scatter.image.empty()) return nullptr;
        const size_t key = std::hash<std::string>{}(b.scatter.image);
        if (auto it = scatterImages_.find(key); it != scatterImages_.end()) return it->second ? &*it->second : nullptr;
        if (scatterImages_.size() > 32) scatterImages_.clear();
        std::optional<paint::Raster> r;
        if (const auto png = DecodeBase64(b.scatter.image)) r = Decoder()(std::string_view(reinterpret_cast<const char*>(png->data()), png->size()));
        if (!r) log::Error("筆「{}」の散布の形の画像を読めませんでした", b.name);
        auto& slot = scatterImages_[key];
        slot = std::move(r);
        return slot ? &*slot : nullptr;
    }

    // 散布の形の画像を読む: 透明な縁を切り、長い辺を kScatterImageSide までに縮めて、筆に PNG で入れる (この PC の設定・.rmbrush にも入る)。
    void LoadScatterImage(const fs::path& file, bool eraser) {
        std::optional<paint::Raster> img = ReadPng(file);
        if (!img) {
            Hint(Tr(L"画像を読めませんでした (ログを見てください)。"));
            return;
        }
        const paint::IRect box = paint::OpaqueBounds(*img);
        if (box.Empty()) {
            Hint(Tr(L"画像が全部透明です。形にする所 (透明でない所) のある画像を選んでください。"));
            return;
        }
        paint::Raster cut(box.Width(), box.Height());
        for (int y = 0; y < box.Height(); ++y) {
            std::memcpy(cut.Row(y), img->Row(box.y0 + y) + static_cast<size_t>(box.x0) * 4, static_cast<size_t>(box.Width()) * 4);
        }
        const paint::Raster fitted = paint::ShrinkToFit(cut, kScatterImageSide);
        const auto png = Encoder()(fitted);
        if (!png) {
            Hint(Tr(L"画像を読めませんでした (ログを見てください)。"));
            return;
        }
        Brush& b = CurrentBrush(Store().s, eraser);
        b.scatter.image = EncodeBase64(*png);
        b.scatter.imageName = PathToUtf8(file.filename());
        PrefsChanged();
        Hint(TrF(L"散布の形にしました: {}", file.filename().wstring()));
        log::Info("筆「{}」の散布の形: {} ({} x {})", b.name, PathToUtf8(file), fitted.Width(), fitted.Height());
    }

    // 筆の線の見本の絵 (RenderBrushPreview。筆の値・大きさ・文字の色が変わったら作り直す)。
    ID2D1Bitmap* BrushThumb(ui::Context& c, const Brush& b, const Rect& r) {
        const int wpx = std::clamp(static_cast<int>(r.w * 2.f), 8, 1024), hpx = std::clamp(static_cast<int>(r.h * 2.f), 4, 256);
        const ui::Color ink = theme::Text;
        const paint::Rgba8 color{static_cast<uint8_t>(std::lround(ink.r * 255.f)), static_cast<uint8_t>(std::lround(ink.g * 255.f)),
                                 static_cast<uint8_t>(std::lround(ink.b * 255.f)), 255};
        std::string sig = json::Write(reflect::Save(b), false);
        sig += std::format("|{}x{}|{},{},{}", wpx, hpx, color.r, color.g, color.b);
        const uint64_t gen = host_.Graphics().Generation();
        BrushThumbCache& t = brushThumbs_[&b];
        if (t.bitmap && t.sig == sig && t.gen == gen) return t.bitmap.Get();
        ID2D1DeviceContext* dc = c.P().DC();
        if (!dc) return nullptr;
        paint::Raster img(wpx, hpx);
        RenderBrushPreview(b, img, color, ScatterImageFor(b));
        std::vector<uint8_t> bytes(static_cast<size_t>(wpx) * hpx * 4);
        paint::ToPremultipliedBgra(img, img.Bounds(), bytes.data(), static_cast<size_t>(wpx) * 4);
        t.bitmap.Reset();
        const auto props = D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
        if (FAILED(dc->CreateBitmap(D2D1::SizeU(static_cast<UINT32>(wpx), static_cast<UINT32>(hpx)), bytes.data(), static_cast<UINT32>(wpx) * 4,
                                    props, &t.bitmap))) {
            t.bitmap.Reset();
            return nullptr;
        }
        t.sig = std::move(sig);
        t.gen = gen;
        return t.bitmap.Get();
    }

    // ---- パネル: 色 ---------------------------------------------------------------------------
    void DrawColor(ui::Context& c, const Rect& r) {
        if (DrawColorEdit(c, "illust.color", r.Inset(8, 8, 8, 8), colorEdit_, tools_.color)) tools_.transparent = false;
    }

    editor::SoftwareHost& host_;

    // 開いている絵
    std::optional<Picture> pic_;
    fs::path file_;
    AssetRef ref_;
    AssetRef pendingOpen_;    // 前に開いていた絵 (LoadData。アセットが読めてから開く)
    bool fileDirty_ = false;  // ファイルに書いていない変更がある (次の保存で書く)
    bool writing_ = false;    // SaveData が絵を渡した (Saved で fileDirty_ を下ろす)
    uint64_t infoSig_ = 0;
    struct NewDialog {
        NewPictureForm form;
        bool focusName = true;
        w::Popup presetMenu;  // 大きさのテンプレートの一覧 (▼)
    };
    std::optional<NewDialog> newDialog_;  // 新規作成のポップアップ (開いている間)
    static constexpr int kMaxGrow = 500;
    enum class NumberAsk { Grow, Shrink, Dpi };  // 数を 1 つ聞く窓: 範囲を広げる / 狭める / 絵の解像度
    struct GrowDialog {
        NumberAsk ask = NumberAsk::Grow;
        std::string pixels;
        bool focus = true;
    };
    std::optional<GrowDialog> growDialog_;  // 範囲を広げる / 狭める・絵の解像度の窓
    std::optional<AdjustEdit> adjust_;      // 色を変える窓 (開いている間)
    std::string lastGrow_ = "4";            // 前に打ったピクセル数
    // 書き出し (エクスポート…の窓)。設定はプロジェクトごと・この PC (SaveView の "export")。ファイル名は絵を開くたびに絵の名前。
    PictureExportSettings export_;
    reflect::Unknowns exportUnknowns_;
    std::unique_ptr<editor::ToolWindow> exportWindow_;
    int exportTab_ = 0;
    std::string exportName_;
    fs::path exportNameFor_, exportDone_;
    std::wstring exportResult_;
    bool exportOk_ = false;
    // イラストの設定の窓 (設定そのものは Store(): この PC)。
    std::unique_ptr<editor::ToolWindow> prefsWindow_;
    int prefsTab_ = 0;
    std::array<inspector::State, 4> prefsInspectors_;
    w::PressurePadState pad_;
    bool prefsDirty_ = false;
    double prefsChangedAt_ = 0;
    std::function<void()> queued_;  // 質問に答えた後にすること (次の Tick で。質問は同時に 1 つだけなので)

    // 合成した絵と、その GPU の写し
    paint::Raster composite_;
    paint::IRect dirty_, gpuDirty_;
    Microsoft::WRL::ComPtr<ID2D1Bitmap> bitmap_;
    uint64_t bitmapGen_ = 0;
    int bitmapW_ = 0, bitmapH_ = 0;
    std::vector<uint8_t> upload_;

    // 表示
    View view_;
    Rect canvasArea_;
    std::wstring hint_;
    double hintUntil_ = 0;

    // 道具と色 (SaveView)
    ToolSettings tools_;
    reflect::Unknowns toolsUnknowns_;
    std::array<inspector::State, 9> settingsInspectors_;
    paint::SelectionMask sel_;       // 選んでいる範囲 (空: 選んでいない)
    std::vector<float> selOutline_;  // その縁 (絵のピクセル。MaskOutline)
    std::vector<float> lasso_;       // 投げ縄でなぞっている点
    paint::SelectOp selOp_ = paint::SelectOp::Replace;
    bool canvasKeys_ = false;        // 最後に押したのがキャンバス (範囲選択のキーを受ける)
    std::optional<TransformEdit> xf_;  // 確定する前の変形
    paint::BoxPart xfPart_ = paint::BoxPart::None;
    paint::Pt2 xfFrom_;
    paint::TransformBox xfStart_;
    Tool lastTool_ = Tool::Pen;  // 前のフレームの道具 (変形が終わったら戻る)
    std::optional<GradientEdit> grad_;  // 確定する前のグラデーション
    int gradHandle_ = 1;                // 動かしているつまみ (0: 始め / 1: 終わり)
    w::Popup gradSetMenu_;              // 保存したセットの一覧
    ColorEdit colorEdit_;           // 「色」のパネル
    ColorEdit mainEdit_, subEdit_;  // 道具の列の小窓 (描く色・もう 1 つの色)
    w::Popup colorPopup_;
    bool colorPopupSub_ = false;    // もう 1 つの色を選んでいる
    std::set<std::string> foldedSettings_{"texture", "mix", "scatter"};  // 道具の設定の、たたんだ組 (SaveView)

    // 描いている間
    Drag drag_ = Drag::None;
    int dragButton_ = 0;
    uint64_t dragLayer_ = 0;
    bool dragErase_ = false;
    bool dragClear_ = false;  // 「透明」で描いている (dragErase_ も true)
    Pt dragStart_, dragEnd_;
    paint::MaskedPaint painter_;
    BrushStroke stroke_;
    double holdAt_ = 0;           // 止めていても濃くなる筆: 前に時間を数えた時刻 (Context::Time)          // ペン・消しゴムの 1 本 (筆: BrushStroke.h)
    uint32_t strokeSeed_ = 0;     // かすれの筋の並び (線ごとに変える)
    Pt lastSample_;               // 前の点の画面の位置 (速さ)
    bool hasSample_ = false;
    float speed_ = 0;             // ペンの速さ (画面のピクセル / 点。ならした値)
    struct BrushThumbCache {
        std::string sig;
        uint64_t gen = 0;
        Microsoft::WRL::ComPtr<ID2D1Bitmap> bitmap;
    };
    std::unordered_map<const Brush*, BrushThumbCache> brushThumbs_;
    std::unordered_map<size_t, std::optional<paint::Raster>> scatterImages_;  // 散布の形の画像 (PNG の Base64 の hash ごと)
    w::Popup brushMenu_;  // 筆の操作のメニュー
    bool brushMenuEraser_ = false;
    int brushMenuIndex_ = -1;  // 筆の一覧の線の見本 (筆の値で作り直す)
};

}  // namespace

void RegisterEditor(editor::PluginRegistry& registry) {
    LoadSettingsOnce();  // (ペンの読み方をエディターの始めから効かせる)
    editor::SoftwareType t;
    t.id = "illust";
    t.title = TrKey(L"イラスト");
    t.create = [](editor::SoftwareHost& host) -> std::unique_ptr<editor::Software> { return std::make_unique<IllustSoftware>(host); };
    registry.AddSoftware(std::move(t));
    RegisterPictureView(registry);  // アセットのプレビュー: .rmillust
}

}  // namespace rm::illustration
