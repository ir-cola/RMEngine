#include "rm_engine/game_ui/editor/Connector.h"

#include "editor/lang/Lang.h"
#include "editor/help/HelpPage.h"
#include "base/Utf.h"
#include "rm_engine/game_production/editor/ComponentLook.h"
#include "rm_engine/game_production/editor/DebugPanel.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_production/editor/SceneView.h"
#include "rm_engine/game_ui/editor/TextTablePanel.h"
#include "rm_engine/game_ui/editor/VideoView.h"
#include "rm_engine/game_ui/editor/UiView.h"
#include "rm_engine/game_ui/runtime/UiScreenDraw.h"
#include "rm_engine/game_ui/runtime/UiComponents.h"
#include "rm_engine/game_ui/runtime/UiLayout.h"
#include "rm_engine/game_ui/runtime/UiPlace.h"
#include "rm_engine/game_ui/runtime/UiService.h"

#include <algorithm>
#include <optional>
#include <string>

namespace rm::game_ui {

namespace {

using editor::TrKey;
using editor::TrU8;
using editor::TrU8F;
using game_production::Scene;

// プラグインの登録 (RegisterEditor が入れる。アンカーを変えたときの計算が、3D の世界に置くキャンバスを見分ける)。
const RuntimeRegistry* gRegistry = nullptr;

template <class T>
T* Add(Scene& scene, int id) {
    return game_production::AddComponentTo<T>(scene, id);
}

// 各行が作るもの: 見せられる状態 (大きさ、色、言葉) - 名前は使っている言語で。
int MakeCanvas(Scene& scene, int parent, size_t index) {
    const int id = scene.Create(TrU8("キャンバス"), parent, index);
    Add<UiCanvas>(scene, id);
    return id;
}

int MakeText(Scene& scene, int parent, size_t index) {
    const int id = scene.Create(TrU8("文字"), parent, index);
    if (UiRect* r = Add<UiRect>(scene, id)) r->size = {480, 80};
    if (UiText* t = Add<UiText>(scene, id)) t->text = TrU8("文字");
    return id;
}

int MakeImage(Scene& scene, int parent, size_t index) {
    const int id = scene.Create(TrU8("画像"), parent, index);
    if (UiRect* r = Add<UiRect>(scene, id)) r->size = {200, 200};
    Add<UiImage>(scene, id);
    return id;
}

int MakeButton(Scene& scene, int parent, size_t index) {
    const int id = scene.Create(TrU8("ボタン"), parent, index);
    if (UiRect* r = Add<UiRect>(scene, id)) r->size = {320, 88};
    if (UiImage* i = Add<UiImage>(scene, id)) i->color = {0.22f, 0.42f, 0.85f, 1};
    Add<UiButton>(scene, id);
    // そのラベル: それを埋める文字。
    const int label = scene.Create(TrU8("文字"), id);
    if (UiRect* r = Add<UiRect>(scene, label)) {
        r->anchor = UiAnchor::Stretch;
        r->size = {0, 0};
    }
    if (UiText* t = Add<UiText>(scene, label)) t->text = TrU8("ボタン");
    return id;
}

int MakeBar(Scene& scene, int parent, size_t index) {
    const int id = scene.Create(TrU8("バー"), parent, index);
    if (UiRect* r = Add<UiRect>(scene, id)) r->size = {480, 40};
    Add<UiBar>(scene, id);
    return id;
}

// 入力の部品を選ぶボタン: 乗っても押しても大きさは変えない (縁と色だけ)。
void AddCalmButton(Scene& scene, int id) {
    if (UiButton* b = Add<UiButton>(scene, id)) b->hoverScale = b->pressedScale = 1;
}

// 子の文字 (親いっぱい。左を `left` だけ空ける)。
void AddLabel(Scene& scene, int parent, const std::string& text, float left, UiAlignX align, float size) {
    const int label = scene.Create(TrU8("文字"), parent);
    if (UiRect* r = Add<UiRect>(scene, label)) {
        r->anchor = UiAnchor::Stretch;
        r->size = {-left, 0};
        r->position = {left * 0.5f, 0};
    }
    if (UiText* t = Add<UiText>(scene, label)) {
        t->text = text;
        t->alignX = align;
        t->size = size;
    }
}

int MakeInput(Scene& scene, int parent, size_t index) {
    const int id = scene.Create(TrU8("入力欄"), parent, index);
    if (UiRect* r = Add<UiRect>(scene, id)) r->size = {560, 80};
    if (UiStyle* s = Add<UiStyle>(scene, id)) {
        s->background.color = {0.09f, 0.1f, 0.13f, 1};
        s->border.enabled = true;
        s->border.width = 2;
        s->border.color = {1, 1, 1, 0.35f};
    }
    AddCalmButton(scene, id);
    // 文字の見た目 (フォント・大きさ・色・揃え) は同じエンティティの 文字 (UI) で決める。
    if (UiText* t = Add<UiText>(scene, id)) {
        t->text.clear();
        t->alignX = UiAlignX::Left;
    }
    if (UiInputField* f = Add<UiInputField>(scene, id)) f->placeholder = TrU8("ここに入力");
    return id;
}

int MakeSlider(Scene& scene, int parent, size_t index) {
    const int id = scene.Create(TrU8("スライダー"), parent, index);
    if (UiRect* r = Add<UiRect>(scene, id)) r->size = {480, 48};
    AddCalmButton(scene, id);
    Add<UiSlider>(scene, id);
    return id;
}

int MakeToggle(Scene& scene, int parent, size_t index) {
    const int id = scene.Create(TrU8("トグル"), parent, index);
    if (UiRect* r = Add<UiRect>(scene, id)) r->size = {360, 56};
    AddCalmButton(scene, id);
    Add<UiToggle>(scene, id);
    AddLabel(scene, id, TrU8("トグル"), 72, UiAlignX::Left, 36);  // (左の印の横から)
    return id;
}

// 画面のキーボード: 画面の下に横長の枠 (入力欄にパッドで打ち始めると出る)。
int MakeKeyboard(Scene& scene, int parent, size_t index) {
    const int id = scene.Create(TrU8("画面のキーボード"), parent, index);
    if (UiRect* r = Add<UiRect>(scene, id)) {
        r->anchor = UiAnchor::Bottom;
        r->pivot = {0.5f, 1};
        r->position = {0, -24};
        r->size = {1120, 440};
    }
    Add<UiScreenKeyboard>(scene, id);
    return id;
}

// スクロール: 枠と、その中の背の高い「中身」と、並んだ項目 (キーとパッドで選ぶと、見えるまで動く)。
int MakeScroll(Scene& scene, int parent, size_t index) {
    const int id = scene.Create(TrU8("スクロール"), parent, index);
    if (UiRect* r = Add<UiRect>(scene, id)) r->size = {600, 400};
    if (UiStyle* s = Add<UiStyle>(scene, id)) s->background.color = {0.09f, 0.1f, 0.13f, 0.9f};
    Add<UiScroll>(scene, id);
    constexpr int kItems = 6;
    constexpr float kRow = 96;
    const int content = scene.Create(TrU8("中身"), id);
    if (UiRect* r = Add<UiRect>(scene, content)) {
        r->anchor = UiAnchor::StretchTop;
        r->pivot = {0.5f, 0};
        r->size = {-24, kRow * kItems + 8};  // (右はスクロールバーの分だけ空ける)
        r->position = {-12, 0};
    }
    for (int i = 0; i < kItems; ++i) {
        const std::string name = TrU8F("項目 {}", i + 1);
        const int item = scene.Create(name, content);
        if (UiRect* r = Add<UiRect>(scene, item)) {
            r->anchor = UiAnchor::StretchTop;
            r->pivot = {0.5f, 0};
            r->size = {-16, kRow - 16};
            r->position = {0, 8 + kRow * static_cast<float>(i)};
        }
        if (UiImage* im = Add<UiImage>(scene, item)) im->color = {0.22f, 0.42f, 0.85f, 1};
        Add<UiButton>(scene, item);
        AddLabel(scene, item, name, 0, UiAlignX::Center, 36);
    }
    return id;
}

// UI の配置のアンカーをインスペクターで変えた: そのものが今の場所に残るように 位置 と 大きさ を
// 計算し直す (ゲーム設定の 画面 に配置したとおりに)。配置されない (切ってある) もの: 入力のまま。
void KeepPlace(const Scene& scene, const game_production::GameSettings& settings, int entity, const reflect::FieldPath&, const void* before,
               void* after) {
    const UiRect& was = *static_cast<const UiRect*>(before);
    UiRect& now = *static_cast<UiRect*>(after);
    if (now.anchor == was.anchor) return;
    const Vec2 screen{static_cast<float>(std::max(1, settings.display.width)), static_cast<float>(std::max(1, settings.display.height))};
    const int show[] = {entity};
    const UiElsewhere cards = CardsOf(gRegistry, screen);  // (3D の世界のキャンバス: UI タブと同じ箱)
    const UiTree tree = BuildUi(scene, ScreenOf(settings, screen, scene.Setting<game_production::SplitScreen>()), show, &cards);
    const UiNode* n = tree.Find(entity);
    if (!n || n->parent < 0 || n->parent >= static_cast<int>(tree.nodes.size())) return;
    const UiRect moved = Reanchored(was, now.anchor, tree.nodes[static_cast<size_t>(n->parent)].box);
    now.position = moved.position;
    now.size = moved.size;
}

// ボタンの欄の上の「シーンの切り替え」: 動作の「シーンを切り替える」ごとに、その演出を Play せずにゲームビューで流す
// (演出を指定しない動作はゲームの設定の既定)。
std::vector<editor::w::Action> ButtonFixes(const game_production::ComponentFixHost& fh, const Scene& scene, int entity) {
    std::vector<editor::w::Action> out;
    const game_production::SceneEntity* e = scene.Find(entity);
    const game_production::Component* c = e ? e->FindComponent(reflect::TypeOf<UiButton>().name) : nullptr;
    if (!c || !c->Known() || !fh.previewTransition) return out;
    const UiButton& b = *static_cast<const UiButton*>(c->value.Get());
    size_t loads = 0;
    for (const UiAction& a : b.actions) loads += a.kind == UiActionKind::LoadScene ? 1 : 0;
    for (size_t i = 0; i < b.actions.size(); ++i) {
        const UiAction& a = b.actions[i];
        if (a.kind != UiActionKind::LoadScene) continue;
        editor::w::Action row;
        row.label = loads > 1 ? editor::TrF(L"{} 番目の動作の演出を試し見", i + 1) : editor::Tr(L"演出を試し見 (ゲームビュー)");
        if (!a.ownTransition) row.label += editor::Tr(L" (ゲームの既定)");
        const auto preview = fh.previewTransition;
        const std::optional<game_production::SceneTransition> how = a.ownTransition ? std::optional(a.transition) : std::nullopt;
        row.run = [preview, how] { preview(how ? &*how : nullptr); };
        out.push_back(std::move(row));
    }
    return out;
}
std::wstring ButtonFixLabel() { return editor::Tr(L"シーンの切り替え"); }

// デバッグ ▸ ゲーム UI: どのボタンが、どのウィンドウで、キーかマウスで選ばれているか。
void UiLines(const game_production::DebugContext& ctx, std::vector<game_production::DebugInfoLine>& out) {
    const auto* ui = ctx.playing && ctx.world && ctx.world->services ? dynamic_cast<const UiService*>(ctx.world->services->Find(kUiServiceName)) : nullptr;
    if (!ui || !ctx.scene) {
        out.push_back({L"", editor::Tr(L"Play 中に、選んでいるボタンが出ます")});
        return;
    }
    const UiFocus& s = ui->State();
    auto name = [&](int id) -> std::wstring {
        const game_production::SceneEntity* e = id ? ctx.scene->Find(id) : nullptr;
        return e ? Utf8ToWide(e->data.name) : editor::Tr(L"(なし)");
    };
    out.push_back({editor::Tr(L"選んでいるボタン"), name(s.focus), s.focus != 0});
    out.push_back({editor::Tr(L"そのボタンの窓"), name(s.window)});
    out.push_back({editor::Tr(L"操作"), s.keyboard ? editor::Tr(L"キー ・ パッド (選んだボタンを見せる)") : editor::Tr(L"マウス")});
    out.push_back({editor::Tr(L"出ている窓"), editor::TrF(L"{} 個 (戻るで閉じられるもの {} 個)", s.shown.size(), s.visits.size())});
    out.push_back({editor::Tr(L"文字を打っている欄"), name(s.typing), s.typing != 0});
}

}  // namespace

void RegisterEditor(editor::PluginRegistry& registry) {
    gRegistry = &registry;
    static const game_production::DebugInfoInfo kDebug{editor::TrKey(L"ゲーム UI"), 40, game_production::DebugTab::Game, &UiLines};
    registry.Contribute(game_production::kDebugInfoPoint, kDebug);
    // ゲームのビューの上の UI (書き出したゲームは自分のものを登録する: UiScreenDraw.cpp)。
    registry.Contribute(game_production::kScreenDrawPoint, ScreenDrawPart());
    // UI ビュー: シーンとゲームの隣のタブ。
    static const game_production::ViewPanelInfo kView{"ui", TrKey(L"UI ビュー"), &CreateUiView, false, editor::HelpPage("rm_engine/game_ui/ui_view")};
    registry.Contribute(game_production::kViewPanelPoint, kView);
    // 文字の表 (docs/LANGUAGE_DIALOG.md): パネルとファイルの種類 (作成 ▸ 文字の表)。
    static const game_production::ViewPanelInfo kTextTable{"text_table", TrKey(L"文字の表"), &CreateTextTablePanel};
    registry.Contribute(game_production::kViewPanelPoint, kTextTable);
    RegisterTextTableFileType(registry);
    RegisterVideoView(registry);  // アセットのプレビュー: 動画
    // 階層の 追加 ▸ UI (キャンバスは選択の後ろに、それ以外は選択中のものの下 = そのキャンバスの中に)。
    static const game_production::CreateItemInfo kItems[] = {
        {.label = TrKey(L"キャンバス"), .folder = L"UI", .make = &MakeCanvas},
        {.label = TrKey(L"ボタン"), .folder = L"UI", .make = &MakeButton, .child = true},
        {.label = TrKey(L"文字"), .folder = L"UI", .make = &MakeText, .child = true},
        {.label = TrKey(L"画像"), .folder = L"UI", .make = &MakeImage, .child = true},
        {.label = TrKey(L"バー"), .folder = L"UI", .make = &MakeBar, .child = true},
        {.label = TrKey(L"入力欄"), .folder = L"UI", .make = &MakeInput, .child = true},
        {.label = TrKey(L"スライダー"), .folder = L"UI", .make = &MakeSlider, .child = true},
        {.label = TrKey(L"トグル"), .folder = L"UI", .make = &MakeToggle, .child = true},
        {.label = TrKey(L"スクロール"), .folder = L"UI", .make = &MakeScroll, .child = true},
        {.label = TrKey(L"画面のキーボード"), .folder = L"UI", .make = &MakeKeyboard, .child = true},
    };
    for (const auto& item : kItems) registry.Contribute(game_production::kCreateItemPoint, item);
    // 階層に出すそれらの絵。
    static const game_production::ComponentLook kLooks[] = {
        {.type = &reflect::TypeOf<UiCanvas>, .icon = "square"},
        {.type = &reflect::TypeOf<UiImage>, .icon = "image"},
        {.type = &reflect::TypeOf<UiRect>, .adjust = &KeepPlace},
        {.type = &reflect::TypeOf<UiButton>, .fixes = &ButtonFixes, .fixLabel = &ButtonFixLabel},
    };
    for (const auto& look : kLooks) registry.Contribute(game_production::kComponentLookPoint, look);
}

}  // namespace rm::game_ui
