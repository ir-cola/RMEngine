#pragma once
// ゲーム制作 × 3D - 部品「反射プローブ」(docs/REFLECTIONS.md 6 章)。エンティティの位置から周りを撮り、箱の中のつやのある
// 面に映す (部屋の中の金属に、空ではなく部屋の壁や床が映る)。箱は世界の軸にそろえる (Transform の回転と大きさは使わない:
// Unity と同じ)。撮るのは 3D 空間のレンダラー (RenderFrame::probes)。シーンビュー・ゲームビュー・書き出したゲームが同じ
// ToProbeDraw で渡す。「ファイルから」: 焼いた .rmprobe をゲームが読む (エディターの「焼いてファイルに保存」が作る。
// シーンビューはその場で撮って見せる)。純粋 - tests/TestReflections.cpp でテストする。

#include "base/Ref.h"
#include "core/reflect/Reflect.h"
#include "rm_engine/space3d/runtime/Reflections.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <cstdint>

namespace rm::game_x_3d {

RM_ENUM(Label="プローブの撮り方")
enum class ProbeBake {
    RM_ITEM(Label="その場で一度") Once,
    RM_ITEM(Label="毎フレーム少しずつ") EveryFrame,
    RM_ITEM(Label="ファイルから") File,
};

RM_ENUM(Label="プローブの解像度")
enum class ProbeResolution {
    RM_ITEM(Label="64") Low,
    RM_ITEM(Label="128") Middle,
    RM_ITEM(Label="256") High,
};

RM_STRUCT(Label="反射プローブ")
struct ReflectionProbe {
    RM_PROPERTY(Edit, Label="撮り方", Tooltip="その場で一度: 動かない物を撮り、動かない物・光・空が変わったら撮り直す (1 秒に 1 回まで) / 毎フレーム少しずつ: 動く物も映す (1 フレームに 1 面。重い) / ファイルから: 焼いたファイルを読むだけ (ゲームで撮らない。一番軽い)")
    ProbeBake bake = ProbeBake::Once;
    RM_PROPERTY(Edit, Label="焼いたファイル", Tooltip="「焼いてファイルに保存」(インスペクターの上) が作る .rmprobe。シーンビューはその場で撮って見せ、ゲームはこのファイルを読みます", AssetKind=".rmprobe", ShowIf="bake=File")
    AssetRef file;
    RM_PROPERTY(Edit, Label="箱の大きさ", Tooltip="映り込みが効く範囲 (m)。エンティティの位置が真ん中。回転と大きさ (Transform) は使いません", Min=0.01, Max=100000) Vec3 size{10, 10, 10};
    RM_PROPERTY(Edit, Label="ぼかしの幅", Tooltip="箱の内側のこの幅で、外 (ほかのプローブか空) となめらかにつなぎます (m)", Min=0, Max=1000, Step=0.05) float blend = 1.f;
    RM_PROPERTY(Edit, Label="箱の補正", Tooltip="映った向きを箱の壁に当てて、部屋の壁や床が正しい所に映るようにします。外の広い場所ではオフ (遠い景色として映す)") bool boxProjection = true;
    RM_PROPERTY(Edit, Label="強さ", Min=0, Max=10, Step=0.05) float intensity = 1.f;
    RM_PROPERTY(Edit, Label="大切さ", Tooltip="箱が重なったとき、大きい方が勝ちます (同じなら小さい箱が勝つ)", Min=-100, Max=100) int importance = 0;
    RM_PROPERTY(Edit, Label="解像度", Tooltip="1 面の一辺のピクセル。大きいほどくっきり、重い") ProbeResolution resolution = ProbeResolution::Middle;
};

uint32_t ProbePixels(ProbeResolution r);
// レンダラーに渡す形。`world`: エンティティのワールド行列 (位置だけ使う)。`id`: エンティティの番号。
space3d::ProbeDraw ToProbeDraw(const ReflectionProbe& probe, const space3d::Mat4& world, int id);

}  // namespace rm::game_x_3d
