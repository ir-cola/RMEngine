// RUNTIME の部分が何かを登録するプラグイン (core/RuntimeRegistry.h): ゲームが動くときに使う
// システムと部品の型。ここでは runtime/ のヘッダーしか include しないので、書き出したゲーム
// (エディター無し) もこの一覧をリンクできる。エディターのローダーも使う (各 RegisterEditor の前に)。
// エディター専用のものがここに入っていないかは tools/check_layers.ps1 が調べる。

#include "core/RuntimeRegistry.h"
#include "rm_engine/game_production/runtime/Id.h"
#include "rm_engine/game_production/runtime/Register.h"
#include "rm_engine/game_x_3d/runtime/Id.h"
#include "rm_engine/game_x_3d/runtime/Register.h"
#include "rm_engine/game_x_animation/runtime/Id.h"
#include "rm_engine/game_x_animation/runtime/Register.h"
#include "rm_engine/game_x_animation2d/runtime/Id.h"
#include "rm_engine/game_x_animation2d/runtime/Register.h"
#include "rm_engine/game_x_2d/runtime/Id.h"
#include "rm_engine/game_x_2d/runtime/Register.h"
#include "rm_engine/game_x_terrain/runtime/Id.h"
#include "rm_engine/game_x_terrain/runtime/Register.h"
#include "rm_engine/terrain_x_physics/runtime/Id.h"
#include "rm_engine/terrain_x_physics/runtime/Register.h"
#include "rm_engine/terrain_x_navigation/runtime/Id.h"
#include "rm_engine/terrain_x_navigation/runtime/Register.h"
#include "rm_engine/game_x_tilemap/runtime/Id.h"
#include "rm_engine/game_x_tilemap/runtime/Register.h"
#include "rm_engine/tilemap_x_navigation/runtime/Id.h"
#include "rm_engine/tilemap_x_navigation/runtime/Register.h"
#include "rm_engine/tilemap_x_physics/runtime/Id.h"
#include "rm_engine/tilemap_x_physics/runtime/Register.h"
#include "rm_engine/physics/runtime/Id.h"
#include "rm_engine/physics/runtime/Register.h"
#include "rm_engine/game_x_audio/runtime/Id.h"
#include "rm_engine/game_x_audio/runtime/Register.h"
#include "rm_engine/genre_stg/runtime/Id.h"
#include "rm_engine/genre_stg/runtime/Register.h"
#include "rm_engine/genre_puzzle/runtime/Id.h"
#include "rm_engine/genre_puzzle/runtime/Register.h"
#include "rm_engine/genre_action/runtime/Id.h"
#include "rm_engine/genre_action/runtime/Register.h"
#include "rm_engine/genre_rpg/runtime/Id.h"
#include "rm_engine/genre_rpg/runtime/Register.h"
#include "rm_engine/genre_race/runtime/Id.h"
#include "rm_engine/genre_race/runtime/Register.h"
#include "rm_engine/genre_action3d/runtime/Id.h"
#include "rm_engine/genre_action3d/runtime/Register.h"
#include "rm_engine/accessibility/runtime/Id.h"
#include "rm_engine/accessibility/runtime/Register.h"
#include "rm_engine/accessibility_x_audio/runtime/Id.h"
#include "rm_engine/accessibility_x_audio/runtime/Register.h"
#include "rm_engine/accessibility_x_dialog/runtime/Id.h"
#include "rm_engine/accessibility_x_dialog/runtime/Register.h"
#include "rm_engine/accessibility_x_game_ui/runtime/Id.h"
#include "rm_engine/accessibility_x_game_ui/runtime/Register.h"
#include "rm_engine/achievements/runtime/Id.h"
#include "rm_engine/achievements/runtime/Register.h"
#include "rm_engine/debug_console/runtime/Id.h"
#include "rm_engine/debug_console/runtime/Register.h"
#include "rm_engine/game_dialog/runtime/Id.h"
#include "rm_engine/game_dialog/runtime/Register.h"
#include "rm_engine/game_ui/runtime/Id.h"
#include "rm_engine/game_ui/runtime/Register.h"
#include "rm_engine/game_ui_x_3d/runtime/Id.h"
#include "rm_engine/game_ui_x_3d/runtime/Register.h"
#include "rm_engine/game_x_particles/runtime/Id.h"
#include "rm_engine/game_x_particles/runtime/Register.h"
#include "rm_engine/game_x_effects/runtime/Id.h"
#include "rm_engine/game_x_effects/runtime/Register.h"
#include "rm_engine/particles_x_physics/runtime/Id.h"
#include "rm_engine/particles_x_physics/runtime/Register.h"
#include "rm_engine/particles_x_2d/runtime/Id.h"
#include "rm_engine/particles_x_2d/runtime/Register.h"
#include "rm_engine/animation_x_physics/runtime/Id.h"
#include "rm_engine/animation_x_physics/runtime/Register.h"
#include "rm_engine/audio_x_physics/runtime/Id.h"
#include "rm_engine/audio_x_physics/runtime/Register.h"
#include "rm_engine/easy_controls_x_3d/runtime/Id.h"
#include "rm_engine/easy_controls_x_3d/runtime/Register.h"
#include "rm_engine/easy_controls_x_2d/runtime/Id.h"
#include "rm_engine/easy_controls_x_2d/runtime/Register.h"
#include "rm_engine/tween/runtime/Id.h"
#include "rm_engine/tween/runtime/Register.h"
#include "rm_engine/tween_x_2d/runtime/Id.h"
#include "rm_engine/tween_x_2d/runtime/Register.h"
#include "rm_engine/pixel_art_x_2d/runtime/Id.h"
#include "rm_engine/pixel_art_x_2d/runtime/Register.h"
#include "rm_engine/tween_x_3d/runtime/Id.h"
#include "rm_engine/tween_x_3d/runtime/Register.h"
#include "rm_engine/tween_x_physics/runtime/Id.h"
#include "rm_engine/tween_x_physics/runtime/Register.h"
#include "rm_engine/timeline/runtime/Id.h"
#include "rm_engine/timeline/runtime/Register.h"
#include "rm_engine/paths/runtime/Id.h"
#include "rm_engine/paths/runtime/Register.h"
#include "rm_engine/path_x_2d/runtime/Id.h"
#include "rm_engine/path_x_2d/runtime/Register.h"
#include "rm_engine/path_x_3d/runtime/Id.h"
#include "rm_engine/path_x_3d/runtime/Register.h"
#include "rm_engine/path_x_navigation/runtime/Id.h"
#include "rm_engine/path_x_navigation/runtime/Register.h"
#include "rm_engine/path_x_physics/runtime/Id.h"
#include "rm_engine/path_x_physics/runtime/Register.h"
#include "rm_engine/weather/runtime/Id.h"
#include "rm_engine/weather/runtime/Register.h"
#include "rm_engine/weather_x_physics/runtime/Id.h"
#include "rm_engine/weather_x_physics/runtime/Register.h"
#include "rm_engine/climate/runtime/Id.h"
#include "rm_engine/climate/runtime/Register.h"
#include "rm_engine/weather_x_climate/runtime/Id.h"
#include "rm_engine/weather_x_climate/runtime/Register.h"
#include "rm_engine/climate_x_3d/runtime/Id.h"
#include "rm_engine/climate_x_3d/runtime/Register.h"
#include "rm_engine/game_x_navigation/runtime/Id.h"
#include "rm_engine/game_x_navigation/runtime/Register.h"
#include "rm_engine/game_ai/runtime/Id.h"
#include "rm_engine/game_ai/runtime/Register.h"
#include "rm_engine/game_ai_x_animation/runtime/Id.h"
#include "rm_engine/game_ai_x_animation/runtime/Register.h"
#include "rm_engine/navigation_x_3d/runtime/Id.h"
#include "rm_engine/navigation_x_3d/runtime/Register.h"
#include "rm_engine/navigation_x_physics/runtime/Id.h"
#include "rm_engine/navigation_x_physics/runtime/Register.h"
#include "rm_engine/navigation_x_animation/runtime/Id.h"
#include "rm_engine/navigation_x_animation/runtime/Register.h"
#include "rm_engine/vehicles/runtime/Id.h"
#include "rm_engine/vehicles/runtime/Register.h"
#include "rm_engine/vehicles_x_audio/runtime/Id.h"
#include "rm_engine/vehicles_x_audio/runtime/Register.h"
#include "rm_engine/decals/runtime/Id.h"
#include "rm_engine/decals/runtime/Register.h"
#include "rm_engine/decals_x_physics/runtime/Id.h"
#include "rm_engine/decals_x_physics/runtime/Register.h"
#include "rm_engine/game_x_mesh_edit/runtime/Id.h"
#include "rm_engine/game_x_mesh_edit/runtime/Register.h"

namespace rm {

std::span<const RuntimePlugin> RuntimePlugins() {
    static constexpr RuntimePlugin kPlugins[] = {
        {game_production::kPluginId, &game_production::RegisterRuntime},
        {game_x_3d::kPluginId, &game_x_3d::RegisterRuntime},
        {game_x_2d::kPluginId, &game_x_2d::RegisterRuntime},
        {game_x_animation2d::kPluginId, &game_x_animation2d::RegisterRuntime},
        {game_x_tilemap::kPluginId, &game_x_tilemap::RegisterRuntime},
        {game_x_terrain::kPluginId, &game_x_terrain::RegisterRuntime},
        {terrain_x_physics::kPluginId, &terrain_x_physics::RegisterRuntime},
        {terrain_x_navigation::kPluginId, &terrain_x_navigation::RegisterRuntime},
        {tilemap_x_physics::kPluginId, &tilemap_x_physics::RegisterRuntime},
        {physics::kPluginId, &physics::RegisterRuntime},
        {game_x_audio::kPluginId, &game_x_audio::RegisterRuntime},
        {game_ui::kPluginId, &game_ui::RegisterRuntime},
        {game_ui_x_3d::kPluginId, &game_ui_x_3d::RegisterRuntime},
        {game_dialog::kPluginId, &game_dialog::RegisterRuntime},
        {achievements::kPluginId, &achievements::RegisterRuntime},  // 実績 (ゲーム UI の後: 言語を読む)  // 会話 (ゲーム UI の後: サービスがその後に動く)
        {game_x_particles::kPluginId, &game_x_particles::RegisterRuntime},
        {game_x_effects::kPluginId, &game_x_effects::RegisterRuntime},  // エフェクト: 部品「エフェクト」・システム・3D の絵・rm::Effects
        {game_x_animation::kPluginId, &game_x_animation::RegisterRuntime},
        {particles_x_physics::kPluginId, &particles_x_physics::RegisterRuntime},
        {particles_x_2d::kPluginId, &particles_x_2d::RegisterRuntime},
        {animation_x_physics::kPluginId, &animation_x_physics::RegisterRuntime},
        {audio_x_physics::kPluginId, &audio_x_physics::RegisterRuntime},
        {weather::kPluginId, &weather::RegisterRuntime},
        {weather_x_physics::kPluginId, &weather_x_physics::RegisterRuntime},
        {climate::kPluginId, &climate::RegisterRuntime},
        {weather_x_climate::kPluginId, &weather_x_climate::RegisterRuntime},
        {climate_x_3d::kPluginId, &climate_x_3d::RegisterRuntime},
        {game_x_navigation::kPluginId, &game_x_navigation::RegisterRuntime},
        {navigation_x_3d::kPluginId, &navigation_x_3d::RegisterRuntime},
        {navigation_x_physics::kPluginId, &navigation_x_physics::RegisterRuntime},
        {tilemap_x_navigation::kPluginId, &tilemap_x_navigation::RegisterRuntime},
        {navigation_x_animation::kPluginId, &navigation_x_animation::RegisterRuntime},
        {easy_controls_x_3d::kPluginId, &easy_controls_x_3d::RegisterRuntime},
        {easy_controls_x_2d::kPluginId, &easy_controls_x_2d::RegisterRuntime},
        {tween::kPluginId, &tween::RegisterRuntime},
        {tween_x_3d::kPluginId, &tween_x_3d::RegisterRuntime},
        {tween_x_2d::kPluginId, &tween_x_2d::RegisterRuntime},
        {pixel_art_x_2d::kPluginId, &pixel_art_x_2d::RegisterRuntime},  // ゲームの設定「ドットの画面」・2D の絵の描き方
        {tween_x_physics::kPluginId, &tween_x_physics::RegisterRuntime},
        {timeline::kPluginId, &timeline::RegisterRuntime},  // タイムライン (カットシーン): 部品「タイムラインを流す」・システム・rm::Timeline
        {path::kPluginId, &path::RegisterRuntime},
        {path_x_3d::kPluginId, &path_x_3d::RegisterRuntime},
        {path_x_2d::kPluginId, &path_x_2d::RegisterRuntime},
        {path_x_physics::kPluginId, &path_x_physics::RegisterRuntime},
        {path_x_navigation::kPluginId, &path_x_navigation::RegisterRuntime},
        {game_ai::kPluginId, &game_ai::RegisterRuntime},  // ゲームの AI (ナビ・道・物理の後: それを使う)
        {game_ai_x_animation::kPluginId, &game_ai_x_animation::RegisterRuntime},  // AI の値と攻撃の合図をアニメーターへ
        {vehicles::kPluginId, &vehicles::RegisterRuntime},
        {vehicles_x_audio::kPluginId, &vehicles_x_audio::RegisterRuntime},
        {decals::kPluginId, &decals::RegisterRuntime},
        {decals_x_physics::kPluginId, &decals_x_physics::RegisterRuntime},
        {game_x_mesh_edit::kPluginId, &game_x_mesh_edit::RegisterRuntime},
        {genre_stg::kPluginId, &genre_stg::RegisterRuntime},
        {genre_puzzle::kPluginId, &genre_puzzle::RegisterRuntime},
        {genre_action::kPluginId, &genre_action::RegisterRuntime},
        {genre_rpg::kPluginId, &genre_rpg::RegisterRuntime},
        {genre_race::kPluginId, &genre_race::RegisterRuntime},
        {genre_action3d::kPluginId, &genre_action3d::RegisterRuntime},
        {accessibility::kPluginId, &accessibility::RegisterRuntime},  // アクセシビリティ: 遊ぶ人の設定の組と、それを効かせるサービス
        {accessibility_x_audio::kPluginId, &accessibility_x_audio::RegisterRuntime},  // 遊ぶ人の音量・音の字幕
        {accessibility_x_game_ui::kPluginId, &accessibility_x_game_ui::RegisterRuntime},  // 遊ぶ人の文字の大きさ
        {accessibility_x_dialog::kPluginId, &accessibility_x_dialog::RegisterRuntime},  // 会話の行を字幕に (会話の後に動く)
        {debug_console::kPluginId, &debug_console::RegisterRuntime},  // デバッグコンソール (最後: サービスがほかの後に動く)
    };
    return kPlugins;
}

}  // namespace rm
