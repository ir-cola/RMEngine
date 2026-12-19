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
    RM_PROPERTY(Edit, Label="細かさ (px)", Tooltip="遠くの地面を粗く描くときに許す、画面の上のずれ (ピクセル)。小さいほどきれいで重くなります。ふつうの画面の大きさでは、2 ほどより大きくしても遠くの地面は粗くなりません (つなぎ目にすき間を作らない粗さの上限)", Min=0.25, Max=64, Step=0.25)
    float detail = 2.f;
    RM_PROPERTY(Edit, Label="木を描く距離 (m)", Tooltip="カメラからこれより遠い木は描きません (描く距離の半分から先は少しずつ減らします)", Min=0, Max=100000, Step=10)
    float treeDistance = 400.f;
    RM_PROPERTY(Edit, Label="木を絵にする距離 (m)", Tooltip="カメラからこれより遠い木は、モデルを 8 方向から撮った絵 (板) で描きます (軽くなります)。0: いつもモデルで", Min=0, Max=100000, Step=10)
    float treeBoardDistance = 240.f;
    RM_PROPERTY(Edit, Label="草を描く距離 (m)", Tooltip="カメラからこれより遠い草は描きません (描く距離の半分から先は少しずつ減らします)", Min=0, Max=100000, Step=5)
    float grassDistance = 80.f;
    RM_PROPERTY(Edit, Label="草を粗くする距離 (m)", Tooltip="カメラからこれより遠い草は、離れるほど束を減らして葉を太くします (見た目をほぼ変えずに軽くなり、草を描く距離を何百 m にもできます)。40〜70 ほどがおすすめです (小さいほど軽く、遠くの斜面の草がまばらに見えます)。「曲がった葉」の草だけ。0: 使わない", Min=0, Max=1000, Step=5)
    float grassCoarseFrom = 0.f;
    RM_PROPERTY(Edit, Label="草の濃さ", Tooltip="濃さで塗った草の数に掛ける倍率 (遅い PC では小さく)", Min=0, Max=1, Step=0.05)
    float grassAmount = 1.f;
    RM_PROPERTY(Edit, Label="遠くの草の葉を減らす", Tooltip="オン: 10 m より先の草の束は葉を半分、30 m より先は 4 分の 1 にして、そのぶん葉を太くします (草の重さは葉の数で決まるので、とても軽くなります)。減らす量は遊ぶ人の画質の設定の「草の量」で変わります (選ばせないときは今の量)。オフ: この地形の草はいつも減らしません。「曲がった葉」の草だけ")
    bool grassFewerFar = true;
    RM_PROPERTY(Edit, Label="草の揺れ", Tooltip="草が風で揺れる強さ。天候の風が強いほど大きく速く揺れます (風が無くても少しそよぎます)。0 で止まります", Min=0, Max=1, Step=0.05)
    float grassSway = 0.3f;
    RM_PROPERTY(Edit, Label="草の風 (m/s)", Tooltip="天候の風が無いときに草を揺らす風の強さ。強いほど草原一面が大きな波のようにうねります (12 で一番)。0: 無風 (少しそよぐだけ)", Min=0, Max=40, Step=0.5)
    float grassWind = 0.f;
    RM_PROPERTY(Edit, Label="草の風の向き (度)", Tooltip="草の風が吹いていく向き。0: +Z (奥)、90: +X (右)", Min=-360, Max=360, Step=5)
    float grassWindDirection = 45.f;
};

}  // namespace rm::game_x_terrain
