#pragma once
// ゲーム制作 × タイルマップ - 世界のセーブ (口 rm_engine.game_production.world_save_part。docs/TILEMAP.md 10・SAVE.md)。
// 部品「セーブする」の付いた層は、シーンを読んだときと違う区画だけをセーブに書く (「全部の部品の値」のときは
// 層の欄も)。部品をそのまま "components" には書かない (同じものを 2 回書かない)。tests/TestTilemap.cpp。
//
//   "parts": { "rm_engine.game_x_tilemap": { "format": 1,
//       "layers": [ { "id": 12, "layer": {欄}, "chunks": [ { "x": 0, "y": 0, "cells": "…" } ] } ] } }
//   区画の "cells" が "": その区画は空になった。

#include "rm_engine/game_production/runtime/WorldSave.h"

namespace rm::game_x_tilemap {

const game_production::WorldSavePartInfo& TileSavePart();

}  // namespace rm::game_x_tilemap
