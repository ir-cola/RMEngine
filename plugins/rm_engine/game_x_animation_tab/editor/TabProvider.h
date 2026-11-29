#pragma once
// アニメーション タブ (ゲーム制作 × アニメーション タブ) が、選んだエンティティのアニメーターを尋ねる口 (docs/ANIMATION.md
// 7-4・6 章の 20)。タブは状態とルール (.rmanim) だけを知り、部品・クリップ・プレビューは 3D (game_x_animation) と
// 2D (game_x_animation2d) のエディターの部分が答える。だからタブに 3D のコードは無く、2D だけのゲームに 3D は入らない。
//
//   static const game_x_animation_tab::TabProvider kTab{...};
//   registry.Contribute(game_x_animation_tab::kTabProviderPoint, kTab);

#include "base/Ref.h"
#include "rm_engine/animation/runtime/RulesRun.h"
#include "rm_engine/game_production/editor/SceneView.h"
#include "ui/Context.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace rm::game_x_animation_tab {

inline constexpr char kTabProviderPoint[] = "rm_engine.game_x_animation_tab.target";

// 選んだエンティティのアニメーター。
struct TabTarget {
    int entity = 0;
    std::string name;                        // エンティティの名前 (新しい .rmanim の名前に)
    AssetRef rules;                          // 部品の「状態とルール」
    animation::RulesRun* run = nullptr;      // Play 中のゲームの再生 (無い: null)
};

// Play 中・プレビュー中の重ねるレイヤー 1 つ。
struct TabLayer {
    const animation::StateRun* run = nullptr;
    float weight = 1;
};

// マスクの ▾ の骨の木の 1 行 (親が先)。
struct TabBone {
    std::string name;
    int parent = -1;  // この並びの番号 (-1: 根)
    int depth = 0;
};

// タブの中のプレビュー (止まっていても自分の再生で同じルールを動かす)。
class TabPreviewer {
public:
    virtual ~TabPreviewer() = default;
    // `rules`: タブが解いた状態とルール (変わったら始めから)。`live`: Play 中のゲームの再生 (止まっているときは null)。
    virtual void Draw(ui::Context& c, const ui::Rect& r, game_production::SceneViewHost& host, int entity,
                      const std::shared_ptr<const animation::CompiledController>& rules, animation::RulesRun* live) = 0;
    // 止まっているときの再生 (読んで動いているもの。まだ無い: null)。
    virtual animation::RulesRun* Run() = 0;
    // 帯の文の後ろに足すもの (動きの速さなど)。空でよい。
    virtual std::wstring Extra() const { return {}; }
};

struct TabProvider {
    // 選んだ物の中から、この種類のアニメーターを持つ最初のもの。
    std::optional<TabTarget> (*find)(const game_production::SceneViewHost& host) = nullptr;
    // その状態の中の割合 (0..1)。`run` はこの口の find / Previewer::Run が返したもの。
    float (*fraction)(const game_production::SceneViewHost& host, int entity, const animation::RulesRun& run) = nullptr;
    // そのアニメーターが流せるクリップの名前 (状態の ▾・新しい .rmanim)。
    std::vector<std::string> (*clipNames)(game_production::SceneViewHost& host, int entity) = nullptr;
    // 部品の「状態とルール」に入れる (Undo の 1 件)。
    void (*setRules)(game_production::SceneViewHost& host, int entity, const AssetRef& rules) = nullptr;
    // 重ねるレイヤーの今 (null: レイヤーを持たない種類 - タブはレイヤーの欄を出さない)。
    std::vector<TabLayer> (*layers)(const animation::RulesRun& run) = nullptr;
    // マスクの骨の木 (null: 無し)。
    std::vector<TabBone> (*bones)(game_production::SceneViewHost& host, int entity) = nullptr;
    // タブの中のプレビュー (null: 無し)。
    std::unique_ptr<TabPreviewer> (*preview)() = nullptr;
    bool fades = true;  // ルールの「フェード (秒)」を使う (2D は使わない)
};

}  // namespace rm::game_x_animation_tab
