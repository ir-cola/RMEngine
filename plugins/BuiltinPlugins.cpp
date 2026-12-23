// この exe に組み込むプラグイン (静的リンク: 設計 RME_PLATFORM 10 (a))。
//
// すべてのプラグインを知っている唯一のファイル。核は BuiltinPlugins() を宣言するだけで、
// プラグインを include しない。エディターの部分を持つプラグインがすべてここに並んでいるかは
// tools/check_layers.ps1 が調べる。
// 登録するものが何もないプラグイン (2D 空間: そのランタイムと、ほかのプラグインのエディターの
// ためのライブラリでしかないエディターの部分 - ギズモ。ファイルだけのテーマ集) もここに並べる。
// RegisterEditor は持たない - ほかと同じようにインストールでき、requires にも書ける。
// (3D 空間のエディターの部分もほぼライブラリで、登録するのは 3D モデルのサムネイルだけ。)
// 順番は関係ない: ローダーが requires を先に有効にする。

#include "editor/plugin/Software.h"
#include "rm_engine/animation/editor/Register.h"
#include "rm_engine/animation/runtime/Id.h"
#include "rm_engine/animation3d/editor/Register.h"
#include "rm_engine/animation3d/runtime/Id.h"
#include "rm_engine/audio/editor/Preview.h"
#include "rm_engine/audio/runtime/Id.h"
#include "rm_engine/particles/runtime/Id.h"
#include "rm_engine/game_x_particles/editor/Connector.h"
#include "rm_engine/game_x_particles/runtime/Id.h"
#include "rm_engine/effects/runtime/Id.h"
#include "rm_engine/game_x_effects/editor/Connector.h"
#include "rm_engine/game_x_effects/runtime/Id.h"
#include "rm_engine/particles_x_physics/runtime/Id.h"
#include "rm_engine/particles_x_2d/editor/Connector.h"
#include "rm_engine/particles_x_2d/runtime/Id.h"
#include "rm_engine/animation_x_physics/editor/Register.h"
#include "rm_engine/animation_x_physics/runtime/Id.h"
#include "rm_engine/audio_x_physics/runtime/Id.h"
#include "rm_engine/easy_controls/runtime/Id.h"
#include "rm_engine/easy_controls_x_3d/runtime/Id.h"
#include "rm_engine/easy_controls_x_2d/runtime/Id.h"
#include "rm_engine/tween/runtime/Id.h"
#include "rm_engine/tween_x_2d/runtime/Id.h"
#include "rm_engine/pixel_art/runtime/Id.h"
#include "rm_engine/pixel_art_x_2d/editor/Connector.h"
#include "rm_engine/pixel_art_x_2d/runtime/Id.h"
#include "rm_engine/tween_x_3d/runtime/Id.h"
#include "rm_engine/tween_x_physics/runtime/Id.h"
#include "rm_engine/timeline/editor/Register.h"
#include "rm_engine/timeline/runtime/Id.h"
#include "rm_engine/paths/editor/Register.h"
#include "rm_engine/paths/runtime/Id.h"
#include "rm_engine/path_x_2d/editor/Connector.h"
#include "rm_engine/path_x_2d/runtime/Id.h"
#include "rm_engine/path_x_3d/editor/Connector.h"
#include "rm_engine/path_x_3d/runtime/Id.h"
#include "rm_engine/path_x_navigation/runtime/Id.h"
#include "rm_engine/path_x_physics/runtime/Id.h"
#include "rm_engine/weather/editor/Register.h"
#include "rm_engine/weather/runtime/Id.h"
#include "rm_engine/weather_x_physics/runtime/Id.h"
#include "rm_engine/climate/editor/Register.h"
#include "rm_engine/climate/runtime/Id.h"
#include "rm_engine/weather_x_climate/editor/Register.h"
#include "rm_engine/weather_x_climate/runtime/Id.h"
#include "rm_engine/game_production/editor/GameSoftware.h"
#include "rm_engine/game_production/runtime/Id.h"
#include "rm_engine/game_x_3d/editor/Connector.h"
#include "rm_engine/game_x_3d/runtime/Id.h"
#include "rm_engine/game_x_animation/editor/Connector.h"
#include "rm_engine/game_x_animation/runtime/Id.h"
#include "rm_engine/game_x_2d/editor/Connector.h"
#include "rm_engine/game_x_animation2d/editor/Connector.h"
#include "rm_engine/game_x_animation_tab/editor/Register.h"
#include "rm_engine/game_x_animation_tab/runtime/Id.h"
#include "rm_engine/game_x_animation2d/runtime/Id.h"
#include "rm_engine/game_x_navigation/editor/Connector.h"
#include "rm_engine/game_x_navigation/runtime/Id.h"
#include "rm_engine/game_ai/editor/Connector.h"
#include "rm_engine/game_ai/runtime/Id.h"
#include "rm_engine/game_ai_x_animation/runtime/Id.h"
#include "rm_engine/navigation/runtime/Id.h"
#include "rm_engine/navigation_x_2d/editor/Register.h"
#include "rm_engine/navigation_x_2d/runtime/Id.h"
#include "rm_engine/navigation_x_3d/runtime/Id.h"
#include "rm_engine/navigation_x_animation/runtime/Id.h"
#include "rm_engine/navigation_x_physics/runtime/Id.h"
#include "rm_engine/game_x_2d/runtime/Id.h"
#include "rm_engine/game_x_terrain/editor/Connector.h"
#include "rm_engine/game_x_terrain/runtime/Id.h"
#include "rm_engine/illustration/editor/IllustSoftware.h"
#include "rm_engine/illustration/runtime/Id.h"
#include "rm_engine/terrain_x_physics/runtime/Id.h"
#include "rm_engine/terrain_x_navigation/runtime/Id.h"
#include "rm_engine/climate_x_3d/runtime/Id.h"
#include "rm_engine/terrain/runtime/Id.h"
#include "rm_engine/game_x_tilemap/editor/Connector.h"
#include "rm_engine/game_x_tilemap/runtime/Id.h"
#include "rm_engine/tilemap/editor/Register.h"
#include "rm_engine/tilemap/runtime/Id.h"
#include "rm_engine/tilemap_x_physics/editor/Register.h"
#include "rm_engine/tilemap_x_navigation/runtime/Id.h"
#include "rm_engine/tilemap_x_physics/runtime/Id.h"
#include "rm_engine/physics/editor/Connector.h"
#include "rm_engine/physics/runtime/Id.h"
#include "rm_engine/vehicles/editor/Register.h"
#include "rm_engine/vehicles/runtime/Id.h"
#include "rm_engine/vehicles_x_audio/runtime/Id.h"
#include "rm_engine/decals/editor/Register.h"
#include "rm_engine/mesh_edit/runtime/Id.h"
#include "rm_engine/game_x_mesh_edit/editor/Register.h"
#include "rm_engine/game_x_mesh_edit/runtime/Id.h"
#include "rm_engine/decals/runtime/Id.h"
#include "rm_engine/decals_x_physics/runtime/Id.h"
#include "rm_engine/genre_action3d/runtime/Id.h"
#include "rm_engine/genre_race/runtime/Id.h"
#include "rm_engine/genre_rpg/runtime/Id.h"
#include "rm_engine/genre_action/runtime/Id.h"
#include "rm_engine/genre_puzzle/runtime/Id.h"
#include "rm_engine/genre_stg/runtime/Id.h"
#include "rm_engine/game_x_audio/editor/Connector.h"
#include "rm_engine/game_x_audio/runtime/Id.h"
#include "rm_engine/accessibility/editor/Connector.h"
#include "rm_engine/accessibility/runtime/Id.h"
#include "rm_engine/accessibility_x_audio/runtime/Id.h"
#include "rm_engine/accessibility_x_dialog/runtime/Id.h"
#include "rm_engine/accessibility_x_game_ui/runtime/Id.h"
#include "rm_engine/achievements/editor/Connector.h"
#include "rm_engine/achievements/runtime/Id.h"
#include "rm_engine/debug_console/editor/Connector.h"
#include "rm_engine/debug_console/runtime/Id.h"
#include "rm_engine/game_dialog/editor/Connector.h"
#include "rm_engine/game_dialog/runtime/Id.h"
#include "rm_engine/game_ui/editor/Connector.h"
#include "rm_engine/game_ui/runtime/Id.h"
#include "rm_engine/game_ui_x_3d/editor/Connector.h"
#include "rm_engine/game_ui_x_3d/runtime/Id.h"
#include "rm_engine/space2d/runtime/Id.h"
#include "rm_engine/space3d/editor/Thumbnail.h"
#include "rm_engine/space3d/runtime/Id.h"
#include "rm_engine/theme_colors/runtime/Id.h"
#include "rm_engine/theme_explore/editor/Explore.h"
#include "rm_engine/theme_explore/runtime/Id.h"
#include "rm_engine/theme_gaming/editor/Gaming.h"
#include "rm_engine/theme_gaming/runtime/Id.h"
#include "rm_engine/theme_mycolor/editor/MyColor.h"
#include "rm_engine/theme_mycolor/runtime/Id.h"
#include "rm_engine/theme_paper/runtime/Id.h"
#include "rm_engine/theme_seasons/editor/Seasons.h"
#include "rm_engine/theme_seasons/runtime/Id.h"

namespace rm::editor {

std::span<const BuiltinPlugin> BuiltinPlugins() {
    static constexpr BuiltinPlugin kPlugins[] = {
        {game_production::kPluginId, &game_production::RegisterEditor},
        {illustration::kPluginId, &illustration::RegisterEditor},
        {audio::kPluginId, &audio::RegisterEditor},
        {particles::kPluginId, nullptr},
        {game_x_particles::kPluginId, &game_x_particles::RegisterEditor},
        {effects::kPluginId, nullptr},  // エフェクト: .rmeffect と、板・輪の形と描き方 (ゲームを知らない)
        {game_x_effects::kPluginId, &game_x_effects::RegisterEditor},  // 作成 ▸ エフェクト・タブ「エフェクト」(パーティクルの隣)・追加 ▸ エフェクト ▸ エフェクト
        {particles_x_physics::kPluginId, nullptr},
        {particles_x_2d::kPluginId, &particles_x_2d::RegisterEditor},  // パーティクルを 2D の絵にスプライトとの前後で・タブの 2D のプレビュー
        {weather::kPluginId, &weather::RegisterEditor},
        {weather_x_physics::kPluginId, nullptr},
        {climate::kPluginId, &climate::RegisterEditor},
        {weather_x_climate::kPluginId, &weather_x_climate::RegisterEditor},
        {climate_x_3d::kPluginId, nullptr},  // 気候の地図の点の地面の高さ (ゲーム制作 × 3D の ground に聞く。ランタイムだけ)
        {space3d::kPluginId, &space3d::RegisterEditor},
        {animation::kPluginId, &animation::RegisterEditor},  // 状態とルール (.rmanim) とその計算 (3D も 2D も知らない)
        {animation3d::kPluginId, &animation3d::RegisterEditor},  // 姿勢の計算 (ランタイム) と、モデルのクリップの帯 (エディター)
        {game_x_3d::kPluginId, &game_x_3d::RegisterEditor},
        {game_x_animation_tab::kPluginId, &game_x_animation_tab::RegisterEditor},  // アニメーション タブ (3D・2D が答える)
        {game_x_animation::kPluginId, &game_x_animation::RegisterEditor},
        {animation_x_physics::kPluginId, &animation_x_physics::RegisterEditor},  // ルートモーションを物理のキャラクターの速さに・ラグドール (エディター: 骨の欄・骨から作る・体の線)
        {audio_x_physics::kPluginId, nullptr},      // 音の「壁でこもる」に物理の光線で答える (ランタイムだけ)
        {space2d::kPluginId, nullptr},
        {game_x_2d::kPluginId, &game_x_2d::RegisterEditor},
        {game_x_animation2d::kPluginId, &game_x_animation2d::RegisterEditor},
        {terrain::kPluginId, nullptr},  // 地形のデータと計算 (高さ・区画のメッシュ・焼いた形。ゲーム制作を知らない)
        {game_x_terrain::kPluginId, &game_x_terrain::RegisterEditor},
        {terrain_x_physics::kPluginId, nullptr},  // 地形の区画を物理の高さの格子に (ランタイムだけ)
        {terrain_x_navigation::kPluginId, nullptr},  // 地形の三角形と木の幹をナビの焼く物に (ランタイムだけ)
        {tilemap::kPluginId, &tilemap::RegisterEditor},  // タイルセット (.rmtileset) と純粋な計算 (ゲーム制作を知らない)
        {game_x_tilemap::kPluginId, &game_x_tilemap::RegisterEditor},
        {tilemap_x_physics::kPluginId, &tilemap_x_physics::RegisterEditor},  // タイルの当たりを物理の動かない形に・当たりの線
        {physics::kPluginId, &physics::RegisterEditor},
        {vehicles::kPluginId, &vehicles::RegisterEditor},  // 乗り物: 部品「乗り物」・システム・rm::Vehicle・乗り物の操作 (エディター: タイヤの線)
        {mesh_edit::kPluginId, nullptr},  // 形の加工: 斬る・切り口のふた・穴のある多角形の三角形分割 (純粋な計算だけ)
        {game_x_mesh_edit::kPluginId, &game_x_mesh_edit::RegisterEditor},  // 部品「斬れる」「刃」・rm::Slice・かけらを消す (エディター: 刃の線・試し斬り)
        {decals::kPluginId, &decals::RegisterEditor},  // デカール: 部品「デカール」・描き手・rm::Decals (エディター: 箱の線)
        {decals_x_physics::kPluginId, nullptr},        // テンプレートのスクリプト 弾の跡を撃つ と、その見本 (ランタイムだけ)
        {genre_stg::kPluginId, nullptr},  // ジャンル: STG: テンプレートのスクリプト (自機・敵・ボス・弾・アイテム・ゲームの進行) と見本 (ランタイムだけ)
        {genre_puzzle::kPluginId, nullptr},  // ジャンルの見本: パズル (箱押し)。テンプレートのスクリプトだけ
        {genre_action::kPluginId, nullptr},  // ジャンルの見本: 横アクション (1 面と仕掛け)。テンプレートのスクリプトだけ
        {genre_rpg::kPluginId, nullptr},  // ジャンルの見本: RPG (見下ろし・成長とセーブ)。テンプレートのスクリプトだけ
        {genre_race::kPluginId, nullptr},  // ジャンルの見本: レース (3 周・CPU の車・ゴースト)。テンプレートのスクリプトだけ
        {genre_action3d::kPluginId, nullptr},  // ジャンルの見本: 3D アクション (1 エリアとボス・回復)。テンプレートのスクリプトだけ
        {vehicles_x_audio::kPluginId, nullptr},     // 部品「エンジンの音」: 音源のピッチと音量を乗り物の回転数から (ランタイムだけ)
        {easy_controls::kPluginId, nullptr},       // 簡易操作の純粋な計算 (sdk/RMEasy.h だけ)
        {easy_controls_x_3d::kPluginId, nullptr},  // テンプレートのスクリプト 簡易移動・簡易カメラ (3D。ランタイムだけ)
        {easy_controls_x_2d::kPluginId, nullptr},  // テンプレートのスクリプト 簡易移動 (横から・上から)・簡易カメラ (2D。ランタイムだけ)
        {tween::kPluginId, nullptr},               // 物の Tween: 部品「動き」・システム・rm::Tween (空間を知らない。ランタイムだけ)
        {tween_x_3d::kPluginId, nullptr},          // Tween の 3D の Transform とメッシュの色 (ランタイムだけ)
        {tween_x_2d::kPluginId, nullptr},          // Tween の Transform 2D とスプライトの色 (ランタイムだけ)
        {pixel_art::kPluginId, nullptr},           // ドット絵: 見え方の純粋な計算だけ (docs/NEXT_DESIGN.md 8-b)
        {pixel_art_x_2d::kPluginId, &pixel_art_x_2d::RegisterEditor},  // ゲームの設定「ドットの画面」・2D のゲームの絵を小さく描いて整数倍で広げる (エディター: 新しいスプライトとカメラの既定)
        {tween_x_physics::kPluginId, nullptr},     // Tween で動かす間だけ剛体をキネマティックに (ランタイムだけ)
        {timeline::kPluginId, &timeline::RegisterEditor},  // タイムライン: 作成 ▸ タイムライン・タブ「タイムライン」(下の段)
        {path::kPluginId, &path::RegisterEditor},              // 道: 部品「道」「道に沿って動く」・システム・rm::Path (エディター: 試し見)
        {path_x_3d::kPluginId, &path_x_3d::RegisterEditor},    // 道の 3D の Transform (エディター: シーンビューの線と点)
        {path_x_2d::kPluginId, &path_x_2d::RegisterEditor},    // 道の Transform 2D (エディター: シーンビューの線と点)
        {path_x_physics::kPluginId, nullptr},                  // 道で動かす間だけ剛体をキネマティックに (ランタイムだけ)
        {path_x_navigation::kPluginId, nullptr},               // 道に沿って動く床に、横から見るナビの動く者を乗せる (ランタイムだけ)
        {game_x_audio::kPluginId, &game_x_audio::RegisterEditor},
        {game_ui::kPluginId, &game_ui::RegisterEditor},
        {game_ui_x_3d::kPluginId, &game_ui_x_3d::RegisterEditor},
        {game_dialog::kPluginId, &game_dialog::RegisterEditor},  // 会話: パネル「会話」・作成 ▸ 会話・追加 ▸ UI ▸ 会話の窓
        {accessibility::kPluginId, &accessibility::RegisterEditor},  // アクセシビリティ: 遊ぶ人の設定 (options.json) の組・揺れ・動き・字幕の帯
        {accessibility_x_audio::kPluginId, nullptr},    // 遊ぶ人の音量・音の字幕 (ランタイムだけ)
        {accessibility_x_game_ui::kPluginId, nullptr},  // 遊ぶ人の文字の大きさ (ランタイムだけ)
        {accessibility_x_dialog::kPluginId, nullptr},   // 会話の行を字幕に (ランタイムだけ)
        {achievements::kPluginId, &achievements::RegisterEditor},  // 実績: 作成 ▸ 実績の一覧・パネル「実績」
        {debug_console::kPluginId, &debug_console::RegisterEditor},  // デバッグコンソール: Play 中の ` で開く・書き出しの「入れる」
        {navigation::kPluginId, nullptr},  // 焼く・道を探す (Recast / Detour を包む。3D もゲーム制作も知らない)
        {game_x_navigation::kPluginId, &game_x_navigation::RegisterEditor},
        {game_ai::kPluginId, &game_ai::RegisterEditor},  // ゲームの AI: 部品「目と耳」・シーンビューの線
        {game_ai_x_animation::kPluginId, nullptr},
        {navigation_x_3d::kPluginId, nullptr},
        {navigation_x_physics::kPluginId, nullptr},
        {navigation_x_animation::kPluginId, nullptr},
        {navigation_x_2d::kPluginId, &navigation_x_2d::RegisterEditor},
        {tilemap_x_navigation::kPluginId, nullptr},
        {theme_colors::kPluginId, nullptr},  // テーマのファイルだけ (themes/*.json)
        {theme_paper::kPluginId, nullptr},
        {theme_seasons::kPluginId, &theme_seasons::RegisterEditor},
        {theme_explore::kPluginId, &theme_explore::RegisterEditor},  // 宇宙・深海・火山 (テーマのファイルと絵)
        {theme_gaming::kPluginId, &theme_gaming::RegisterEditor},
        {theme_mycolor::kPluginId, &theme_mycolor::RegisterEditor},  // 自分で色を決めるテーマ (色の設定の画面も)
    };
    return kPlugins;
}

}  // namespace rm::editor
