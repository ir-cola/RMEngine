#pragma once
// ゲーム制作 × 3D - エンティティの部品 (メッシュ) でない、ほかのプラグインが描くメッシュ (地形の区画: docs/TERRAIN.md 3 章)。
// シーンビュー・ゲームビュー・カメラのプレビュー・真上の地図 (SceneView3D.cpp) と書き出したゲーム (GameDraw3D.cpp) が、
// 寄せられた物ごとに描き手を 1 つ作り (WorldMeshSet)、絵ごとに 1 フレーム 1 回、その絵に描くメッシュを尋ねる。
// もらった MeshDraw は RenderFrame::meshes に足し (影・見える物だけ・影の地図の使い回しが、そのまま効く)、
// WorldDrawFrame::worldMeshes でほかの描き手 (天候: 雨と雪が当たる形・積もる所) にも渡す。草の束 (BundleDraw: 地形の草。
// 段階 6) は RenderFrame::bundles に足す (影・天候の形には入らない)。CDLOD の地形 (PatchDraw: 段階 10) は
// RenderFrame::patches に足す (絵だけ。影と天候の形は、近くの区画の影だけのメッシュ MeshDraw::picture = false で)。
//
//   // コネクターの runtime/Register.cpp で:
//   static const game_x_3d::WorldMeshesInfo kTerrain{&CreateTerrainMeshes};
//   registry.Contribute(game_x_3d::kWorldMeshesPoint, kTerrain);
//
// 描き手は GPU のメッシュを `renderer` に上げて覚えてよい (同じデバイスのレンダラーどうしは、上げたメッシュを
// 共有できる)。Renderer::Id() が変わったら (GPU を作り直した) 前のものは捨てる。MeshDraw::materials が指す物は、
// 描き手が次の Prepare まで持つ。

#include "base/Math.h"
#include "base/Ref.h"
#include "core/RuntimeRegistry.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_x_3d/runtime/GraphicsOptions.h"
#include "rm_engine/game_x_3d/runtime/MeshRenderer.h"
#include "rm_engine/space3d/runtime/Renderer3D.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rm::game_x_3d {

// RuntimeRegistry の口: 中身は WorldMeshesInfo (static)。
inline constexpr char kWorldMeshesPoint[] = "rm_engine.game_x_3d.world_meshes";

// モデルのアセットの GPU のメッシュと材質 (WorldMeshesFrame::model)。
struct WorldModel {
    std::shared_ptr<const space3d::GpuMesh> mesh;
    std::vector<space3d::DrawMaterial> materials;  // MeshPart::material で引く
};

struct WorldMeshesFrame {
    const game_production::Scene& scene;
    // GPU にメッシュを上げる先 (エディター: シーンビューのもの。ゲーム: ゲームのもの)。
    space3d::Renderer& renderer;
    // エンティティが世界のどこにあるか (親の Transform も含む)。null: Transform が無い・オフ (描かない)。
    std::function<const space3d::Mat4*(int entity)> world;
    // アセットのバイト列 (エディター: 書いていない編集も含む今の中身。ゲーム: 書き出しが入れた物 - 焼いた形)。
    std::function<std::optional<std::string>(const AssetRef&)> asset;
    // メッセージに使うアセットの名前 (エディター: ファイルの名前。ゲーム: id)。
    std::function<std::string(const AssetRef&)> name;
    // マテリアル (.rmmat) の描き方 (エディターとゲームの今の読み方: メッシュの部品の欄と同じ)。null: 空・読めない。
    std::function<const space3d::DrawMaterial*(const AssetRef&)> material;
    // モデルのアセットの GPU のメッシュと材質 (エディター: シーンビューのモデルと同じ読み方。ゲーム: 焼いたモデル)。null・
    // nullopt: 空・まだ読んでいる・読めない (地形の草木: 段階 6)。
    std::function<std::optional<WorldModel>(const AssetRef&)> model;
    Color plain = kPlainShapeColor;  // マテリアルの無い物の色 (エディターのシーンビューはテーマの色)
    double now = 0;                       // 秒 (ファイルを見直す間隔・使わない物を捨てる)
    double seconds = 0;                   // ゲームの時間 (草の揺れ。エディターでは Play まで止まる: WorldDrawFrame::seconds と同じ)
    bool assetsChange = true;             // アセットの中身が変わりうる (エディター)。false: ゲーム (1 回読めばよい)
    space3d::Mat4 view, projection;       // この絵のカメラ (遠くを粗くする: 地形の段階 5)
    float viewHeight = 0;                 // この絵の縦のピクセル数 (遠くを粗くする。0: 分からない - 一番細かく)
    GraphicsQuality grass = GraphicsQuality::Middle;  // 遊ぶ人の画質の「草の量」(GrassOf。地形の草の葉を遠くで減らす量)
    const RuntimeRegistry* registry = nullptr;
    // アセットのディスクの上のファイル (エディター。アセットの隣の物 - 地形の区画のファイル - を読む)。空: ゲーム。
    std::function<std::filesystem::path(const AssetRef&)> assetFile;
    // ゲーム自身のファイルをパスで (書き出したゲーム: 焼いた物が名指す別のファイル - 地形の焼いた区画)。空: エディター。
    std::function<std::optional<std::string>(std::string_view path)> path;
};

class WorldMeshes {
public:
    virtual ~WorldMeshes() = default;
    // この絵に描くメッシュを `out` に、草の束を `bundles` に、CDLOD の地形を `patches` に足す (それらが指す物は次の
    // Prepare まで持つ)。
    virtual void Prepare(const WorldMeshesFrame& f, std::vector<space3d::MeshDraw>& out, std::vector<space3d::BundleDraw>& bundles,
                         std::vector<space3d::PatchDraw>& patches) = 0;
    // 前の Prepare でやり残したことがある (地形: 1 フレームの時間で作りきれなかった区画のメッシュ)。エディターの
    // ビューは、そのあいだ次のフレームも描く。
    virtual bool Pending() const { return false; }
};

struct WorldMeshesInfo {
    std::unique_ptr<WorldMeshes> (*create)() = nullptr;
};

// 寄せられた描き手の組 (画面ごとに 1 つ)。エディターとゲームの「ほかのプラグインのメッシュを描く」道はこれ 1 本。
class WorldMeshSet {
public:
    // 最初に呼んだときに描き手を作り、全部に尋ねて `out` と `bundles` と `patches` を作り直す。
    void Prepare(const WorldMeshesFrame& f, std::vector<space3d::MeshDraw>& out, std::vector<space3d::BundleDraw>& bundles,
                 std::vector<space3d::PatchDraw>& patches);
    // どれかの描き手がやり残している (WorldMeshes::Pending)。
    bool Pending() const {
        for (const auto& m : meshes_) {
            if (m->Pending()) return true;
        }
        return false;
    }
    // GPU を作り直したとき: 描き手を捨てる (次の Prepare で作り直す)。
    void Reset() {
        made_ = false;
        meshes_.clear();
    }

private:
    bool made_ = false;
    std::vector<std::unique_ptr<WorldMeshes>> meshes_;
};

}  // namespace rm::game_x_3d
