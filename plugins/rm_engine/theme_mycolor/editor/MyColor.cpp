#include "rm_engine/theme_mycolor/editor/MyColor.h"

#include "base/Json.h"
#include "base/Log.h"
#include "base/Utf.h"
#include "core/reflect/Data.h"
#include "core/reflect/FieldCommand.h"
#include "editor/app/Paths.h"
#include "editor/inspector/Inspector.h"
#include "editor/lang/Lang.h"
#include "editor/widgets/Theme.h"
#include "editor/widgets/ThemeSettings.h"
#include "editor/widgets/Widgets.h"
#include "platform/Shell.h"
#include "rm_engine/theme_mycolor/editor/MyColors.h"
#include "rm_engine/theme_mycolor/runtime/Id.h"
#include "ui/Context.h"

#include <algorithm>
#include <optional>
#include <string>

namespace rm::theme_mycolor {

namespace theme = editor::theme;
namespace w = editor::w;
using ui::Rect;

namespace {


// 保存した色と、そのファイルの知らないキー。まだ決めていなければ空 (テーマのファイルの色のまま)。
struct Saved {
    std::optional<MyColors> colors;
    reflect::Unknowns unknowns;
    bool loaded = false;
    bool savePending = false;  // 変えたがまだ書いていない (数をドラッグしている間は、離したときに 1 回だけ書く)
};
Saved& State() {
    static Saved s;
    return s;
}

std::filesystem::path SettingsFile() { return editor::paths::PluginSettingsFile(kPluginId.Id()); }

// `base`: ファイルに無いキーの色 (テーマのファイルの色。古い版で保存したファイルに、後から足した色が無くても黒にならない)。
void LoadOnce(const theme::Palette& base) {
    Saved& s = State();
    if (s.loaded) return;
    s.loaded = true;
    std::string err;
    const auto bytes = platform::ReadFileBytes(SettingsFile(), &err);
    if (!bytes) return;  // (まだ決めていない)
    const auto doc = json::Parse(*bytes);
    if (!doc || !doc->IsObject()) {
        log::Warn("マイカラーの色のファイルを読めませんでした: {}", PathToUtf8(SettingsFile()));
        return;
    }
    MyColors c = FromPalette(base);  // (Load はファイルに無いフィールドを今の値のまま残す)
    reflect::Load(c, *doc, &s.unknowns);
    s.colors = c;
}

void SaveNow() {
    Saved& s = State();
    s.savePending = false;
    if (!s.colors) return;
    std::error_code ec;
    std::filesystem::create_directories(SettingsFile().parent_path(), ec);
    std::string err;
    if (!platform::WriteFileAtomic(SettingsFile(), json::Write(reflect::Save(*s.colors, &s.unknowns), true), &err)) {
        log::Warn("マイカラーの色を保存できませんでした: {} ({})", PathToUtf8(SettingsFile()), err);
    }
}

// 口 core.theme_settings: パックを読むときと、色を変えたとき。
bool PackPalette(theme::Palette& io) {
    LoadOnce(io);
    Saved& s = State();
    if (!s.colors) {
        s.colors = FromPalette(io);  // (まだ決めていない: テーマのファイルの色から始める。保存は変えたとき)
        return false;
    }
    io = ToPalette(*s.colors);
    return true;
}

// 色を決めるダイアログ。
bool Dialog(ui::Context& c, bool& changed) {
    LoadOnce(theme::kDark);
    Saved& s = State();
    if (!s.colors) s.colors = FromPalette(theme::kDark);
    MyColors& colors = *s.colors;
    static editor::inspector::State inspector;
    auto& p = c.P();
    const Rect& vp = c.Viewport();
    const Rect body = w::BeginModal(c, 620, std::min(vp.h - 40.f, 780.f), editor::Tr(L"マイカラー: 色を決める"));
    Rect area = body;
    ui::TextStyle note;
    note.size = 12;
    note.color = theme::TextDim;
    p.Text(ui::TakeTop(area, 22), editor::Tr(L"どの色も R G B (0〜255) で決めます。変えるとすぐ見た目に出て、保存されます。"), note);
    ui::TakeTop(area, 6);
    // 元にする色: 組み込みの黒 / 白。
    const Rect presets = ui::TakeTop(area, 32);
    auto startFrom = [&](const theme::Palette& from, const char* what) {
        colors = FromPalette(from);
        SaveNow();
        changed = true;
        log::Info("マイカラーを{}の色にしました", what);
    };
    if (w::Button(c, "mycolor.dark", {presets.x, presets.y, 150, presets.h}, editor::Tr(L"黒から始める"), w::ButtonKind::Secondary)) startFrom(theme::kDark, "黒");
    if (w::Button(c, "mycolor.light", {presets.x + 158, presets.y, 150, presets.h}, editor::Tr(L"白から始める"), w::ButtonKind::Secondary)) startFrom(theme::kLight, "白");
    ui::TakeTop(area, 8);
    // 選んだ所の色が見分けにくい: 注意 (どのテーマも守る決まり。マイカラーは決めるのは使う人なので、保存はする)。
    if (!theme::SelectionStandsOut(ToPalette(colors))) {
        ui::TextStyle warn = note;
        warn.color = theme::Warn;
        p.Text(ui::TakeTop(area, 20), editor::Tr(L"選択カラーが背景・パネル・乗せたときの色に近いか、その上の文字が読みにくい色です。"), warn);
        ui::TakeTop(area, 4);
    }
    // 色の一覧 (インスペクター)。下の「閉じる」の分を残して、流せる場所に。
    const Rect view{area.x, area.y, area.w, area.h - 48};
    const float off = w::BeginScroll(c, "mycolor.scroll", view, inspector.contentHeight + 8);
    const editor::inspector::Block block{&reflect::TypeOf<MyColors>(), &colors, &s.unknowns, {}, {}, {}};
    const Rect box{view.x, view.y - off, view.w - 12, std::max(view.h, inspector.contentHeight)};
    if (auto edit = editor::inspector::Draw(c, inspector, box, std::span(&block, 1))) {
        // オプションと同じ: すぐ反映して保存し、Undo はできない (プロジェクトのデータではない)。
        reflect::SetFieldCommand change(reflect::TypeOf<MyColors>(), std::move(edit->path), std::move(edit->before), std::move(edit->after),
                                        [&colors, &s] { return reflect::EditTarget{&colors, &s.unknowns}; }, std::move(edit->label));
        change.Do();
        s.savePending = true;
        changed = true;
    }
    w::EndScroll(c, "mycolor.scroll", view, inspector.contentHeight + 8);
    const Rect ok{body.Right() - 110, body.Bottom() - 36, 110, 36};
    const bool close = w::Button(c, "mycolor.ok", ok, editor::Tr(L"閉じる"), w::ButtonKind::Primary) || c.KeyPressed(ui::Key::Escape);
    // 書くのはボタンを離しているとき (数のドラッグ中は毎フレーム変わる: 1 秒に何十回も書かない) と閉じるとき。
    if (s.savePending && (close || !c.In().down[static_cast<int>(ui::Mouse::Left)])) SaveNow();
    return !close;
}

constexpr w::ThemeSettingsInfo kSettings{"MyColor", &PackPalette, editor::TrKey(L"色を決める…"), &Dialog};

}  // namespace

void RegisterEditor(editor::PluginRegistry& registry) { registry.Contribute(w::kThemeSettingsPoint, kSettings); }

}  // namespace rm::theme_mycolor
