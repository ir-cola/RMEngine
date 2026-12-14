#pragma once
// デカール - 部品「デカール」(docs/DECALS.md)。エンティティの場所に大きさの箱を置き、その箱に入る面に、箱の上から下へ
// 絵を貼る (弾の跡・影の印・汚れ・道の印)。貼るのは置いた時 (動かした時) にそこにある物だけ: 箱の三角形を切り出した
// 薄いメッシュを作り (DecalCut.h)、その物と一緒に動く。地形 (口 rm_engine.game_x_3d.ground の地面) にも貼る。
// 骨で曲がるモデルには貼らない。スクリプトの rm::Decals::Stamp は、この部品を見本にして一時的な物 (DecalStamps.h) を貼る。

#include "base/Math.h"
#include "core/reflect/Reflect.h"
#include "rm_engine/decals/runtime/DecalStamps.h"

#include <memory>

namespace rm::decals {

RM_STRUCT(Label="デカール")
struct Decal {
    RM_PROPERTY(Edit, Label="絵", Tooltip="貼る画像 (透明な所は貼られません)。アセットのパネルからドラッグするか、クリックして選びます", AssetKind="image") AssetRef picture;
    RM_PROPERTY(Edit, Label="色", Tooltip="絵に掛ける色。アルファは濃さ (0 で見えない)", Min=0, Max=1) Color color{1, 1, 1, 1};
    RM_PROPERTY(Edit, Label="マテリアル", Tooltip="法線の絵・金属・発光も使うとき (.rmmat)。選ぶと、絵とラフネスの代わりにこのマテリアルで貼ります (色は掛けます)", AssetKind=".rmmat") AssetRef material;
    RM_PROPERTY(Edit, Label="ラフネス", Tooltip="表面のざらざら。0: つるつる (光を映す) / 1: つやがない", Min=0, Max=1, Step=0.01) float roughness = 0.8f;
    RM_PROPERTY(Edit, Label="箱の大きさ", Tooltip="箱の幅 (X)・深さ (Y: 上から下へ貼る向き)・縦 (Z)。m。エンティティの大きさも掛かります", Min=0.001, Max=1000, Step=0.01) Vec3 size{1, 1, 1};
    RM_PROPERTY(Edit, Label="薄くなり始める角度", Tooltip="面の向きと箱の上の向きの角がこれより大きいと薄くなり始めます (度)", Min=0, Max=89, Step=1) float fadeStart = 60;
    RM_PROPERTY(Edit, Label="消える角度", Tooltip="面の向きと箱の上の向きの角がこれより大きい面 (横や裏を向いた面) には貼りません (度)", Min=0, Max=89, Step=1) float fadeEnd = 80;
    RM_PROPERTY(Edit, Label="地形にも貼る", Tooltip="地形 (地面) にも貼ります") bool ground = true;
    RM_PROPERTY(Edit, Label="重なりの順", Tooltip="重なったデカールは大きい方が上 (面からほんの少し離して描きます)", Min=0, Max=20) int order = 0;
    RM_PROPERTY(Edit, Label="置いた場所に貼る", Tooltip="外すと置いた場所には貼らず、スクリプトの rm::Decals::Stamp の見本だけになります (弾の跡の見本)") bool placed = true;
    RM_PROPERTY(Edit, Label="残す数", Tooltip="スクリプトで貼った物をいくつまで残すか。超えると古い物から消えます", Min=1, Max=10000) int keep = 100;
    RM_PROPERTY(Edit, Label="消えるまでの秒", Tooltip="スクリプトで貼った物が消えるまでの秒 (0: 消えない)", Min=0, Max=3600, Step=0.1) float life = 0;
    RM_PROPERTY(Edit, Label="消えていく秒", Tooltip="消えるまでの最後のこの秒で、だんだん薄くなります", Min=0, Max=60, Step=0.1) float fadeOut = 1;
    RM_TRANSIENT() std::shared_ptr<DecalStamps> stamps;  // スクリプトで貼った物 (Play の間だけ。無い: まだ貼っていない)
};

// 面から浮かせる長さ (m): 重なりの順ごとに少しずつ。
inline float LiftOf(const Decal& d) { return 0.004f + 0.002f * static_cast<float>(d.order < 0 ? 0 : d.order); }

}  // namespace rm::decals
