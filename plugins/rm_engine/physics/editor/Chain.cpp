#include "rm_engine/physics/editor/Chain.h"

#include "base/Json.h"
#include "base/Log.h"
#include "base/Utf.h"
#include "core/reflect/Data.h"
#include "core/reflect/FieldCommand.h"
#include "editor/app/Paths.h"
#include "editor/inspector/Inspector.h"
#include "editor/lang/Lang.h"
#include "editor/widgets/Theme.h"
#include "editor/widgets/Widgets.h"
#include "platform/Shell.h"
#include "rm_engine/game_production/editor/SceneView.h"
#include "rm_engine/physics/editor/ChainLayout.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/physics/runtime/Id.h"
#include "ui/Context.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace rm::physics {

namespace {

namespace theme = editor::theme;
namespace w = editor::w;
using editor::Tr;
using editor::TrF;
using editor::TrU8;
using game_production::Scene;
using ui::Rect;

// 最後に作った鎖の値: 次に開くダイアログはこれから始まる (プラグインの設定のファイルの "chain"。エディターを
// 閉じても残る。プロジェクトのデータではない)。
struct Remembered {
    ChainOptions options;
    reflect::Unknowns unknowns;  // (新しい版のキー: そのまま書き戻す)
    bool loaded = false;
};
Remembered& Last() {
    static Remembered r;
    return r;
}

std::filesystem::path SettingsFile() { return editor::paths::PluginSettingsFile(kPluginId.Id()); }

std::optional<json::Value> ReadSettings() {
    std::string err;
    const auto bytes = platform::ReadFileBytes(SettingsFile(), &err);
    if (!bytes) return std::nullopt;  // (まだ無い)
    auto doc = json::Parse(*bytes);
    if (!doc || !doc->IsObject()) return std::nullopt;
    return doc;
}

const ChainOptions& LastOptions() {
    Remembered& r = Last();
    if (!r.loaded) {
        r.loaded = true;
        if (const auto doc = ReadSettings(); doc && doc->Get("chain").IsObject()) reflect::Load(r.options, doc->Get("chain"), &r.unknowns);
    }
    return r.options;
}

void Remember(const ChainOptions& options) {
    Remembered& r = Last();
    r.options = options;
    json::Value doc = ReadSettings().value_or(json::Value::MakeObject());  // (ほかのキーは残す)
    doc.Set("chain", reflect::Save(r.options, &r.unknowns));
    std::error_code ec;
    std::filesystem::create_directories(SettingsFile().parent_path(), ec);
    std::string err;
    if (!platform::WriteFileAtomic(SettingsFile(), json::Write(doc, true), &err)) {
        log::Warn("鎖を作るの値を保存できませんでした: {} ({})", PathToUtf8(SettingsFile()), err);
    }
}

std::wstring NameOf(const Scene& scene, int id) {
    const game_production::SceneEntity* e = scene.Find(id);
    return e ? Utf8ToWide(e->data.name) : std::wstring();
}

bool HasBody(const Scene& scene, int id) {
    const game_production::SceneEntity* e = scene.Find(id);
    return e && e->FindComponent(reflect::TypeOf<Rigidbody>().name);
}

// 行を出す選択: 位置を持つ 2 つ (どちらも 3D か、どちらも 2D)。
bool TwoEnds(const Scene& scene, std::span<const int> selection) {
    return selection.size() == 2 && ChainEndsUsable(scene, selection[0], selection[1]);
}

// ダイアログの中身。閉じる: false。
struct Dialog {
    game_production::SelectionActionHost host;
    int a = 0, b = 0;
    ChainOptions options;
    reflect::Unknowns unknowns;
    editor::inspector::State inspector;

    bool Draw(ui::Context& c, const Rect& content) {
        auto& p = c.P();
        ui::TextStyle note;
        note.size = 12;
        note.color = theme::TextDim;
        note.wrap = true;
        ui::TextStyle warn = note;
        warn.color = theme::Warn;
        Rect area = content;
        const Rect buttons = ui::TakeBottom(area, 36);
        const std::wstring cancelLabel = Tr(L"キャンセル"), makeLabel = Tr(L"作る");
        const float cancelW = w::ButtonWidth(c, cancelLabel), makeW = w::ButtonWidth(c, makeLabel);
        const Rect makeRect{buttons.Right() - makeW, buttons.y, makeW, buttons.h};
        const Rect cancelRect{makeRect.x - 8 - cancelW, buttons.y, cancelW, buttons.h};
        bool cancel = c.KeyPressed(ui::Key::Escape) && c.Focused() == 0;  // (欄に打っている間の Esc は、その欄のもの)

        // 選んだ 2 つは、開いている間に消されたり動かされたりすることがある: 毎回見直す。
        const Scene& scene = host.scene;
        const auto ea = ChainEndOf(scene, a), eb = ChainEndOf(scene, b);
        if (!ea || !eb || ea->flat != eb->flat) {
            p.Text(area, Tr(L"選んだ 2 つが見つかりません (消した・位置を持たない・3D と 2D)"), warn);
            const std::wstring closeLabel = Tr(L"閉じる");
            const float closeW = w::ButtonWidth(c, closeLabel);
            if (w::Button(c, "chain.close", {buttons.Right() - closeW, buttons.y, closeW, buttons.h}, closeLabel)) cancel = true;
            return !cancel;
        }
        const std::optional<ChainLayout> layout = LayOutChain(ea->position, eb->position, ea->flat, options);
        const Vec3 span = JointSub(eb->position, ea->position);
        p.Text(ui::TakeTop(area, 22), TrF(L"「{}」から「{}」まで ・ 長さ {:.2f}", NameOf(scene, a), NameOf(scene, b), std::sqrt(JointDot(span, span))), note);
        ui::TakeTop(area, 6);

        // 気をつけること (下から): 作れない・世界に留める端。
        std::vector<std::wstring> notes;
        if (!layout) notes.push_back(Tr(L"2 つが同じ所にあるので、鎖を作れません"));
        for (const int end : {a, b}) {
            if (!HasBody(scene, end)) notes.push_back(TrF(L"「{}」は剛体を持たないので、鎖のその端は世界に留めます", NameOf(scene, end)));
        }
        ui::TakeBottom(area, 8);
        for (auto it = notes.rbegin(); it != notes.rend(); ++it) p.Text(ui::TakeBottom(area, 20), *it, layout ? note : warn);

        // 値 (インスペクター)。ダイアログの値なので Undo には積まない (作った鎖が Undo の 1 件)。
        const editor::inspector::Block block{&reflect::TypeOf<ChainOptions>(), &options, &unknowns, {}, {}, {}};
        if (auto edit = editor::inspector::Draw(c, inspector, area, std::span(&block, 1))) {
            reflect::SetFieldCommand change(reflect::TypeOf<ChainOptions>(), std::move(edit->path), std::move(edit->before), std::move(edit->after),
                                            [this] { return reflect::EditTarget{&options, &unknowns}; }, std::move(edit->label));
            change.Do();
        }

        if (w::Button(c, "chain.cancel", cancelRect, cancelLabel)) cancel = true;
        if (w::Button(c, "chain.make", makeRect, makeLabel, w::ButtonKind::Primary, layout.has_value())) {
            Remember(options);
            const ChainOptions o = options;
            const int from = a, to = b;
            const std::string chainName = TrU8("鎖"), linkName = TrU8("輪"), lookName = TrU8("見た目");
            int made = 0;
            host.editScene({}, "鎖を作る", [&](Scene& s) {
                made = MakeChain(s, from, to, o, chainName, linkName, lookName);
                return made ? std::vector<int>{made} : std::vector<int>{};
            });
            if (made) {
                log::Info("鎖を作りました (輪 {} 個)", std::max(o.count, 1));
            } else {
                log::Warn("鎖を作れませんでした (Play 中か、選んだ 2 つが使えません)");
            }
            return false;
        }
        return !cancel;
    }
};

void OpenChainDialog(const game_production::SelectionActionHost& host) {
    if (host.selection.size() != 2) return;
    auto dialog = std::make_shared<Dialog>(Dialog{host, host.selection[0], host.selection[1], LastOptions(), {}, {}});
    host.openDialog(Tr(L"鎖を作る"), Vec2{560, 430}, [dialog](ui::Context& c, const Rect& content) { return dialog->Draw(c, content); });
}

}  // namespace

void RegisterChain(editor::PluginRegistry& registry) {
    static const game_production::SelectionActionInfo kChain{editor::TrKey(L"鎖を作る…"), &TwoEnds, &OpenChainDialog};
    registry.Contribute(game_production::kSelectionActionPoint, kChain);
}

}  // namespace rm::physics
