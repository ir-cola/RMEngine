#include "rm_engine/game_dialog/editor/Connector.h"

#include "editor/assets/AssetFileType.h"
#include "editor/lang/Lang.h"
#include "rm_engine/game_dialog/editor/DialogPanel.h"
#include "rm_engine/game_dialog/runtime/Dialog.h"
#include "rm_engine/game_dialog/runtime/DialogBox.h"
#include "rm_engine/game_production/editor/SceneView.h"
#include "rm_engine/game_ui/runtime/UiComponents.h"

namespace rm::game_dialog {

namespace {

using editor::TrKey;
using editor::TrU8;
using editor::TrU8F;
using game_production::Scene;
using namespace game_ui;

template <class T>
T* Add(Scene& scene, int id) {
    return game_production::AddComponentTo<T>(scene, id);
}

// 新しい会話のファイル: 見本の 3 行 (話す・選ぶ・終わる。どう書くかが分かるように)。
std::string Fresh() {
    Dialog d;
    DialogSpeaker rim;
    rim.id = "rim";
    SetTextFor(rim.name, "ja", "りむ");
    SetTextFor(rim.name, "en", "Rim");
    d.speakers.push_back(std::move(rim));
    DialogLine say;
    say.speaker = "rim";
    SetTextFor(say.text, "ja", "こんにちは!");
    SetTextFor(say.text, "en", "Hello!");
    d.lines.push_back(std::move(say));
    DialogLine choice;
    choice.kind = DialogLineKind::Choice;
    for (const auto& [ja, en] : {std::pair{"はい", "Yes"}, std::pair{"いいえ", "No"}}) {
        DialogOption o;
        SetTextFor(o.text, "ja", ja);
        SetTextFor(o.text, "en", en);
        choice.options.push_back(std::move(o));
    }
    d.lines.push_back(std::move(choice));
    DialogLine end;
    end.kind = DialogLineKind::End;
    d.lines.push_back(std::move(end));
    return WriteDialog(d);
}

int MakeLabel(Scene& scene, int parent, const std::string& name, UiAnchor anchor, Vec2 position, Vec2 size, const std::string& text, float fontSize,
              UiAlignX alignX, UiAlignY alignY) {
    const int id = scene.Create(name, parent);
    if (UiRect* r = Add<UiRect>(scene, id)) {
        r->anchor = anchor;
        r->position = position;
        r->size = size;
    }
    if (UiText* t = Add<UiText>(scene, id)) {
        t->text = text;
        t->size = fontSize;
        t->alignX = alignX;
        t->alignY = alignY;
    }
    return id;
}

// 追加 ▸ UI ▸ 会話の窓: キャンバス (会話の窓の部品つき。最初は隠す: 会話が始まると出る) と、下の枠・名前・文・顔・次への印・選択肢 3 つ。
int MakeDialogWindow(Scene& scene, int parent, size_t index) {
    const int canvas = scene.Create(TrU8("会話の窓"), parent, index);
    if (UiCanvas* cv = Add<UiCanvas>(scene, canvas)) cv->order = 10;  // ほかの UI より手前
    DialogBox* box = Add<DialogBox>(scene, canvas);
    // 下の枠。
    const int frame = scene.Create(TrU8("枠"), canvas);
    if (UiRect* r = Add<UiRect>(scene, frame)) {
        r->anchor = UiAnchor::StretchBottom;
        r->position = {0, -40};
        r->size = {-160, 300};
    }
    if (UiImage* i = Add<UiImage>(scene, frame)) i->color = {0.05f, 0.06f, 0.1f, 0.85f};
    const int face = scene.Create(TrU8("顔"), frame);
    if (UiRect* r = Add<UiRect>(scene, face)) {
        r->anchor = UiAnchor::Left;
        r->position = {150, 0};
        r->size = {240, 240};
    }
    Add<UiImage>(scene, face);
    const int name = MakeLabel(scene, frame, TrU8("名前"), UiAnchor::TopLeft, {460, 40}, {520, 48}, TrU8("名前"), 34, UiAlignX::Left, UiAlignY::Middle);
    const int body = MakeLabel(scene, frame, TrU8("文"), UiAnchor::Stretch, {150, 25}, {-340, -110}, TrU8("ここに会話の文が出ます"), 38, UiAlignX::Left,
                               UiAlignY::Top);
    const int next = MakeLabel(scene, frame, TrU8("次への印"), UiAnchor::BottomRight, {-50, -36}, {48, 48}, "▼", 30, UiAlignX::Center, UiAlignY::Middle);
    // 選択肢: 右の上に縦に 3 つ (要るだけ出る)。
    std::vector<EntityRef> choices;
    for (int k = 0; k < 3; ++k) {
        const int b = scene.Create(TrU8F("選択肢 {}", k + 1), canvas);
        if (UiRect* r = Add<UiRect>(scene, b)) {
            r->anchor = UiAnchor::Right;
            r->position = {-260, -200.f + 110.f * static_cast<float>(k)};
            r->size = {440, 90};
        }
        if (UiImage* i = Add<UiImage>(scene, b)) i->color = {0.22f, 0.42f, 0.85f, 1};
        Add<UiButton>(scene, b);
        MakeLabel(scene, b, TrU8("文字"), UiAnchor::Stretch, {0, 0}, {0, 0}, TrU8F("選択肢 {}", k + 1), 32, UiAlignX::Center, UiAlignY::Middle);
        if (game_production::SceneEntity* e = scene.Find(b)) e->data.active = false;
        choices.push_back(EntityRef{static_cast<uint64_t>(b)});
    }
    if (box) {
        box->nameText = {static_cast<uint64_t>(name)};
        box->bodyText = {static_cast<uint64_t>(body)};
        box->faceImage = {static_cast<uint64_t>(face)};
        box->nextMark = {static_cast<uint64_t>(next)};
        box->choices = std::move(choices);
    }
    if (game_production::SceneEntity* e = scene.Find(canvas)) e->data.active = false;  // 会話が始まると出る
    return canvas;
}

}  // namespace

void RegisterEditor(editor::PluginRegistry& registry) {
    static const editor::AssetFileType kFile{
        .extension = kDialogExtension,
        .kind = kDialogKind,
        .type = &reflect::TypeOf<DialogFile>,
        .label = TrKey(L"会話"),
        .newName = TrKey(L"新しい会話"),
        .folder = "Dialogs",
        .note = TrKey(L"行はパネル「会話」で書きます。顔の画像はここ (話す人・話す の行) で選びます"),
        .fresh = &Fresh,
    };
    registry.Contribute(editor::kAssetFileTypePoint, kFile);
    static const game_production::ViewPanelInfo kPanel{"dialog", TrKey(L"会話"), &CreateDialogPanel};
    registry.Contribute(game_production::kViewPanelPoint, kPanel);
    static const game_production::CreateItemInfo kWindow{.label = TrKey(L"会話の窓"), .folder = L"UI", .make = &MakeDialogWindow};
    registry.Contribute(game_production::kCreateItemPoint, kWindow);
}

}  // namespace rm::game_dialog
