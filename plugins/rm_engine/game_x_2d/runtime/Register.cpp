#include "rm_engine/game_x_2d/runtime/Register.h"

#include "rm_engine/game_production/runtime/Components.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/game_x_2d/runtime/Camera2D.h"
#include "rm_engine/game_x_2d/runtime/PhotoLook2D.h"
#include "rm_engine/game_x_2d/runtime/Figure2D.h"
#include "rm_engine/game_x_2d/runtime/ScriptCamera2D.h"
#include "rm_engine/game_x_2d/runtime/ScriptDebug2D.h"
#include "rm_engine/game_x_2d/runtime/ScriptTransform2D.h"
#include "rm_engine/game_x_2d/runtime/Spin2D.h"
#include "rm_engine/game_x_2d/runtime/Sprite.h"
#include "rm_engine/game_x_2d/runtime/SpriteAnimation.h"
#include "rm_engine/space2d/runtime/Transform2D.h"

namespace rm::game_x_2d {

void RegisterRuntime(RuntimeRegistry& registry) {
    using game_production::ComponentInfo;
    using game_production::kComponentPoint;
    // 2D のゲームのエンティティは平面上に場所を持つ: ゲームの空間が 2D のあいだ、新しいエンティティには
    // これが付く (3D のあいだは 3D の Transform)。置いた Prefab の場所もこれ。
    static const ComponentInfo kTransform{.type = &reflect::TypeOf<space2d::Transform2D>, .onNewEntities = true, .placement = true, .space = "2d", .folder = "2D"};
    registry.Contribute(kComponentPoint, kTransform);
    // ... 絵 (スプライト) として描ける (手で足す)。画像のセル (アトラス) を順に切り替えられる。
    static const ComponentInfo kSprite{.type = &reflect::TypeOf<Sprite>, .folder = "2D"};
    registry.Contribute(kComponentPoint, kSprite);
    // ... 図形 (長方形・円・直角三角形・半円・台形・凸の多角形) として描ける (2026-12-11)。
    static const ComponentInfo kFigure{.type = &reflect::TypeOf<Figure2D>, .folder = "2D"};
    registry.Contribute(kComponentPoint, kFigure);
    static const ComponentInfo kAnimation{.type = &reflect::TypeOf<SpriteAnimation>, .folder = "2D"};
    registry.Contribute(kComponentPoint, kAnimation);
    static const game_production::SystemInfo kAnimationSystem{"スプライトのアニメーション", game_production::SystemPhase::Frame, 0,
                                                              &RunSpriteAnimation};
    registry.Contribute(game_production::kSystemPoint, kAnimationSystem);
    // ... カメラ: ゲームが見るもの (ゲーム設定の 最初のカメラ がひとつを指す)。
    static const ComponentInfo kCamera{.type = &reflect::TypeOf<Camera2D>,
                                       .camera = true,
                                       .output = [](const void* v) { return &static_cast<const Camera2D*>(v)->output; },
                                       .folder = "2D"};
    registry.Contribute(kComponentPoint, kCamera);
    // カメラの揺れ (スクリプトの rm::Camera2D::Shake) を進める。
    static const game_production::SystemInfo kShakeSystem{"カメラ (2D) の揺れ", game_production::SystemPhase::Frame, 100, &RunCamera2DShake};
    registry.Contribute(game_production::kSystemPoint, kShakeSystem);
    // 回り続ける (2D): ゲームが動く間エンティティを回す (複数あれば合計される)。それを動かすシステム。
    static const ComponentInfo kSpin{.type = &reflect::TypeOf<Spin2D>, .multiple = true, .folder = "2D"};
    registry.Contribute(kComponentPoint, kSpin);
    static const game_production::SystemInfo kSpinSystem{"回り続ける (2D)", game_production::SystemPhase::Frame, 0, &RunSpin2D};
    registry.Contribute(game_production::kSystemPoint, kSpinSystem);
    // スクリプト: Transform 2D (sdk/RM2D.h)。
    registry.Contribute(game_production::kScriptApiPoint, ScriptTransform2DPart());
    registry.Contribute(game_production::kScriptApiPoint, ScriptTransform2DPart2());
    registry.Contribute(game_production::kScriptApiPoint, ScriptSpriteAnimationPart());
    registry.Contribute(game_production::kScriptApiPoint, ScriptCamera2DPart());  // (rm::Camera2D: 見える大きさと範囲)
    registry.Contribute(game_production::kScriptApiPoint, ScriptCamera2DPart2());  // (... と背景・揺らす・画面との行き来)
    // スプライトの色 (rm::Object::SetColor)。
    registry.Contribute(game_production::kObjectColorPoint, SpriteColorInfo());
    // ... とデバッグ描画 (rm::Debug: Play 中にエディターが出す線。ゲームでは何もしない)。
    registry.Contribute(game_production::kScriptApiPoint, ScriptDebug2DPart());
    // エンティティの場所 (2D のゲームの音はそこから聞こえる: PlayServices.h)。
    static const game_production::PlaceInfo kPlace{"2d", &Pose2D, &KeepWorld2D, &GhostRead2D, &GhostWrite2D, &LocalPosition2D,
                                                   &SetLocalPosition2D};  // (と、ゴーストの位置・ヒットストップの震え)
    registry.Contribute(game_production::kPlacePoint, kPlace);
    registry.Contribute(game_production::kPhotoSpacePoint, PhotoSpace2D());  // (フォトモードの寄る)
}

}  // namespace rm::game_x_2d
