#pragma once
// ゲーム制作 × 地形 - 部品「地形」(docs/TERRAIN.md 4-1): アセット .rmterrain (地形プラグインの TerrainFile.h) を指し、
// エンティティの位置に地形の角 (点 0, 0) を置いて描く。回転と大きさは使わない (高さの格子を軸にそろえておくと、
// 物理・天候・ナビ・地面の高さがみんな簡単になる)。2D のゲームでは使わない (ComponentInfo::space = "3d")。
// 描くのは TerrainDraw.h (ゲーム制作 × 3D の口 world_meshes: エディターのビューも書き出したゲームも同じ)。

#include "core/reflect/Reflect.h"

namespace rm::game_x_terrain {

RM_STRUCT(Label="地形")
struct TerrainRenderer {
    RM_PROPERTY(Edit, Label="地形", Tooltip="地形のアセット (.rmterrain)。空なら上の「新しい地形を作る」で作れます。アセットのパネルの「作成 ▸ 地形」でも作れます", AssetKind=".rmterrain")
    AssetRef terrain;
    RM_PROPERTY(Edit, Label="影を落とす") bool castShadows = true;
    RM_PROPERTY(Edit, Label="細かさ (px)", Tooltip="遠くの地面を粗く描くときに許す、画面の上のずれ (ピクセル)。小さいほどきれいで重くなります", Min=0.25, Max=64, Step=0.25)
    float detail = 2.f;
};

}  // namespace rm::game_x_terrain
