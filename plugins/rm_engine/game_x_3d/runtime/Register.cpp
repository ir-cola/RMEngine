#include "rm_engine/game_x_3d/runtime/Register.h"

#include "rm_engine/game_production/runtime/Components.h"
#include "rm_engine/game_production/runtime/SceneFile.h"
#include "rm_engine/game_production/runtime/SceneLoad.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/game_x_3d/runtime/Camera.h"
#include "rm_engine/game_x_3d/runtime/CameraCycle.h"
#include "rm_engine/game_x_3d/runtime/Finish.h"
#include "rm_engine/game_x_3d/runtime/GraphicsOptions.h"
#include "rm_engine/game_production/runtime/PlayerOptions.h"
#include "rm_engine/game_x_3d/runtime/Light.h"
#include "rm_engine/game_x_3d/runtime/ReflectionProbe.h"
#include "rm_engine/game_x_3d/runtime/Material.h"
#include "rm_engine/game_x_3d/runtime/MeshRenderer.h"
#include "rm_engine/game_x_3d/runtime/PhotoLook3D.h"
#include "rm_engine/game_x_3d/runtime/ScriptDebug3D.h"
#include "rm_engine/game_x_3d/runtime/ScriptLook3D.h"
#include "rm_engine/game_x_3d/runtime/ScriptSky3D.h"
#include "rm_engine/game_x_3d/runtime/ScriptTransform3D.h"
#include "rm_engine/game_x_3d/runtime/Sky.h"
#include "rm_engine/game_x_3d/runtime/Spin.h"
#include "rm_engine/space3d/runtime/MeshBake.h"
#include "rm_engine/space3d/runtime/Transform.h"

namespace rm::game_x_3d {

namespace {

// 右手系のころ (2026-11-20 より前) の Transform を左手系へ: Z で写す - 位置の Z と、回転 (オイラー角) の
// X と Y を反転する (Z で写した回転 S R S は、X と Y のまわりの角が逆になる。順に関係なく)。大きさは
// そのまま。
void MirrorTransform(json::Value& data) {
    game_production::NegateJsonNumber(data, "position", 2);
    game_production::NegateJsonNumber(data, "rotation", 0);
    game_production::NegateJsonNumber(data, "rotation", 1);
}

// 裏でシーンを読むとき (SceneLoad.h): 焼いたモデルが描くときにさらに読む絵とクリップ、焼いたマテリアルの絵のパス。
void PreloadFiles(std::string_view bytes, std::vector<std::string>& out) {
    std::string err;
    if (const auto mesh = space3d::ReadBakedMesh(bytes, &err)) {
        for (const space3d::MeshImage& image : mesh->images) out.push_back(image.file);
        for (const space3d::BakedClipFile& clip : mesh->clipFiles) out.push_back(clip.path);
        return;
    }
    for (const BakedMaterialPicture& p : ReadBakedPictures(bytes)) out.push_back(p.path);
}

}  // namespace

void RegisterRuntime(RuntimeRegistry& registry) {
    using game_production::ComponentInfo;
    using game_production::kComponentPoint;
    static const game_production::MirrorZInfo kMirrorTransform{"rm::space3d::Transform", &MirrorTransform};
    registry.Contribute(game_production::kMirrorZPoint, kMirrorTransform);
    // 遊ぶ人の設定の「画質」(options.json の "graphics"。docs/LOD.md 2-d)。
    // 遊ぶ人がまだ選んでいないときの画質は、ゲームの設定の細かさに一番近い物 (GraphicsDefaultsOf)。
    static const game_production::PlayerOptionGroup kGraphics{kGraphicsOptionGroup, &reflect::TypeOf<GraphicsOptions>, [](const game_production::GameSettings& s) -> const void* {
        thread_local GraphicsOptions d;  // (PlayerOptions がすぐ写す)
        d = GraphicsDefaultsOf(s.graphics);
        return &d;
    }};
    registry.Contribute(game_production::kPlayerOptionPoint, kGraphics);
    // 3D のゲームのエンティティは 3D の空間に位置を持つ: ゲームの空間が 3D の間、新しい
    // エンティティはすべて持つ。置いた Prefab があるのもここ (その値は置いたものの値のまま)。
    static const ComponentInfo kTransform{.type = &reflect::TypeOf<space3d::Transform>, .onNewEntities = true, .placement = true, .space = "3d", .folder = "3D"};
    registry.Contribute(kComponentPoint, kTransform);
    // ... そして 3D モデルとして描かれることもある (手で足す: 新しいエンティティは、持つまでは箱)。
    static const ComponentInfo kMesh{.type = &reflect::TypeOf<MeshRenderer>, .folder = "3D"};
    registry.Contribute(kComponentPoint, kMesh);
    // カメラ (ゲームが見るもの: ゲーム設定の 最初のカメラ)、光、環境光。
    static const ComponentInfo kCamera{.type = &reflect::TypeOf<Camera>,
                                       .camera = true,
                                       .output = [](const void* v) { return &static_cast<const Camera*>(v)->output; },
                                       .folder = "3D"};
    registry.Contribute(kComponentPoint, kCamera);
    static const ComponentInfo kLight{.type = &reflect::TypeOf<Light>, .folder = "3D"};
    registry.Contribute(kComponentPoint, kLight);
    static const ComponentInfo kAmbient{.type = &reflect::TypeOf<AmbientLight>, .folder = "3D"};
    registry.Contribute(kComponentPoint, kAmbient);
    // 反射プローブ (docs/REFLECTIONS.md 6 章): 箱の中のつやのある面に、その場所から撮ったまわりを映す。
    static const ComponentInfo kProbe{.type = &reflect::TypeOf<ReflectionProbe>, .folder = "3D"};
    registry.Contribute(kComponentPoint, kProbe);
    // 回り続ける: ゲームが動く間そのエンティティを回す (複数は足し合わさる)。それをするシステム。
    static const ComponentInfo kSpin{.type = &reflect::TypeOf<Spin>, .multiple = true, .folder = "3D"};
    registry.Contribute(kComponentPoint, kSpin);
    static const game_production::SystemInfo kSpinSystem{"回り続ける", game_production::SystemPhase::Frame, 0, &RunSpin};
    registry.Contribute(game_production::kSystemPoint, kSpinSystem);
    // カメラを順に切り替える: ゲームが動く間ゲームのカメラを切り替えるシステム (SystemContext::camera)。
    static const ComponentInfo kCycle{.type = &reflect::TypeOf<CameraCycle>, .folder = "3D"};
    registry.Contribute(kComponentPoint, kCycle);
    static const game_production::SystemInfo kCycleSystem{"カメラを順に切り替える", game_production::SystemPhase::Frame, 0, &RunCameraCycle};
    registry.Contribute(game_production::kSystemPoint, kCycleSystem);
    // カメラの揺れ (スクリプトの rm::Camera::Shake) を進め、向け続けるカメラを回す (スクリプトの後。物を動かすシステム
    // (道・Tween ...) より後: 動いた後の所へ向ける)。
    static const game_production::SystemInfo kCameraMotion{"カメラの揺れと向き", game_production::SystemPhase::Frame, 100, &RunCameraMotion};
    registry.Contribute(game_production::kSystemPoint, kCameraMotion);
    // シーンの 空 (シーンの設定: 3D のゲームで出る)。と、地球の空の 時刻 を進めるシステム。
    static const game_production::SceneSettingInfo kSky{.type = &reflect::TypeOf<Sky>, .space = "3d"};
    registry.Contribute(game_production::kSceneSettingPoint, kSky);
    // シーンの 仕上げ (トーンマップ・露出 ...: 3D のゲームで出る。カメラが上書きできる)。
    static const game_production::SceneSettingInfo kFinish{.type = &reflect::TypeOf<Finish>, .space = "3d"};
    registry.Contribute(game_production::kSceneSettingPoint, kFinish);
    static const game_production::SystemInfo kSkyClock{"空の時刻", game_production::SystemPhase::Frame, 0, &RunSkyClock};
    registry.Contribute(game_production::kSystemPoint, kSkyClock);
    // スクリプト: 3D の Transform (sdk/RM3D.h)。
    registry.Contribute(game_production::kScriptApiPoint, ScriptTransform3DPart());
    registry.Contribute(game_production::kScriptApiPoint, ScriptTransform3DPart2());
    // ... とデバッグ描画 (rm::Debug: Play 中にエディターが見せる線。ゲームでは何も出ない)。
    registry.Contribute(game_production::kScriptApiPoint, ScriptDebug3DPart());
    // ... と空 (rm::Sky: 天気と風。すぐに、またはなめらかに変える)。
    registry.Contribute(game_production::kScriptApiPoint, ScriptSky3DPart());
    // ... とカメラ・光 (rm::Camera / rm::Light: Play の間だけの値)、メッシュの色 (rm::Object::SetColor)。
    registry.Contribute(game_production::kScriptApiPoint, ScriptCamera3DPart());
    registry.Contribute(game_production::kScriptApiPoint, ScriptLight3DPart());
    registry.Contribute(game_production::kObjectColorPoint, MeshColorInfo());
    // エンティティの位置 (3D のゲームの音は、そこから聞こえる: PlayServices.h)。
    static const game_production::PlaceInfo kPlace{"3d", &Pose3D, &KeepWorld3D, &GhostRead3D, &GhostWrite3D, &LocalPosition3D,
                                                   &SetLocalPosition3D};  // (と、ゴーストの位置・ヒットストップの震え)
    registry.Contribute(game_production::kPlacePoint, kPlace);
    registry.Contribute(game_production::kPhotoSpacePoint, PhotoSpace3D());  // (フォトモードの寄る・仕上げ)
    static const game_production::PreloadFilesInfo kPreload{&PreloadFiles};
    registry.Contribute(game_production::kPreloadFilesPoint, kPreload);
}

}  // namespace rm::game_x_3d
