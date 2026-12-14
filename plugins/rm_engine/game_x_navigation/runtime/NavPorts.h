#pragma once
// ゲーム制作 × ナビゲーション - ほかのプラグインに開く口 (設計 docs/NAVIGATION.md 4-3)。
//
//   rm_engine.game_x_navigation.source  焼く物を差し出す (ナビ × 3D: メッシュ・ナビ × 物理: 動かないコライダー・
//                                       地形 × ナビ: 地形の三角形と木の幹 / タイルマップ × ナビ)
//   rm_engine.game_x_navigation.mover   動く者を動かす道を差し出す (ナビ × 物理: キャラクターの PhysicsWorld::Move・
//                                       ナビ × アニメーション: ルートモーションで動く物は、ナビが位置を書かない)
//   rm_engine.game_x_navigation.body    体の形を持つ物 (ナビ × 物理: キャラクターの半径・高さ・坂・段差)。型と違えば
//                                       インスペクターに印と「キャラクターに合わせる」(憲法 2: 値を持つのは型だけ)
//                                       source は動く床も差し出せる (道 × ナビ: 横から見るナビが乗る。18-4)
//   rm_engine.game_x_navigation.grid    マス目のゲームの「このマスは通れるか・費用は」(タイルマップ × ナビ)。部品
//                                       「マス目の動く者」とスクリプトの rm::NavGrid が使う
//
//   // つなぎのランタイムの部分 (runtime/Register.cpp) で:
//   static const game_x_navigation::NavSourceInfo kMeshes{"meshes", "メッシュ", "3d", &CollectMeshes, &MeshPrint};
//   registry.Contribute(game_x_navigation::kNavSourcePoint, kMeshes);
//
// **キャラクターの Move を呼ぶのは 1 人だけ**: 動く者を物理のキャラクターで歩かせるのは mover の持ち主だけ。
// ルートモーション (docs/ANIMATION.md 段階 5) もキャラクターを動かすので、同じ物を 2 つが動かさないように、
// ナビの動く者が付いた物では、ナビが道を決めて mover が動かす (ルートモーションは「動いた分」をナビへ返す: 段階 7)。

#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/navigation/runtime/NavTypes.h"
#include "rm_engine/space2d/runtime/Transform2D.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <memory>
#include <stop_token>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace rm::game_x_navigation {

// エンティティのワールド行列 (3D の Transform を持つ物と、その下の物。持たない物は親のもの)。
using Worlds = std::unordered_map<int, space3d::Mat4>;

// 焼く物 1 つ: ワールドの三角形 (表はエンジンの決まり: 外から見て反時計回り)。どのエンティティのものか。
// 2D の焼く物 (space "2d") は `polygons`: 平面の上の壁 (X, Y。凸でなくてよい)。
// `areas` (省略可): 三角形ごとのエリアの番号 (indices の 3 つごとに 1 つ。navigation::kAreaNormal / 1..62 / kAreaNone)。
// 空: 全部ふつう。物の部品「ナビの形」がエリアを決めるときは、そちらが勝つ。
struct NavShape {
    int entity = 0;
    std::vector<Vec3> points;
    std::vector<uint32_t> indices;
    std::vector<std::vector<Vec2>> polygons;
    std::vector<uint8_t> areas;
    // 省略可: `polygons` ごとの片側だけの向き (すり抜け床の受け止める側。平面の x, y)。(0, 0) か足りない分: 固い。
    // 見るのは横から見るナビだけ (docs/NAVIGATION.md 18 章)。
    std::vector<Vec2> oneWayUps;
    // 省略可: はしご (平面の多角形。タイルのタグ「はしご」)。見るのは横から見るナビだけ (18-2)。
    std::vector<std::vector<Vec2>> ladders;
};

// 動く床 1 つ (横から見るナビ。docs/NAVIGATION.md 18-4)。上の面は向きを変えずに動く前提。
struct NavPlatform {
    int entity = 0;
    std::vector<Vec2> track;  // 上の面の真ん中が通る所 (ワールドの平面。道に沿って細かく、道の順に)
    bool closed = false;      // 輪 (最後から最初へもつながる)
    float half = 0.5f;        // 上の面の半分の幅
    Vec2 top{0, 0};           // 物の原点 (Transform 2D の位置) から上の面の真ん中まで
    bool ride = true;         // 横の動く者が乗れる (乗れない床も足場には入れない: 動く物)
};

// 焼く物を集めるときに渡すもの (作業スレッドで: UI スレッドで写したシーンだけを読む)。
// `worlds` は 2D の物 (Transform 2D) も持つ: 平面の (x, y) がワールドの (x, 0, y) になる行列 (NavScene.h)。
struct NavSourceContext {
    const game_production::Scene& scene;
    const Worlds& worlds;
    navigation::NavBounds bounds;                         // この箱に触れる物だけでよい (ワールド)
    const game_production::AssetAccess* assets = nullptr;  // モデルのファイル (null: 読めない)
    std::stop_token stop;
    const void* held = nullptr;  // その口の hold が UI スレッドで写した物 (hold の無い口: null)
};

inline constexpr char kNavSourcePoint[] = "rm_engine.game_x_navigation.source";
struct NavSourceInfo {
    // 部品「ナビメッシュ」の欄で切り替えるときの名前: "meshes" / "colliders" (その名前の bool の欄。無い名前はいつも焼く)。
    const char* id = "";
    const char* name = "";  // UTF-8・日本語 (エディターが訳す)
    const char* space = "3d";
    void (*collect)(const NavSourceContext& ctx, std::vector<NavShape>& out) = nullptr;
    // 形の指紋に足す (焼き直しが要るか: 「古い」の印)。読む部品の値・ワールドの位置・モデルのファイルの日付。
    // 軽く (ファイルを読まない)。UI スレッドで呼ぶ。`skip` のエンティティ (焼かない物: 切ってある・動く・「入れない」) は
    // 入れない (動く者が動くたびに「古い」にならないように)。
    void (*fingerprint)(const game_production::Scene& scene, const Worlds& worlds, const game_production::AssetAccess* assets,
                        const std::unordered_set<int>& skip, navigation::Hasher& h) = nullptr;
    // 省略可: このエンティティは動く (焼かない: よける相手か障害物にする)。物理の剛体・キャラクター。
    bool (*moves)(const game_production::SceneEntity& e) = nullptr;
    // 省略可: シーンの外にあって作業スレッドでは読めない物 (地形の置き場の区画) を、UI スレッドで写す。collect は
    // ctx.held でそれを読む。写しは軽く (変えない区画の shared_ptr を持つだけ。コピーしない)。null の答え: 何も無い。
    // 呼ぶのは焼く人 (エディター: 焼き始める前に UI スレッドで。ゲームの中: 集める前に同じスレッドで)。
    std::shared_ptr<const void> (*hold)(const game_production::Scene& scene, const game_production::AssetAccess* assets) = nullptr;
    // 省略可: 動く床 (横から見るナビだけが見る。道 × ナビ)。その床は `moves` でも答える (固い物として入れない)。
    void (*platforms)(const game_production::Scene& scene, const Worlds& worlds, std::vector<NavPlatform>& out) = nullptr;
    // 省略可: その動く床は今動いているか (止まった・まだ動き出していない: false。待っても来ないので、横の動く者は別の道を探す)。
    // この口の床でない: true。
    bool (*platformMoving)(game_production::Scene& scene, int entity) = nullptr;
    // 省略可: ゲームの中で、前に聞いたときから変わった所 (ワールドの箱) を `out` に足す (地形: スクリプトが変えた区画)。
    // `state` はこの口の覚え (聞き手が持つ。最初は空)。最初に呼ばれたときは今を覚えるだけ。変わった所を箱で言えない
    // (大きさ・層・場所が変わった・地形が増えた / 減った): true。この口の物が変わると、ナビメッシュの「ゲームの中で焼き直す」が
    // 切ってあっても、変わった区画だけを、そのまわりだけを集めて焼き直す (docs/TERRAIN.md 12 章)。ゲームの中の焼き直しの
    // 指紋 (fingerprint) は、初めの 1 回のあとはこの口を入れない (変わったかはこちらで見る: 広い地形の指紋は重い)。
    bool (*changes)(const game_production::Scene& scene, const game_production::AssetAccess* assets, std::shared_ptr<void>& state,
                    std::vector<navigation::NavBounds>& out) = nullptr;
};

inline constexpr char kNavMoverPoint[] = "rm_engine.game_x_navigation.mover";
struct NavMoverInfo {
    bool (*owns)(game_production::Scene& scene, int entity) = nullptr;                 // この物はこの道で動かす
    void (*move)(game_production::Scene& scene, int entity, Vec3 velocity) = nullptr;  // 望む速さ (横だけ。次の指示まで)
    // 何人もが持ち主と言うときは、小さいほうが動かす (ルートモーション -10 → キャラクター 0)。
    int order = 0;
    // 向きもこの道が回す (ルートモーション)。false: ナビが Transform の Y を回す (キャラクターは回転を持たない)。
    bool turns = false;
    // 初めてこの道で動かすときにコンソールへ 1 回 (UTF-8・日本語。{} はエンティティの名前)。null: 何も言わない。
    const char* note = nullptr;
};

// 体の形 (半径・高さ・登れる坂・登れる段差。長さは m、坂は度)。
struct NavBody {
    float radius = 0, height = 0, maxSlope = 0, stepHeight = 0;
};
inline constexpr char kNavBodyPoint[] = "rm_engine.game_x_navigation.body";
struct NavBodyInfo {
    const char* name = "";  // 体の持ち主の部品の名前 (UTF-8・日本語: "キャラクター")
    bool (*bodyOf)(const game_production::Scene& scene, int entity, NavBody& out) = nullptr;  // false: 持たない
};

// マス目 1 つ分 (タイルマップのグリッド 1 つ)。マスの (x, y) は平面の上: 左下の角が `toWorld` * (x * cell, y * cell)。
struct NavGridData {
    int key = 0;                     // 持ち主 (グリッドのエンティティ)
    space2d::Mat3 toWorld;           // グリッドの平面 -> ワールドの平面
    Vec2 cell{1, 1};                 // マスの大きさ
    int x0 = 0, y0 = 0, width = 0, height = 0;  // 範囲 (マス)
    std::vector<float> cost;         // 下の行から左から右へ (width * height)。0: 通れない
    float Cost(int x, int y) const {
        const int i = x - x0, j = y - y0;
        return i >= 0 && j >= 0 && i < width && j < height ? cost[static_cast<size_t>(j) * static_cast<size_t>(width) + static_cast<size_t>(i)] : 0.f;
    }
};

inline constexpr char kNavGridPoint[] = "rm_engine.game_x_navigation.grid";
struct NavGridInfo {
    const char* name = "";  // UTF-8・日本語 ("タイルマップ")
    // `worlds` は NavScene.h の WorldsOf。`assets`: タイルセットなど。
    void (*collect)(const game_production::Scene& scene, const Worlds& worlds, const game_production::AssetAccess* assets,
                    std::vector<NavGridData>& out) = nullptr;
    // 中身が変わったかの指紋 (毎刻み呼ぶので軽く)。
    uint64_t (*version)(const game_production::Scene& scene, const Worlds& worlds) = nullptr;
};

}  // namespace rm::game_x_navigation
