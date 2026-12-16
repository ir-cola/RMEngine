#pragma once
// ゲーム制作 × 3D - Play の中でその場で作った形 (ファイルの無い MeshData: 斬ったかけら。docs/SLICE.md 4 章)。
// シーンの PlayState に番号で置く (Play のコピーと一緒に捨てる = 保存しない)。メッシュの部品の保存しない欄 `made` が
// 番号を指すと、モデルや単純な形の代わりにそれを描く (エディターのビューと書き出したゲームの描き手)。物理のコライダー
// 「メッシュ」も同じ形で当たる (物理の MeshOf が同じ欄を読む: 描く形と当たりがずれない)。
//
//   MadeMeshes& made = MadeMeshesOf(scene);
//   mr.made = made.Add(std::move(mesh), {.capMaterial = 1});
//
// 番号は使い回さない。どのメッシュの部品にも指されなくなった形は、Sweep で捨てる (斬る側がかけらを作った後・消した後)。
// 描き手は形を自分の GPU に置き、形が捨てられたら (weak_ptr が切れたら) 自分の物も捨てる。

#include "base/Ref.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/space3d/runtime/Mesh.h"

#include <memory>
#include <unordered_map>

namespace rm::game_x_3d {

struct MadeMesh {
    std::shared_ptr<const space3d::MeshData> mesh;
    // 元のモデル (斬ったかけらがどのモデルから来たか。空: 単純な形から)。描き手は i 番 (元のモデルのマテリアルの数より
    // 前) のマテリアルを、元のモデルの絵つきのものにする (同じ絵を 2 度読まない)。
    AssetRef source;
    int sourceMaterials = 0;  // 元のモデルのマテリアルの数 (source があるとき)
    int capMaterial = -1;     // 切り口のマテリアルの番号 (斬る側が決める。-1: 無い)
    int cuts = 0;             // 何回斬ってできた形か
    // 物理が作った当たりの形 (物理のもの: 中身は知らない。形と一緒に捨てる)。
    std::shared_ptr<void> physics;
};

class MadeMeshes {
public:
    static constexpr const char* kKey = "rm_engine.game_x_3d.made_meshes";
    // 新しい番号 (1 から)。`info` の mesh は `mesh` で置き換える。
    int Add(space3d::MeshData mesh, MadeMesh info = {});
    MadeMesh* Find(int id);
    const MadeMesh* Find(int id) const;
    // シーンのどのメッシュの部品も指していない形を捨てる。捨てた数。
    size_t Sweep(const game_production::Scene& scene);
    size_t Count() const { return map_.size(); }

private:
    std::unordered_map<int, MadeMesh> map_;
    int next_ = 1;
};

// シーンの置き場 (無ければ作る) / 有れば (無い: null。描き手と物理は作らない)。
MadeMeshes& MadeMeshesOf(game_production::Scene& scene);
MadeMeshes* FindMadeMeshes(game_production::Scene& scene);
const MadeMeshes* FindMadeMeshes(const game_production::Scene& scene);
// メッシュの部品の `made` が指す形 (無い・捨てた: null)。
const MadeMesh* MadeMeshOf(const game_production::Scene& scene, int id);

}  // namespace rm::game_x_3d
