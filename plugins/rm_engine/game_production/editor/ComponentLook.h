#pragma once
// エディターが部品の型をどう見せるか。部品のエディター側の部分 (型そのものと、ゲームにとっての
// 意味はランタイム側のもの: ComponentInfo, runtime/Components.h)。型を出すプラグインが
// RegisterEditor から出す (文字は Tr を通す。ゲームには Tr がない):
//
//   static const game_production::ComponentLook kTransformLook{.type = &reflect::TypeOf<space3d::Transform>,
//       .derivedType = ..., .derive = ..., .underive = ..., .ownLabel = TrKey(L"ローカル"), .derivedLabel = TrKey(L"ワールド"), .icon = "cube"};
//   registry.Contribute(game_production::kComponentLookPoint, kTransformLook);
//
// 見た目のない型はそのまま素朴に表示する (階層の「object」の絵、自分の値だけ)。

#include "core/reflect/Data.h"
#include "editor/inspector/Inspector.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <span>
#include <vector>

namespace rm::editor {
class SoftwareHost;
}

namespace rm::game_production {

class Scene;
struct GameSettings;
struct SceneTransition;

// PluginRegistry の口: 項目は ComponentLook (static)。
inline constexpr char kComponentLookPoint[] = "rm_engine.game_production.component_look";

// ComponentLook::fixes の行ができること (行にコピーして持たせる: 行はメニューが閉じた後に動く)。
struct ComponentFixHost {
    editor::SoftwareHost* host = nullptr;
    // 開いているシーン (部品も、シーンの設定も) を `change` で変える。Undo は `label` (UTF-8・日本語) の 1 件。
    std::function<void(std::string label, std::function<void(Scene& scene)> change)> edit;
    // シーンの切り替えの演出を、Play せずにゲームビューで流す (null: ゲームの設定の既定の演出)。
    std::function<void(const SceneTransition* how)> previewTransition;
};

// ComponentLook::panel が描くたびに受け取るもの (2026-12-08。道に沿って動くの試し見)。
struct ComponentPanelHost {
    editor::SoftwareHost* host = nullptr;
    // 編集しているシーン (panel は Play 中は呼ばれない)。直に書き換えてよいのは試し見 (hold) の間だけ。
    Scene* scene = nullptr;
    // 試し見: Undo に積まず、未保存にもしない一時の書き換え。hold(restore) が番号を返し、その後はシーンを直に書き換えて
    // よい。ゲーム制作は、選んだ物が変わった・Play を始める・履歴が動いた (Undo / Redo / 編集)・シーンの形を変える前に
    // restore(シーン) を 1 回呼んで忘れる (シーンを開き直すときは呼ばずに忘れる)。保存は、restore を当てた写しを書く
    // (試し見は続く)。持てる試し見は 1 つ: 新しい hold は前のものを戻す。restore は、自分が書いたままの値だけを戻すこと
    // (試し見の間にほかの所が変えた値は残す)。
    std::function<uint64_t(std::function<void(Scene& scene)> restore)> hold;
    std::function<bool(uint64_t id)> holding;  // その試し見がまだ続いている
    std::function<void(uint64_t id)> release;  // その試し見を戻して忘れる (もう無ければ何もしない)
    size_t nth = 0;  // その物の同じ型の部品の何番目の段か (ComponentLook::panelEach のときだけ 0 以外)
};

struct ComponentLook {
    const reflect::TypeDesc& (*type)();  // 対象の部品の型
    // 省略可: 子の部品を見せる 2 つ目の方法 - その部品と、親すべての同じ部品から求めた値 (ワールドでの
    // Transform など)。インスペクターは欄の上に ownLabel / derivedLabel の切り替えを置く (子のときだけ。
    // 最上位では両方同じ)。始めは自分の値で見せる (ゲーム制作はその意味を知らない)。5 つ全部か、なしか。
    //   derive:   `chain` = 一番上の親の値が先頭、このエンティティの値が最後 (部品のない親は
    //             飛ばす) -> `out` (derivedType() の値)。
    //   underive: ユーザーが打った求めた値 -> `component` (chain の最後のコピー。それを
    //             求めるように変えたもの)。
    const reflect::TypeDesc& (*derivedType)() = nullptr;
    void (*derive)(std::span<const void* const> chain, void* out) = nullptr;
    void (*underive)(std::span<const void* const> chain, const void* derived, void* component) = nullptr;
    const wchar_t* ownLabel = nullptr;      // 例: ローカル (TrKey の文字列: 見せるときに訳す)
    const wchar_t* derivedLabel = nullptr;  // e.g. ワールド
    // この部品を持つエンティティの階層での絵 (核が知っている名前: "cube")。複数の部品が持つときは、
    // エンティティの部品の最後のものが勝つ。なければ "object"。
    const char* icon = nullptr;
    // 省略可: インスペクターで打つ部品の欄 (1 つのエンティティの、自分の値)。`after` はその欄を変えた
    // 部品、`before` は変える前のもの。プラグインは他の欄も、つじつまが合うように変えてよい (UI の配置:
    // 新しいアンカーでも物は画面の同じ所にある)。変わったものはすべて 1 つの Undo になる。`scene` は
    // 編集の前のもの。
    void (*adjust)(const Scene& scene, const GameSettings& settings, int entity, const reflect::FieldPath& path, const void* before,
                   void* after) = nullptr;
    // 省略可: 文字の欄の選択肢 (インスペクターがドロップダウンにする: inspector::Block::choices)。エンティティ
    // `entity` (`scene` は見せているもの: Play 中は動いているコピー) のこの部品の欄 `path` に、今選べる値を
    // 返す (アニメーター: 同じエンティティのモデルのクリップの名前)。nullopt: ふつうの文字の欄。
    // インスペクターを描くたびに呼ぶので、重いもの (ファイルを読む) は自分で覚えておく。
    std::optional<std::vector<editor::inspector::Choice>> (*choices)(editor::SoftwareHost& host, const Scene& scene, int entity,
                                                                    const reflect::FieldPath& path) = nullptr;

    // 省略可: ブロックの見出しの下に足す印 (ナビの動く者: 「キャラクターと体の形が違います」)。空: 何も足さない。描くたびに呼ぶ。
    std::wstring (*note)(editor::SoftwareHost& host, const Scene& scene, int entity) = nullptr;
    // 省略可: 欄の上の 1 行の「直す」(fixLabel() という名前の行と、これらのドロップダウン: 「キャラクターに合わせる」)。
    // 行は host.edit でシーン (と設定) を変える = Undo の 1 件。空: 行なし。Play 中は出さない。
    std::vector<editor::w::Action> (*fixes)(const ComponentFixHost& host, const Scene& scene, int entity) = nullptr;
    std::wstring (*fixLabel)() = nullptr;
    // 省略可: その部品の欄の下に、自分で描く段 (見出しは panelTitle: TrKey の文字列。道に沿って動く: 試し見のつまみと ▶)。
    // `width` に対する高さと、その四角に描くもの。Play 中と、複数を選んでいるときは出さない。編集は自分で Undo に積む。
    const wchar_t* panelTitle = nullptr;
    float (*panelHeight)(ui::Context& c, float width) = nullptr;
    void (*panel)(ui::Context& c, const ui::Rect& r, const ComponentPanelHost& host, int entity) = nullptr;
    // true: 同じ型の部品が 2 つ以上あるとき、それぞれの欄の下に段を出す (host.nth がその番号。関節: 今の位置から決める)。
    // false: 最初の部品の下にだけ。
    bool panelEach = false;
    // 省略可: ヘルプのページの ID (editor::HelpPage("rm_engine/tween/motion"))。インスペクターのかたまりの ⋮ に「ヘルプ」。
    const char* help = nullptr;

    bool HasDerived() const { return derivedType && derive && underive && ownLabel && derivedLabel; }
};

}  // namespace rm::game_production
