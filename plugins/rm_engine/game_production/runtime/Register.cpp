#include "rm_engine/game_production/runtime/Register.h"

#include "rm_engine/game_production/runtime/Checkpoint.h"
#include "rm_engine/game_production/runtime/PhotoMode.h"
#include "rm_engine/game_production/runtime/PlayerOptions.h"
#include "rm_engine/game_production/runtime/DataAssets.h"
#include "rm_engine/game_production/runtime/Components.h"
#include "rm_engine/game_production/runtime/DisplayOptions.h"
#include "rm_engine/game_production/runtime/Ghost.h"
#include "rm_engine/game_production/runtime/ScreenViews.h"
#include "rm_engine/game_production/runtime/ScriptOptions.h"
#include "rm_engine/game_production/runtime/ScriptScreen.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/game_production/runtime/WorldSave.h"

namespace rm::game_production {

void RegisterRuntime(RuntimeRegistry& registry) {
    // 世界のセーブに入れる物の印 (rm::Save::WriteWorld。docs/SAVE.md)。
    static const ComponentInfo kSaveable{.type = &reflect::TypeOf<Saveable>, .folder = "ゲーム"};
    registry.Contribute(kComponentPoint, kSaveable);
    // ゴースト (タイムアタックの前の走り。Ghost.h): 部品と、記録 / 再生を進めるシステム (毎フレーム。アニメーションの後:
    // ルートモーションで動いた後の位置を記録する)。
    static const ComponentInfo kGhost{.type = &reflect::TypeOf<Ghost>, .folder = "ゲーム"};
    registry.Contribute(kComponentPoint, kGhost);
    static const SystemInfo kGhostSystem{"ゴースト", SystemPhase::Frame, 200, &RunGhostSystem};
    registry.Contribute(kSystemPoint, kGhostSystem);
    // チェックポイント (Checkpoint.h): 部品と、戻る場所を持つサービス (シーンを切り替えても残る) とスクリプトの部分。
    static const ComponentInfo kCheckpoint{.type = &reflect::TypeOf<Checkpoint>, .folder = "ゲーム"};
    registry.Contribute(kComponentPoint, kCheckpoint);
    static const PlayServiceInfo kCheckpointService{kCheckpointServiceName, &CreateCheckpointService, "チェックポイント"};
    registry.Contribute(kPlayServicePoint, kCheckpointService);
    registry.Contribute(kScriptApiPoint, ScriptCheckpointPart());
    // フォトモード (PhotoMode.h): 時間を止めて自由なカメラで撮るサービスとスクリプトの部分 (見た目は空間のつなぎが出す)。
    static const PlayServiceInfo kPhotoService{kPhotoServiceName, &CreatePhotoService, "フォトモード"};
    registry.Contribute(kPlayServicePoint, kPhotoService);
    registry.Contribute(kScriptApiPoint, ScriptPhotoPart());
    // データのアセット (DataAssets.h): rm::Data / rm::DataRef<T>::Get。
    registry.Contribute(kScriptApiPoint, ScriptDataPart());
    // 画面分け (docs/SPLIT_SCREEN.md): どの空間のゲームでも。
    static const SceneSettingInfo kSplit{.type = &reflect::TypeOf<SplitScreen>};
    registry.Contribute(kSceneSettingPoint, kSplit);
    // スクリプトの遊ぶ人の設定 (sdk/RMOptions.h: options.json。組はプラグインが kPlayerOptionPoint に出す)。
    registry.Contribute(kScriptApiPoint, ScriptOptionsPart());
    // 遊ぶ人の設定の「画面」(DisplayOptions.h): 表示のしかた・大きさ・垂直同期・目標 FPS。
    registry.Contribute(kPlayerOptionPoint, DisplayPlayerOptions());
    // スクリプトの画面のフラッシュ (sdk/RMScreen.h。描くのは ScreenFinish)。
    registry.Contribute(kScriptApiPoint, ScriptScreenPart());
}

}  // namespace rm::game_production
