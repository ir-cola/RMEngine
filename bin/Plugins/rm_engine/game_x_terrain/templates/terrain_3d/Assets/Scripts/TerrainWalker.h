// 見本のスクリプト: 矢印か WASD で地形の上を歩き、Space で跳ぶ (部品「キャラクター」: 坂を登り、穴に落ちる)。
// 始めに足元を地面の高さに置き (rm::Terrain::GroundAt)、足元の層をコンソールに出す (rm::Terrain::LayerAt)。
// A sample script: walk on the terrain with the arrow keys or WASD, jump with Space (the Character component climbs
// slopes and falls into holes). At the start it puts its feet on the ground (rm::Terrain::GroundAt) and logs the layer under
// its feet (rm::Terrain::LayerAt).
#pragma once

#include "RM.h"

RM_SCRIPT(Label="矢印で歩く (地形の上)")
struct TerrainWalker {
    RM_PROPERTY(Edit, Label="速さ", Tooltip="1 秒に進む距離", Min=0) float speed = 6;
    RM_PROPERTY(Edit, Label="跳ぶ速さ", Tooltip="Space で跳ぶときの上向きの速さ (m/s)", Min=0) float jump = 5;
    RM_TRANSIENT() bool stood = false;
    RM_TRANSIENT() bool probed = false;

    void BeginPlay(rm::Entity self);
    void Tick(rm::Entity self, float dt);
};
