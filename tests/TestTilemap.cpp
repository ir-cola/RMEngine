// タイルマップ (plugins/rm_engine/tilemap と game_x_tilemap、docs/TILEMAP.md 4-6): マスの値・マス目と区画の計算・
// ランレングスの往復 (core/paint)・線と四角・層の置き場 (区画の文字を書き直す)・スタンプ・タイルセットの読み書き
// (知らないキーの書き戻し・番号の直し)・切り方 (余白と間)・層の部品の保存 / 読み込み・一番近いグリッド。

#include "Test.h"

#include "base/Json.h"
#include "core/paint/GridPaint.h"
#include "core/paint/Runs.h"
#include "core/reflect/Data.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/WorldSave.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_x_2d/runtime/Camera2D.h"
#include "rm_engine/game_x_tilemap/runtime/ScriptTilemap.h"
#include "rm_engine/game_x_tilemap/runtime/TileLayer.h"
#include "rm_engine/game_x_tilemap/runtime/TileSave.h"
#include "rm_engine/game_x_tilemap/runtime/TileStream.h"
#include "rm_engine/game_production/runtime/SceneData.h"
#include "rm_engine/game_x_tilemap/runtime/sdk/RMTilemapAbi.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/physics/runtime/PhysicsWorld.h"
#include "rm_engine/tilemap_x_physics/runtime/Register.h"
#include "rm_engine/tilemap_x_physics/runtime/TileGimmicks.h"
#include "core/RuntimeRegistry.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/space2d/runtime/Atlas.h"
#include "rm_engine/space2d/runtime/Transform2D.h"
#include "rm_engine/tilemap/runtime/TileAuto.h"
#include "rm_engine/tilemap/runtime/TileCell.h"
#include "rm_engine/tilemap/runtime/TileCollision.h"
#include "rm_engine/tilemap/runtime/TileGeometry.h"
#include "rm_engine/tilemap/runtime/TilePaint.h"
#include "rm_engine/tilemap/runtime/TileStore.h"
#include "rm_engine/tilemap/runtime/TileAnim.h"
#include "rm_engine/tilemap/runtime/Tileset.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <set>

using namespace rm;
using namespace rm::tilemap;
using paint::Cell;

RM_TEST(TilemapCellValuePacksSourceColumnRowAndFlips) {
    const TileValue v = MakeTile(3, 7, 12, kFlipX | kFlipDiagonal);
    CHECK(SourceOf(v) == 3 && ColumnOf(v) == 7 && RowOf(v) == 12);
    CHECK(FlipsOf(v) == (kFlipX | kFlipDiagonal));
    CHECK(!IsEmpty(v));
    CHECK(MakeTile(1, 0, 0) == 65536u);  // (設計図の例: 絵の元 1 の 0 列 0 行 = 65536)
    CHECK(IsEmpty(0) && IsEmpty(kFlipX));  // (絵の元 0 = 空)
    CHECK(MakeTile(0, 1, 1) == 0 && MakeTile(256, 0, 0) == 0 && MakeTile(1, 256, 0) == 0 && MakeTile(1, 0, -1) == 0);  // (範囲の外: 空)
}

RM_TEST(TilemapCellAtFloorsNegativeAndUsesCellSize) {
    CHECK((CellAt({0.5f, 0.5f}, {1, 1}) == Cell{0, 0}));
    CHECK((CellAt({-0.01f, -1.f}, {1, 1}) == Cell{-1, -1}));
    CHECK((CellAt({3.9f, -0.5f}, {2, 0.5f}) == Cell{1, -1}));
    CHECK((CellAt({1, 1}, {0, 0}) == Cell{1, 1}));  // (大きさ 0: 1 として)
    CHECK((CellMin({-2, 3}, {0.5f, 2}) == Vec2{-1, 6}) && (CellMax({-2, 3}, {0.5f, 2}) == Vec2{-0.5f, 8}));
    CHECK((CellCenter({0, -1}, {1, 1}) == Vec2{0.5f, -0.5f}));
    const CellRange r = CellsIn({2.5f, -0.5f}, {-0.5f, 1.5f}, {1, 1});  // (角の順はどちらでも)
    CHECK((r.min == Cell{-1, -1}) && (r.max == Cell{2, 1}));
}

RM_TEST(TilemapChunkOfAndIndexInChunk) {
    CHECK((ChunkOf({0, 0}) == Cell{0, 0}) && (ChunkOf({31, 31}) == Cell{0, 0}) && (ChunkOf({32, 0}) == Cell{1, 0}));
    CHECK((ChunkOf({-1, -1}) == Cell{-1, -1}) && (ChunkOf({-32, -33}) == Cell{-1, -2}));
    CHECK(IndexInChunk({0, 0}) == 0 && IndexInChunk({1, 0}) == 1 && IndexInChunk({0, 1}) == 32);  // (下の行から、左から右へ)
    CHECK(IndexInChunk({-1, -1}) == 1023 && IndexInChunk({-32, -32}) == 0);
    // int の端 (スクリプトが渡せる): あふれずに、番号は区画の中。
    constexpr int kLow = -2147483647 - 1, kHigh = 2147483647;
    CHECK(FloorDiv(kLow, 32) == -67108864 && FloorDiv(kLow + 1, 32) == -67108864 && FloorDiv(kHigh, 32) == 67108863 && FloorDiv(-33, 32) == -2);
    CHECK(IndexInChunk({kLow, kLow}) == 0 && IndexInChunk({kLow + 31, 0}) == 31 && IndexInChunk({kHigh, kHigh}) == 1023);
    for (const Cell c : {Cell{5, 7}, Cell{-1, -40}, Cell{100, -3}}) CHECK((CellOfIndex(ChunkOf(c), IndexInChunk(c)) == c));
}

RM_TEST(TilemapRunsRoundTripLargeValues) {
    const std::vector<uint32_t> cells{0, 0, 65537, 65537, 65537, 0xFFFFFFu | kFlipX, 0};
    const std::string text = paint::EncodeRuns(std::span<const uint32_t>(cells));
    CHECK(text == "0*2,65537*3," + std::to_string(0xFFFFFFu | kFlipX) + ",0");
    CHECK(paint::DecodeRunsU32(text, cells.size()) == cells);
    CHECK(paint::DecodeRunsU32("65536*2", 4) == (std::vector<uint32_t>{65536, 65536, 0, 0}));  // (足りない分は 0)
    CHECK(paint::DecodeRunsU32("99999999999,7", 2) == (std::vector<uint32_t>{0, 7}));     // (32 ビットに入らない: 0)
    CHECK(paint::DecodeRuns("5*2,-3", 3) == (std::vector<int>{5, 5, 0}));                // (int の方も同じ 1 本)
}

RM_TEST(TilemapLineCellsHaveNoGaps) {
    const std::vector<Cell> line = paint::LineCells({0, 0}, {5, -2});
    CHECK((line.front() == Cell{0, 0}) && (line.back() == Cell{5, -2}));
    for (size_t i = 1; i < line.size(); ++i) {
        CHECK(std::abs(line[i].x - line[i - 1].x) <= 1 && std::abs(line[i].y - line[i - 1].y) <= 1);  // (隣のマスへ 1 歩ずつ)
    }
    CHECK(line.size() == 6);
    CHECK((paint::LineCells({3, 3}, {3, 3}) == std::vector<Cell>{{3, 3}}));
}

RM_TEST(TilemapRectCellsAndOutlineAndLimit) {
    CHECK(paint::RectCells({1, 1}, {0, 0}).size() == 4);
    CHECK(paint::RectCells({0, 0}, {3, 2}, true).size() == 10);  // (4 x 3 の縁: 12 - 2)
    CHECK(paint::RectCount({0, 0}, {999, 999}) == 1'000'000);
    CHECK(paint::RectCells({0, 0}, {1000, 1000}).empty());  // (上限を超える: 塗らない)
}

RM_TEST(TilemapGridCutWithMarginAndSpacing) {
    const space2d::GridCut cut{16, 16, 1, 2};
    // 1 + 16 + 2 + 16 + 2 + 16 + 1 = 54 ピクセルの幅に 3 つ。
    CHECK((space2d::GridCountOf(54, 37, cut) == space2d::GridCount{3, 2}));
    CHECK((space2d::GridCellOf(54, 37, cut, 1, 1) == space2d::PixelRect{19, 19, 16, 16}));
    CHECK(space2d::GridCellOf(54, 37, cut, 3, 0).w == 0);   // (範囲の外: 空)
    CHECK((space2d::GridCountOf(10, 10, cut) == space2d::GridCount{0, 0}));  // (1 つも入らない)
    CHECK((space2d::GridCountOf(64, 32, {16, 16, 0, 0}) == space2d::GridCount{4, 2}));
}

RM_TEST(TilemapStoreSetGetAndChunksStaySparse) {
    TileStore s;
    CHECK(s.Set({0, 0}, MakeTile(1, 2, 3)));
    CHECK(!s.Set({0, 0}, MakeTile(1, 2, 3)));  // (同じ: 変わらない)
    CHECK(s.Set({-1, 40}, MakeTile(2, 0, 0)));
    CHECK(s.Get({0, 0}) == MakeTile(1, 2, 3) && s.Get({-1, 40}) == MakeTile(2, 0, 0) && s.Get({5, 5}) == 0);
    CHECK(s.ChunkCount() == 2 && s.FilledCount() == 2);
    const uint64_t before = s.FindChunk({0, 0})->version;
    s.Set({1, 0}, MakeTile(1, 0, 0));
    CHECK(s.FindChunk({0, 0})->version > before);  // (変えるたびに版が上がる)
    s.Set({0, 0}, 0);
    s.Set({1, 0}, kFlipX);  // (反転のビットだけ: 空)
    CHECK(s.ChunkCount() == 1 && !s.FindChunk({0, 0}));  // (空の区画は持たない)
}

RM_TEST(TilemapStoreWritesOnlyTouchedChunksInOrder) {
    std::vector<TileChunk> saved{{0, 0, "0*1024"}, {5, 5, "65536*1024"}};
    TileStore s;
    s.Load(saved);
    CHECK(s.ChunkCount() == 1);  // (全部空の区画は読まない)
    s.Set({-1, -1}, MakeTile(1, 1, 0));
    s.Set({0, 0}, MakeTile(1, 0, 0));
    const std::vector<Cell> touched{{-1, -1}, {0, 0}};
    s.WriteTo(saved, touched);
    CHECK(saved.size() == 3);
    CHECK(saved[0].x == -1 && saved[0].y == -1);  // (新しい区画は下の行から、左から右の順の場所に)
    CHECK(saved[1].x == 0 && saved[1].y == 0 && saved[1].cells == "65536,0*1023");
    CHECK(saved[2].x == 5 && saved[2].cells == "65536*1024");  // (触っていない区画はそのまま)
    s.Set({0, 0}, 0);
    s.WriteTo(saved, std::vector<Cell>{{0, 0}});
    CHECK(saved.size() == 2 && ChunkCells(saved, 0, 0).empty());  // (空になった区画は消す)
    TileStore again;
    again.Load(saved);
    CHECK(again.Get({-1, -1}) == MakeTile(1, 1, 0) && again.Get({5 * 32 + 3, 5 * 32 + 31}) == 65536u);
}

RM_TEST(TilemapStoreRepacksOtherChunkSizes) {
    // 将来の 16 x 16 の区画のファイル: 今の 32 の区画に詰め直して読む。
    std::vector<TileChunk> saved{{-1, 1, "65537,0*255"}};
    TileStore s;
    s.Load(saved, 16);
    CHECK(s.Get({-16, 16}) == 65537u && s.ChunkCount() == 1 && s.FilledCount() == 1);
}

RM_TEST(TilemapStampsPlaceFillPickAndErase) {
    TileStore s;
    ChunkSet touched;
    const Stamp two = StampOfTiles(1, 4, 2, 2, 1);  // (横に 2 つ: 4 列と 5 列)
    CHECK(PlaceStamp(s, {31, 10}, two, touched));
    CHECK(s.Get({31, 10}) == MakeTile(1, 4, 2) && s.Get({32, 10}) == MakeTile(1, 5, 2));
    CHECK(touched.size() == 2);  // (区画の境目をまたいだ)
    const Stamp tall = StampOfTiles(1, 0, 0, 1, 2);  // (縦に 2 つ: 上が 0 行、その下が 1 行)
    PlaceStamp(s, {0, 0}, tall, touched);
    CHECK(s.Get({0, 0}) == MakeTile(1, 0, 0) && s.Get({0, -1}) == MakeTile(1, 0, 1));
    // 四角を 2 x 2 のスタンプで敷き詰める (左上がスタンプの左上)。
    TileStore r;
    ChunkSet t2;
    CHECK(FillRect(r, {0, 0}, {2, -2}, StampOfTiles(1, 0, 0, 2, 2), false, t2));
    CHECK(r.Get({0, 0}) == MakeTile(1, 0, 0) && r.Get({1, 0}) == MakeTile(1, 1, 0) && r.Get({2, 0}) == MakeTile(1, 0, 0));
    CHECK(r.Get({0, -1}) == MakeTile(1, 0, 1) && r.Get({0, -2}) == MakeTile(1, 0, 0));
    CHECK(r.FilledCount() == 9);
    TileStore o;
    FillRect(o, {0, 0}, {3, 3}, StampOfTiles(1, 0, 0, 1, 1), true, t2);
    CHECK(o.FilledCount() == 12 && o.Get({1, 1}) == 0);  // (枠だけ)
    // スポイト: 2 つの角の間 (上の行から)。空のマスは 0 で、置くときは下を残す。
    const Stamp picked = PickStamp(r, {0, 0}, {1, -1});
    CHECK(picked.width == 2 && picked.height == 2 && picked.At(0, 0) == MakeTile(1, 0, 0) && picked.At(1, 1) == MakeTile(1, 1, 1));
    Stamp holes = PickStamp(s, {0, 0}, {1, 0});  // ({1, 0} は空)
    TileStore u;
    u.Set({11, 5}, MakeTile(2, 0, 0));
    ChunkSet t3;
    PlaceStamp(u, {10, 5}, holes, t3);
    CHECK(u.Get({10, 5}) == MakeTile(1, 0, 0) && u.Get({11, 5}) == MakeTile(2, 0, 0));
    // 消す。
    CHECK(EraseRect(r, {0, 0}, {2, -2}, false, t2) && r.FilledCount() == 0);
    CHECK(!EraseAt(r, {0, 0}, 1, 1, t2));  // (もう空: 変わらない)
}

RM_TEST(TilemapTilesetKeepsUnknownKeysAndFixesIds) {
    const std::string text =
        R"({"kind": "rm_engine.tileset", "format": 1, "future": {"a": 1},)"
        R"( "sources": [{"id": 3, "name": "草原", "tileWidth": 32, "later": true}, {"id": 3, "name": "洞窟"}, {"id": 0}]})";
    reflect::Unknowns u;
    std::string err;
    auto t = ReadTileset(text, &err, &u);
    CHECK(t.has_value());
    if (!t) return;
    CHECK(t->sources.size() == 3 && t->sources[0].id == 3 && t->sources[0].tileWidth == 32);
    CHECK(t->sources[1].id == 1 && t->sources[2].id == 2);  // (重なり・範囲の外: 使っていない一番小さい番号に)
    CHECK(NewSourceId(*t) == 4 && FindSource(*t, 2) == &t->sources[2]);
    const auto back = json::Parse(WriteTileset(*t, &u));
    CHECK(back && back->Get("future").Get("a").AsInt() == 1);  // (知らないキーは書き戻す: 憲法 6)
    CHECK(back && back->Get("sources").At(0).Get("later").AsBool());
    CHECK(!ReadTileset(R"({"kind": "rm_engine.material"})", &err).has_value());  // (違う種類のファイル)
    const space2d::GridCut cut = CutOf(TileSource{.tileWidth = 0, .margin = -3});
    CHECK(cut.cellWidth == 1 && cut.margin == 0);
}

RM_TEST(TilemapRemovedSourceIdIsNotReused) {
    // 消した絵の元の番号は使い回さない (前の番号で塗ったマスが新しい画像で描かれない)。そのタイルの情報も消える。
    Tileset t;
    t.sources.push_back(TileSource{.id = 1});
    t.sources.push_back(TileSource{.id = 2});
    TileInfo info;
    info.source = 2;
    info.shape = TileShape::Full;
    SetTile(t, info);
    info.source = 1;
    SetTile(t, info);
    RemoveSource(t, 2);
    CHECK(t.sources.size() == 1 && !FindTile(t, 2, 0, 0) && FindTile(t, 1, 0, 0));
    CHECK(NewSourceId(t) == 3);
    const auto back = ReadTileset(WriteTileset(t), nullptr);
    CHECK(back && NewSourceId(*back) == 3);  // (覚えた番号は保存される)
    t.lastSourceId = kMaxSourceId;
    CHECK(NewSourceId(t) == 2);  // (使い切ったら、空いている番号)
}

RM_TEST(TilemapLayerSavesChunksAndFindsNearestGrid) {
    using namespace rm::game_x_tilemap;
    game_production::Scene scene;
    scene.SetComponentTypes({&reflect::TypeOf<space2d::Transform2D>(), &reflect::TypeOf<TileGrid>(), &reflect::TypeOf<TileLayer>()});
    const int grid = scene.Create("grid");
    scene.AddComponent(grid, reflect::TypeOf<TileGrid>());
    static_cast<TileGrid*>(scene.Find(grid)->FindComponent(reflect::TypeOf<TileGrid>().name)->value.Get())->cellSize = {2, 0.5f};
    const int group = scene.Create("group", grid);
    const int layer = scene.Create("layer", group);
    scene.AddComponent(layer, reflect::TypeOf<TileLayer>());
    CHECK((GridCellSize(scene, layer) == Vec2{2, 0.5f}));  // (親を順にたどって一番近いグリッド)
    CHECK((GridCellSize(scene, grid) == Vec2{2, 0.5f}));
    const int lone = scene.Create("lone");
    CHECK((GridCellSize(scene, lone) == Vec2{1, 1}));  // (グリッドが無い: 1 x 1)
    CHECK(LayerOf(scene, layer) != nullptr && LayerOf(scene, grid) == nullptr);
    // 層の部品の保存の形 (自己記述の JSON) と、知らないキー。
    TileLayer l;
    l.chunks = {{0, 0, "65536,0*1023"}};
    reflect::Unknowns u;
    TileLayer read;
    const auto in = json::Parse(R"({"order": 3, "chunk": 32, "chunks": [{"x": -1, "y": 2, "cells": "1*2", "z": 9}], "later": "x"})");
    CHECK(in.has_value());
    if (!in) return;
    reflect::Load(read, *in, &u);
    CHECK(read.order == 3 && read.chunks.size() == 1 && read.chunks[0].x == -1 && read.chunks[0].cells == "1*2");
    const json::Value out = reflect::Save(read, &u);
    CHECK(out.Get("later").AsString() == "x" && out.Get("chunks").At(0).Get("z").AsInt() == 9);
}

RM_TEST(TilemapThousandSquareLayerLoadsAndEditsQuickly) {
    // 1000 x 1000 マス (約 1000 区画) の層を読み、1 マス変えて 1 区画を書き直す (設計図 4-6: ゆるい時間)。
    std::vector<TileChunk> chunks;
    for (int y = 0; y < 32; ++y) {
        for (int x = 0; x < 32; ++x) chunks.push_back({x, y, "65536*512,65537*512"});
    }
    const auto t0 = std::chrono::steady_clock::now();
    TileStore s;
    s.Load(chunks);
    s.Set({500, 500}, MakeTile(2, 1, 1));
    s.WriteTo(chunks, std::vector<Cell>{ChunkOf({500, 500})});
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    CHECK(s.ChunkCount() == 1024 && s.Get({500, 500}) == MakeTile(2, 1, 1));
    CHECK(ChunkCells(chunks, 15, 15) != "65536*512,65537*512");
    CHECK(ms < 2000);  // (Release でふつう数十 ms。Debug でも通るゆるさ)
}

// --- 段階 2: 当たり・タグ・独自データ ---------------------------------------------------------------

namespace {

Tileset ShapeSet() {
    Tileset t;
    t.sources.push_back({});
    auto add = [&](int col, TileShape s) {
        TileInfo i;
        i.source = 1;
        i.column = col;
        i.shape = s;
        SetTile(t, i);
    };
    add(0, TileShape::Full);
    add(1, TileShape::Bottom);
    add(2, TileShape::SlopeBottomLeft);
    add(3, TileShape::Left);
    TileInfo custom;
    custom.source = 1;
    custom.column = 4;
    custom.shape = TileShape::Custom;
    custom.points = {{0, 0}, {1, 0}, {0.5f, 0.2f}, {0.5f, 1}};  // (へこみの点 0.5, 0.2 は包む形の中)
    SetTile(t, custom);
    return t;
}

std::vector<TileValue> EmptyChunk() { return std::vector<TileValue>(static_cast<size_t>(kChunkCells), 0); }
void Put(std::vector<TileValue>& cells, int x, int y, TileValue v) { cells[static_cast<size_t>(IndexInChunk({x, y}))] = v; }
float Area(const CollisionBox& b) { return (b.max.x - b.min.x) * (b.max.y - b.min.y); }

}  // namespace

RM_TEST(TilemapTilesStaySparseAndKeepData) {
    Tileset t;
    t.fields.push_back({"かたさ", TileFieldKind::Int, "1"});
    TileInfo i = TileOrDefault(t, 1, 2, 3);
    CHECK(IsDefaultTile(i) && i.source == 1 && i.column == 2 && i.row == 3);
    SetTile(t, i);
    CHECK(t.tiles.empty());  // (既定: ファイルに出ない)
    i.tags = {"壊せる"};
    SetTileData(t, i, "かたさ", "3");
    SetTile(t, i);
    CHECK(t.tiles.size() == 1 && TileData(t, *FindTile(t, 1, 2, 3), "かたさ") == "3");
    CHECK(TileData(t, TileOrDefault(t, 1, 0, 0), "かたさ") == "1");  // (値の無いタイル: 欄の既定値)
    SetTileData(t, i, "かたさ", "1");
    CHECK(i.data.empty());  // (既定値と同じ: 持たない)
    TileInfo first = TileOrDefault(t, 1, 0, 0);
    first.name = "草";
    SetTile(t, first);
    CHECK(t.tiles.size() == 2 && t.tiles[0].column == 0);  // (絵の元・行・列の順)
    // 欄を消しても値はファイルに残る。
    i.data.push_back({"移動コスト", "5"});
    SetTile(t, i);
    t.fields.clear();
    const auto back = ReadTileset(WriteTileset(t), nullptr);
    CHECK(back && TileData(*back, *FindTile(*back, 1, 2, 3), "移動コスト") == "5");
    i.tags.clear();
    i.data.clear();
    SetTile(t, i);
    CHECK(t.tiles.size() == 1);  // (既定に戻した: 消える)
}

RM_TEST(TilemapShapePolygonsAndFlips) {
    TileInfo i;
    i.shape = TileShape::SlopeBottomLeft;
    const std::vector<Vec2> p = ShapePolygon(i, 0);
    CHECK(p.size() == 3);
    const std::vector<Vec2> flipped = ShapePolygon(i, kFlipX);  // (左右反転: 直角が右下)
    i.shape = TileShape::SlopeBottomRight;
    std::vector<Vec2> want = ShapePolygon(i, 0);
    CHECK(flipped == want);
    i.shape = TileShape::Custom;
    i.points = {{0, 0}, {1, 0}, {0.5f, 0.2f}, {0.5f, 1}};
    CHECK(ShapePolygon(i, 0).size() == 3);  // (へこみの点は包む形に入らない)
    i.points = {{0, 0}, {1, 1}};
    CHECK(ShapePolygon(i, 0).empty());  // (2 点: 形にならない)
    CHECK(ConvexHull({{0, 0}, {1, 1}, {2, 2}}).empty());  // (一直線)
}

RM_TEST(TilemapCollisionMergesConnectedCellsIntoBoxes) {
    const CollisionTable table(ShapeSet());
    // 床一面 (32 マス x 2 行): 箱 1 つ。
    std::vector<TileValue> floor = EmptyChunk();
    for (int x = 0; x < 32; ++x) {
        Put(floor, x, 0, MakeTile(1, 0, 0));
        Put(floor, x, 1, MakeTile(1, 0, 0));
    }
    ChunkCollision c = CollideChunk(floor, {0, 0}, {1, 1}, table);
    CHECK(c.boxes.size() == 1 && c.polygons.empty());
    CHECK((c.boxes[0] == CollisionBox{{0, 0}, {32, 2}}));
    // L 字: 箱 2 つ。
    std::vector<TileValue> el = EmptyChunk();
    Put(el, 0, 0, MakeTile(1, 0, 0));
    Put(el, 1, 0, MakeTile(1, 0, 0));
    Put(el, 0, 1, MakeTile(1, 0, 0));
    c = CollideChunk(el, {0, 0}, {1, 1}, table);
    CHECK(c.boxes.size() == 2);
    // 穴のある 3 x 3: 箱 4 つ、面積 8 マス。
    std::vector<TileValue> ring = EmptyChunk();
    for (int y = 0; y < 3; ++y) {
        for (int x = 0; x < 3; ++x) {
            if (x != 1 || y != 1) Put(ring, x, y, MakeTile(1, 0, 0));
        }
    }
    c = CollideChunk(ring, {0, 0}, {1, 1}, table);
    float area = 0;
    for (const auto& b : c.boxes) area += Area(b);
    CHECK(c.boxes.size() == 4 && std::fabs(area - 8) < 1e-4f);
    // 「全部」の上の「下半分」は 1 つの箱 (高さ 1.5)。左右反転した「左半分」= 右半分。
    std::vector<TileValue> half = EmptyChunk();
    Put(half, 5, 0, MakeTile(1, 0, 0));
    Put(half, 5, 1, MakeTile(1, 1, 0));
    Put(half, 10, 0, MakeTile(1, 3, 0, kFlipX));
    c = CollideChunk(half, {0, 0}, {1, 1}, table);
    CHECK(c.boxes.size() == 2);
    CHECK(std::any_of(c.boxes.begin(), c.boxes.end(), [](const CollisionBox& b) { return b == CollisionBox{{5, 0}, {6, 1.5f}}; }));
    CHECK(std::any_of(c.boxes.begin(), c.boxes.end(), [](const CollisionBox& b) { return b == CollisionBox{{10.5f, 0}, {11, 1}}; }));
    // 斜めと自分で描いた形: 1 マスずつの多角形。区画の場所・マスの大きさが効く。当たりの無いタイルは何も出さない。
    std::vector<TileValue> slopes = EmptyChunk();
    Put(slopes, 0, 0, MakeTile(1, 2, 0));
    Put(slopes, 1, 0, MakeTile(1, 4, 0));
    Put(slopes, 2, 0, MakeTile(1, 7, 0));
    c = CollideChunk(slopes, {-1, 0}, {2, 1}, table);
    CHECK(c.boxes.empty() && c.polygons.size() == 2);
    CHECK(!c.polygons.empty() && c.polygons[0][0].x <= -64 + 1e-4f);  // (区画 -1: x は -32 マス x 2 から)
}

// 自分で描く形の 2 つ目 (points2): 形の並びは 2 つ (反転も両方に)・3 点に足りない 2 つ目は無し・1 つ目が無く 2 つ目だけでも当たる・
// 四角のマスと斜めの格子の両方で当たりに 2 つの多角形・指紋が変わる・保存して読む・2 つ目だけでも既定のタイルでない。
RM_TEST(TilemapCustomShapeHasASecondPolygon) {
    TileInfo i;
    i.source = 1;
    i.shape = TileShape::Custom;
    i.points = {{0, 0}, {0.4f, 0}, {0.4f, 1}, {0, 1}};       // 左の柱
    i.points2 = {{0.6f, 0.6f}, {1, 0.6f}, {1, 0.8f}, {0.6f, 0.8f}};  // 右の離れた足場
    std::vector<std::vector<Vec2>> shapes = ShapePolygons(i, 0);
    CHECK(shapes.size() == 2 && shapes[0].size() == 4 && shapes[1].size() == 4);
    CHECK(ShapePolygon(i, 0) == shapes[0]);  // (1 つ目は今までと同じ)
    const std::vector<std::vector<Vec2>> flipped = ShapePolygons(i, kFlipX);  // (左右反転: 足場は左へ)
    CHECK(flipped.size() == 2);
    if (flipped.size() == 2) {
        float most = 0;
        for (const Vec2& p : flipped[1]) most = std::max(most, p.x);
        CHECK(most <= 0.4f + 1e-5f);
    }
    TileInfo onlySecond = i;
    onlySecond.points = {{0, 0}, {1, 1}};  // (1 つ目は形にならない)
    CHECK(ShapePolygons(onlySecond, 0).size() == 1);
    TileInfo shortSecond = i;
    shortSecond.points2 = {{0.5f, 0.5f}, {1, 1}};
    CHECK(ShapePolygons(shortSecond, 0).size() == 1);
    TileInfo full;
    full.shape = TileShape::Full;
    CHECK(ShapePolygons(full, 0).size() == 1 && ShapePolygons(TileInfo{}, 0).empty());
    Tileset set;
    set.sources.push_back({});
    SetTile(set, i);
    std::vector<TileValue> cells = EmptyChunk();
    Put(cells, 2, 3, MakeTile(1, 0, 0));
    const ChunkCollision c = CollideChunk(cells, {0, 0}, {1, 1}, CollisionTable(set));
    CHECK(c.boxes.empty() && c.polygons.size() == 2);
    if (c.polygons.size() == 2) {
        for (const Vec2& p : c.polygons[1]) CHECK(p.x >= 2.6f - 1e-4f && p.x <= 3.f + 1e-4f && p.y >= 3.6f - 1e-4f && p.y <= 3.8f + 1e-4f);
    }
    const GridGeometry iso{GridShape::Isometric, {1, 0.5f}};
    CHECK(CollideChunk(cells, {0, 0}, iso, CollisionTable(set)).polygons.size() == 2);
    Tileset onlySet;
    onlySet.sources.push_back({});
    SetTile(onlySet, onlySecond);
    CHECK(!CollisionTable(onlySet).Empty() && CollideChunk(cells, {0, 0}, {1, 1}, CollisionTable(onlySet)).polygons.size() == 1);
    const uint64_t before = CollisionTable(set).Fingerprint();
    TileInfo moved = i;
    moved.points2[0].x = 0.55f;
    SetTile(set, moved);
    CHECK(CollisionTable(set).Fingerprint() != before);
    const auto back = ReadTileset(WriteTileset(set), nullptr);
    CHECK(back && back->tiles.size() == 1 && back->tiles[0].points2.size() == 4 && back->tiles[0].points2[0].x == 0.55f);
    TileInfo bare = TileOrDefault(set, 1, 5, 5);
    bare.points2 = {{0, 0}, {1, 0}, {1, 1}};
    CHECK(!IsDefaultTile(bare));
}

RM_TEST(TilemapCollisionHasFewerShapesThanCells) {
    const CollisionTable table(ShapeSet());
    std::vector<TileValue> cells = EmptyChunk();
    size_t filled = 0;
    for (int y = 0; y < 32; ++y) {
        for (int x = 0; x < 32; ++x) {
            if ((x / 4 + y / 4) % 2 == 0) continue;  // (市松の 4 x 4 の島)
            Put(cells, x, y, MakeTile(1, 0, 0));
            ++filled;
        }
    }
    const ChunkCollision c = CollideChunk(cells, {0, 0}, {1, 1}, table);
    CHECK(c.boxes.size() * 5 < filled);  // (島 1 つ = 箱 1 つ: 64 個。マスは 512)
    CHECK(CollisionTable(Tileset{}).Empty() && CollideChunk(cells, {0, 0}, {1, 1}, CollisionTable(Tileset{})).Empty());
}

namespace {

// 床 (区画 (0, 0) の下の 1 行、「全部」) を塗った層と、その上の動く箱。タイルセットはアセットのバイトとして渡す。
struct TileWorld {
    game_production::Scene scene;
    RuntimeRegistry registry;
    game_production::AssetAccess assets;
    std::string tileset;
    int layer = 0, box = 0;
};

void MakeTileWorld(TileWorld& w, float boxX) {
    using namespace rm::game_x_tilemap;
    w.scene.SetComponentTypes({&reflect::TypeOf<space2d::Transform2D>(), &reflect::TypeOf<TileGrid>(), &reflect::TypeOf<TileLayer>(),
                               &reflect::TypeOf<physics::Rigidbody>(), &reflect::TypeOf<physics::Collider2D>()});
    Tileset set;
    set.sources.push_back({});
    TileInfo floor;
    floor.source = 1;
    floor.shape = tilemap::TileShape::Full;
    SetTile(set, floor);
    w.tileset = WriteTileset(set);
    w.assets.bytes = [&w](const AssetRef& ref) -> std::optional<std::string> {
        if (ref.guid == "tiles") return w.tileset;
        return std::nullopt;
    };
    const int grid = w.scene.Create("grid");
    w.scene.AddComponent(grid, reflect::TypeOf<space2d::Transform2D>());
    w.scene.AddComponent(grid, reflect::TypeOf<TileGrid>());
    w.layer = w.scene.Create("ground", grid);
    w.scene.AddComponent(w.layer, reflect::TypeOf<space2d::Transform2D>());
    w.scene.AddComponent(w.layer, reflect::TypeOf<TileLayer>());
    auto& layer = *static_cast<TileLayer*>(w.scene.Find(w.layer)->FindComponent(reflect::TypeOf<TileLayer>().name)->value.Get());
    layer.tileset.guid = "tiles";
    layer.chunks = {{0, 0, "65536*32,0*992"}};  // (y = 0 の行: 0 〜 32 m、上の面は 1 m)
    w.box = w.scene.Create("box");
    w.scene.AddComponent(w.box, reflect::TypeOf<space2d::Transform2D>());
    static_cast<space2d::Transform2D*>(w.scene.Find(w.box)->FindComponent(reflect::TypeOf<space2d::Transform2D>().name)->value.Get())->position = {boxX, 4};
    w.scene.AddComponent(w.box, reflect::TypeOf<physics::Collider2D>());
    w.scene.AddComponent(w.box, reflect::TypeOf<physics::Rigidbody>());
    tilemap_x_physics::RegisterRuntime(w.registry);
}

Vec2 BoxAt(TileWorld& w) {
    return static_cast<space2d::Transform2D*>(w.scene.Find(w.box)->FindComponent(reflect::TypeOf<space2d::Transform2D>().name)->value.Get())->position;
}

}  // namespace

RM_TEST(TilemapPhysicsBoxRestsOnTheTileFloor) {
    TileWorld w;
    MakeTileWorld(w, 5.5f);
    physics::PhysicsWorld world;
    std::vector<game_production::HookCall> hooks;
    for (int i = 0; i < 180; ++i) world.Step(w.scene, 1.f / 60.f, {0, -9.81f, 0}, &hooks, &w.assets, &w.registry);
    CHECK(world.StaticPieces() == 1);  // (区画 1 つ = 動かない物体 1 つ)
    const Vec2 at = BoxAt(w);
    CHECK(at.y > 1.3f && at.y < 1.7f);  // (床の上の面 1 m の上に、高さ 1 の箱の真ん中)
    // 当たった相手は層のエンティティ。
    CHECK(std::any_of(hooks.begin(), hooks.end(), [&](const game_production::HookCall& h) { return h.entity == w.box && h.other == w.layer; }));
    // 光線も層に当たる。
    const auto hit = world.Raycast({20, 5, 0}, {0, -1, 0}, 10);
    CHECK(hit && hit->entity == w.layer && std::fabs(hit->point.y - 1) < 0.05f);
}

RM_TEST(TilemapPhysicsRebuildsOnlyChangedChunksAndFollowsTheLayer) {
    TileWorld w;
    MakeTileWorld(w, -10.f);  // (箱は床の外: 落ちていく)
    physics::PhysicsWorld world;
    world.Step(w.scene, 1.f / 60.f, {0, -9.81f, 0}, nullptr, &w.assets, &w.registry);
    CHECK(world.StaticPieces() == 1);
    auto& layer = *static_cast<game_x_tilemap::TileLayer*>(w.scene.Find(w.layer)->FindComponent(reflect::TypeOf<game_x_tilemap::TileLayer>().name)->value.Get());
    // ゲーム中に区画 (-1, 0) を足す: 物体が 2 つ。消すと 1 つに戻る。
    layer.chunks.insert(layer.chunks.begin(), tilemap::TileChunk{-1, 0, "65536*32,0*992"});
    world.Step(w.scene, 1.f / 60.f, {0, -9.81f, 0}, nullptr, &w.assets, &w.registry);
    CHECK(world.StaticPieces() == 2);
    layer.chunks.erase(layer.chunks.begin());
    world.Step(w.scene, 1.f / 60.f, {0, -9.81f, 0}, nullptr, &w.assets, &w.registry);
    CHECK(world.StaticPieces() == 1);
    // 「当たりを作る」を外すと消える。層を有効でなくしても消える。
    layer.collision = false;
    world.Step(w.scene, 1.f / 60.f, {0, -9.81f, 0}, nullptr, &w.assets, &w.registry);
    CHECK(world.StaticPieces() == 0);
    layer.collision = true;
    w.scene.Find(w.layer)->data.active = false;
    world.Step(w.scene, 1.f / 60.f, {0, -9.81f, 0}, nullptr, &w.assets, &w.registry);
    CHECK(world.StaticPieces() == 0);
    // 口が無い (registry なし): 作らない。
    TileWorld w2;
    MakeTileWorld(w2, 5.5f);
    physics::PhysicsWorld none;
    none.Step(w2.scene, 1.f / 60.f, {0, -9.81f, 0}, nullptr, &w2.assets);
    CHECK(none.StaticPieces() == 0);
}

// --- 段階 3: オートタイル・ランダム・塗りつぶし・反転と回転 ------------------------------------------------

namespace {

// 絵の元 1 に、決まった並びの印を当てた組 1 (種類 1)。並びの左上は (column, row)。
void AddPreset(Tileset& t, AutoMode mode, int column, int row, int kind = 1, int other = 0) {
    for (const PresetTile& p : PresetLayout(mode, kind, other)) {
        TileInfo i = TileOrDefault(t, 1, column + p.dx, row + p.dy);
        i.autoSet = 1;
        i.autoKind = mode == AutoMode::Corners ? 0 : kind;
        i.peering.assign(p.bits.begin(), p.bits.end());
        SetTile(t, i);
    }
}

Tileset AutoTileset(AutoMode mode) {
    Tileset t;
    t.sources.push_back({});
    t.autoSets.push_back({1, "地面", mode, {{1, "草", {}}, {2, "土", {}}}});
    AddPreset(t, mode, 0, 0, 1, mode == AutoMode::Corners ? 2 : 0);
    return t;
}

// 置いたタイルの、決まった並びの中の番号 (左上から右へ)。
int PresetIndex(TileValue v, AutoMode mode) { return RowOf(v) * PresetSize(mode).x + ColumnOf(v); }
int MaskAt(const TileStore& s, Cell c, AutoMode mode) {
    const std::vector<PresetTile> p = PresetLayout(mode, 1);
    const int i = PresetIndex(s.Get(c), mode);
    if (IsEmpty(s.Get(c)) || i < 0 || i >= static_cast<int>(p.size())) return -1;
    int m = 0;
    for (int d = 0; d < kDirCount; ++d) {
        if (p[static_cast<size_t>(i)].bits[static_cast<size_t>(d)] == 1) m |= 1 << d;
    }
    return m;
}

}  // namespace

RM_TEST(TilemapAutoPresetsHaveTheStandardCounts) {
    CHECK(PresetLayout(AutoMode::Blob, 1).size() == 47);
    CHECK(PresetLayout(AutoMode::Corners, 1).size() == 16 && PresetLayout(AutoMode::Sides, 1).size() == 16);
    CHECK((PresetSize(AutoMode::Blob) == Cell{8, 6}) && (PresetSize(AutoMode::Sides) == Cell{4, 4}));
    const std::vector<PresetTile> corners = PresetLayout(AutoMode::Corners, 1, 2);
    CHECK(corners[0].bits[kDirNE] == 2 && corners[15].bits[kDirSW] == 1 && corners[15].bits[kDirN] == 0);  // (角だけ。立たない角はもう一方)
    const std::vector<PresetTile> blob = PresetLayout(AutoMode::Blob, 1);
    CHECK(blob.back().dx == 6 && blob.back().dy == 5);  // (47 枚目は 7 列目・6 行目)
}

RM_TEST(TilemapAutoBlobConnectsAndReresolvesNeighbours) {
    const Tileset t = AutoTileset(AutoMode::Blob);
    const AutoTable table(t);
    TileStore s;
    ChunkSet touched;
    CHECK(PaintAuto(s, std::vector<Cell>{{0, 0}}, 1, 1, table, touched));
    CHECK(MaskAt(s, {0, 0}, AutoMode::Blob) == 0);  // (1 つ: どこにもつながらない)
    // 3 x 3 を塗る: 真ん中は全部つながる (255)、角は 2 辺と斜め。
    CHECK(PaintAuto(s, paint::RectCells({-1, -1}, {1, 1}), 1, 1, table, touched));
    CHECK(MaskAt(s, {0, 0}, AutoMode::Blob) == 255);
    CHECK(MaskAt(s, {-1, 1}, AutoMode::Blob) == (4 | 8 | 16));  // (左上の角: 右・右下・下)
    CHECK(MaskAt(s, {0, 1}, AutoMode::Blob) == (4 | 8 | 16 | 32 | 64));
    // 真ん中を消す: まわりは選び直され、真ん中への向きが外れる。
    CHECK(EraseWithAuto(s, std::vector<Cell>{{0, 0}}, table, touched));
    CHECK(IsEmpty(s.Get({0, 0})));
    CHECK(MaskAt(s, {0, 1}, AutoMode::Blob) == (4 | 64));       // (上の真ん中: 左右だけ)
    CHECK(MaskAt(s, {-1, 1}, AutoMode::Blob) == (4 | 16));      // (斜めの先は空: 斜めは外れる)
    CHECK(!PaintAuto(s, std::vector<Cell>{{5, 5}}, 1, 3, table, touched));  // (印の無い種類: 何もしない)
    // 規則を変えた後の塗り直し: 何も変えていなければ変わらない。
    ChunkSet again;
    CHECK(!RepaintAuto(s, table, again) && again.empty());
}

RM_TEST(TilemapAutoSidesAndCorners) {
    const Tileset sides = AutoTileset(AutoMode::Sides);
    const AutoTable st(sides);
    TileStore s;
    ChunkSet touched;
    PaintAuto(s, std::vector<Cell>{{0, 0}, {1, 0}, {1, 1}}, 1, 1, st, touched);  // (L 字の柵)
    CHECK(MaskAt(s, {0, 0}, AutoMode::Sides) == (1 << kDirE));
    CHECK(MaskAt(s, {1, 0}, AutoMode::Sides) == ((1 << kDirW) | (1 << kDirN)));
    CHECK(MaskAt(s, {1, 1}, AutoMode::Sides) == (1 << kDirS));
    // 角: 土 (種類 2) で敷いた所に草を 1 マス塗る: そのマスは全部草、隣は境目の絵になる。
    const Tileset corners = AutoTileset(AutoMode::Corners);
    const AutoTable ct(corners);
    TileStore g;
    CHECK(PaintAuto(g, paint::RectCells({-2, -2}, {2, 2}), 1, 2, ct, touched));
    CHECK(PaintAuto(g, std::vector<Cell>{{0, 0}}, 1, 1, ct, touched));
    const AutoTable::Info* mid = ct.InfoOf(g.Get({0, 0}));
    CHECK(mid && mid->kind == 1);
    const AutoTable::Info* east = ct.InfoOf(g.Get({1, 0}));
    CHECK(east && east->bits[kDirNW] == 1 && east->bits[kDirSW] == 1 && east->bits[kDirNE] == 2 && east->bits[kDirSE] == 2);
    const AutoTable::Info* northEast = ct.InfoOf(g.Get({1, 1}));
    CHECK(northEast && northEast->bits[kDirSW] == 1 && northEast->bits[kDirNE] == 2 && northEast->bits[kDirNW] == 2);
    CHECK(ct.InfoOf(g.Get({2, 0}))->kind == 2);  // (2 つ離れた所は変わらない)
    CHECK(ct.SampleOf(1, 1) == MakeTile(1, 3, 3) && ct.HasTiles(1, 2));
}

RM_TEST(TilemapAutoPicksByWeightAndPosition) {
    Tileset t;
    t.sources.push_back({});
    t.autoSets.push_back({1, "水", AutoMode::Blob, {{1, "水", {}}}});
    for (int col = 0; col < 2; ++col) {  // (同じ印の 2 枚。重み 1 と 3)
        TileInfo i = TileOrDefault(t, 1, col, 0);
        i.autoSet = 1;
        i.autoKind = 1;
        i.peering.assign(kDirCount, 0);
        i.weight = col == 0 ? 1.f : 3.f;
        SetTile(t, i);
    }
    const AutoTable table(t);
    int second = 0;
    for (int x = 0; x < 400; ++x) {
        const TileValue v = table.Pick(1, 1, {}, {x, 0});
        CHECK(v == table.Pick(1, 1, {}, {x, 0}));  // (同じ場所は同じ結果)
        second += ColumnOf(v) == 1 ? 1 : 0;
    }
    CHECK(second > 240 && second < 360);  // (およそ 3 / 4)
    const std::vector<std::pair<TileValue, float>> none{{7, 0.f}, {9, 0.f}};
    CHECK(PickRandom(none, {1, 1}, 1) != 0);  // (重みが全部 0: 同じ重みとして)
}

RM_TEST(TilemapFloodFillStopsAtWallsAndBounds) {
    TileStore s;
    for (int y = 0; y <= 4; ++y) s.Set({2, y}, 1u << 16);  // (縦の壁)
    auto same = [&](Cell c) { return s.Get(c) == 0; };
    const std::vector<Cell> left = paint::FloodCells({0, 0}, {0, 0}, {4, 4}, same);
    CHECK(left.size() == 10);  // (壁の左の 2 x 5)
    CHECK(paint::FloodCells({2, 0}, {0, 0}, {4, 4}, same).empty());   // (始まりが壁)
    CHECK(paint::FloodCells({9, 9}, {0, 0}, {4, 4}, same).empty());   // (範囲の外)
    bool over = false;
    CHECK(paint::FloodCells({0, 0}, {0, 0}, {2000, 2000}, [](Cell) { return true; }, &over).empty() && over);  // (上限)
}

RM_TEST(TilemapStampsTurnAndFlip) {
    const TileValue v = MakeTile(1, 2, 3);
    CHECK(TurnTile(TurnTile(v, TileTurn::FlipX), TileTurn::FlipX) == v);
    CHECK(TurnTile(v, TileTurn::FlipX) == (v | kFlipX));
    TileValue r = v;
    for (int i = 0; i < 4; ++i) r = TurnTile(r, TileTurn::Clockwise);
    CHECK(r == v);
    CHECK(TurnTile(v, TileTurn::Clockwise) == (v | kFlipDiagonal | kFlipX));  // (Tiled の 90 度と同じ)
    const Stamp s = StampOfTiles(1, 0, 0, 2, 1);  // (左: 0 列、右: 1 列)
    const Stamp turned = RotateStamp(s);
    CHECK(turned.width == 1 && turned.height == 2);
    CHECK(ColumnOf(turned.At(0, 0)) == 0 && ColumnOf(turned.At(0, 1)) == 1);  // (時計回り: 左が上に)
    const Stamp mirrored = FlipStampX(s);
    CHECK(ColumnOf(mirrored.At(0, 0)) == 1 && (mirrored.At(0, 0) & kFlipX));
    const Stamp upside = FlipStampY(StampOfTiles(1, 0, 0, 1, 2));
    CHECK(RowOf(upside.At(0, 0)) == 1 && (upside.At(0, 0) & kFlipY));
}

RM_TEST(TilemapAutoSetsSaveAndFixIds) {
    const std::string text =
        R"({"kind": "rm_engine.tileset", "autoSets": [{"id": 1, "name": "地面", "mode": "Corners", "later": 5,)"
        R"( "kinds": [{"id": 1}, {"id": 1}]}, {"id": 1, "kinds": []}],)"
        R"( "tiles": [{"source": 1, "autoSet": 1, "peering": [0,1,0,1,0,1,0,1], "weight": 2}]})";
    reflect::Unknowns u;
    std::string err;
    auto t = ReadTileset(text, &err, &u);
    CHECK(t && t->autoSets.size() == 2);
    if (!t) return;
    CHECK(t->autoSets[0].mode == AutoMode::Corners && t->autoSets[0].kinds[1].id == 2 && t->autoSets[1].id == 2);  // (番号の重なりを直す)
    CHECK(t->tiles.size() == 1 && t->tiles[0].peering.size() == 8 && t->tiles[0].weight == 2);
    const auto back = json::Parse(WriteTileset(*t, &u));
    CHECK(back && back->Get("autoSets").At(0).Get("later").AsInt() == 5);
}

// --- 段階 4: 動くタイル・スクリプト・セーブ -------------------------------------------------------

namespace {

Tileset MovingSet() {
    Tileset t;
    t.sources.push_back({});
    TileInfo water;
    water.source = 1;
    water.column = 1;
    water.name = "水";
    water.motion.frames = FramesOfRect(1, 0, 3, 1);
    water.motion.framesPerSecond = 2;
    SetTile(t, water);
    TileInfo wall;
    wall.source = 1;
    wall.name = "壁";
    wall.tags = {"壊せる"};
    wall.data = {{"かたさ", "3"}};
    SetTile(t, wall);
    t.fields.push_back({"かたさ", TileFieldKind::Int, "1"});
    AutoSet a;
    a.id = 1;
    a.mode = AutoMode::Sides;
    a.kinds.push_back({1, "草", {0, 1, 0, 1}});
    t.autoSets.push_back(a);
    TileInfo grass;
    grass.source = 1;
    grass.column = 5;
    grass.autoSet = 1;
    grass.autoKind = 1;
    grass.peering.assign(8, 0);
    SetTile(t, grass);
    return t;
}

}  // namespace

RM_TEST(TilemapMotionPicksFramesByTimeAndKeepsFlips) {
    const Tileset set = MovingSet();
    const TileMotion motion(set);
    const TileValue water = MakeTile(1, 1, 0);
    CHECK(motion.Moves(water) && motion.Moves(water | kFlipX) && !motion.Moves(MakeTile(1, 0, 0)) && !motion.Moves(MakeTile(1, 2, 0)));
    CHECK(motion.At(water, 0.0) == water && motion.At(water, 0.6) == MakeTile(1, 2, 0) && motion.At(water, 1.2) == MakeTile(1, 3, 0));
    CHECK(motion.At(water, 1.6) == water);  // (繰り返す)
    CHECK(motion.At(water | kFlipY, 0.6) == (MakeTile(1, 2, 0) | kFlipY));
    CHECK(motion.At(MakeTile(1, 0, 0), 5) == MakeTile(1, 0, 0));
    CHECK(FramesOfRect(2, 1, 2, 2) == (std::vector<int>{PackFrame(2, 1), PackFrame(3, 1), PackFrame(2, 2), PackFrame(3, 2)}));
    // 動きだけのタイルも既定ではない。書いて読んでも同じ。
    TileInfo only = TileOrDefault(set, 1, 7, 0);
    only.motion.frames = {PackFrame(7, 0), PackFrame(8, 0)};
    CHECK(!IsDefaultTile(only));
    const auto back = ReadTileset(WriteTileset(set), nullptr);
    CHECK(back && TileMotion(*back).At(water, 0.6) == MakeTile(1, 2, 0));
}

namespace {

// グリッドと層 1 つ (層に「セーブする」)。
struct SaveScene {
    rm::game_production::Scene scene;
    int layer = 0;
};

SaveScene MakeSaveScene() {
    using namespace rm::game_production;
    SaveScene s;
    s.scene.SetComponentTypes({&rm::reflect::TypeOf<rm::game_x_tilemap::TileGrid>(), &rm::reflect::TypeOf<rm::game_x_tilemap::TileLayer>(),
                               &rm::reflect::TypeOf<rm::space2d::Transform2D>(), &rm::reflect::TypeOf<Saveable>()},
                              {});
    const int grid = s.scene.Create("タイルマップ");
    s.scene.AddComponent(grid, rm::reflect::TypeOf<rm::game_x_tilemap::TileGrid>());
    s.scene.AddComponent(grid, rm::reflect::TypeOf<rm::space2d::Transform2D>());
    s.layer = s.scene.Create("地面", grid);
    s.scene.AddComponent(s.layer, rm::reflect::TypeOf<rm::game_x_tilemap::TileLayer>());
    s.scene.AddComponent(s.layer, rm::reflect::TypeOf<rm::space2d::Transform2D>());
    s.scene.AddComponent(s.layer, rm::reflect::TypeOf<Saveable>());
    return s;
}

rm::game_x_tilemap::TileLayer& Layer(rm::game_production::Scene& scene, int id) {
    return *static_cast<rm::game_x_tilemap::TileLayer*>(scene.Find(id)->FindComponent(rm::reflect::TypeOf<rm::game_x_tilemap::TileLayer>().name)->value.Get());
}

}  // namespace

RM_TEST(TilemapWorldSaveKeepsOnlyChangedChunks) {
    using namespace rm::game_production;
    SaveScene s = MakeSaveScene();
    TileStore store;
    store.Set({0, 0}, MakeTile(1, 0, 0));
    store.Set({40, 0}, MakeTile(1, 1, 0));
    store.Set({0, 40}, MakeTile(1, 2, 0));
    Layer(s.scene, s.layer).chunks = store.Save();
    const Scene loaded = s.scene;
    const std::vector<const WorldSavePartInfo*> parts{&rm::game_x_tilemap::TileSavePart()};
    const rm::json::Value baselines = WorldBaselines(loaded, parts);
    const int base = s.scene.NextId();
    // ゲームの中で: (0, 0) の区画を変え、(40, 0) を空にする。(0, 40) はそのまま。
    TileStore now;
    now.Load(Layer(s.scene, s.layer).chunks);
    now.Set({1, 0}, MakeTile(1, 3, 0));
    now.Set({40, 0}, 0);
    Layer(s.scene, s.layer).chunks = now.Save();
    const rm::json::Value world = CaptureWorld(s.scene, base, {}, {}, {}, parts, &baselines);
    const rm::json::Value& layers = world.Get("parts").Get("rm_engine.game_x_tilemap").Get("layers");
    CHECK(layers.Items().size() == 1 && layers.Items()[0].Get("chunks").Items().size() == 2);
    CHECK(layers.Items()[0].Find("layer") == nullptr);  // (「全部の部品の値」でなければ欄は書かない)
    Scene back = loaded;
    rm::reflect::Warnings warnings;
    ApplyWorld(back, world, {}, warnings, parts);
    CHECK(warnings.empty());
    TileStore got;
    got.Load(Layer(back, s.layer).chunks);
    CHECK(got.Get({0, 0}) == MakeTile(1, 0, 0) && got.Get({1, 0}) == MakeTile(1, 3, 0) && got.Get({40, 0}) == 0 && got.Get({0, 40}) == MakeTile(1, 2, 0));
    // 何も変えていなければ "parts" に層は出ない。「全部の部品の値」なら欄も書き、部品は "components" に入らない。
    Scene same = loaded;
    CHECK(CaptureWorld(same, base, {}, {}, {}, parts, &baselines).Get("parts").Get("rm_engine.game_x_tilemap").IsNull());
    static_cast<Saveable*>(same.Find(s.layer)->FindComponent(rm::reflect::TypeOf<Saveable>().name)->value.Get())->everything = true;
    Layer(same, s.layer).order = 7;
    const rm::json::Value all = CaptureWorld(same, base, {}, {}, {}, parts, &baselines);
    const std::string text = rm::json::Write(all.Get("entities"));
    CHECK(text.find("TileLayer") == std::string::npos);
    Scene again = loaded;
    ApplyWorld(again, all, {}, warnings, parts);
    CHECK(Layer(again, s.layer).order == 7 && Layer(again, s.layer).chunks.size() == 3);
}

RM_TEST(TilemapScriptReadsWritesAndPaints) {
    using namespace rm::game_production;
    SaveScene s = MakeSaveScene();
    const std::string bytes = WriteTileset(MovingSet());
    ScriptWorld world;
    world.scene = &s.scene;
    world.asset = [&](const rm::AssetRef&) -> std::optional<std::string> { return bytes; };
    Layer(s.scene, s.layer).tileset = rm::AssetRef{"0123456789abcdef0123456789abcdef"};
    const auto& part = rm::game_x_tilemap::ScriptTilemapPart();
    const auto& api = *static_cast<const RmTilemapApi*>(part.table);
    const uint64_t id = static_cast<uint64_t>(s.layer);
    CHECK(api.has(&world, id) && !api.has(&world, 9999));
    const int32_t c[2] = {-3, 2};
    const float point[2] = {-2.5f, 2.5f};
    int32_t cell[2] = {};
    CHECK(api.cellAt(&world, id, point, cell) && cell[0] == -3 && cell[1] == 2);
    float center[2] = {};
    CHECK(api.cellCenter(&world, id, c, center) && center[0] == -2.5f && center[1] == 2.5f);
    const uint32_t wall = api.tileNamed(&world, id, "壁");
    CHECK(wall == MakeTile(1, 0, 0) && api.tileNamed(&world, id, "無い") == 0);
    CHECK(api.set(&world, id, c, wall) && !api.set(&world, id, c, wall) && api.get(&world, id, c) == wall);
    char buf[64] = {};
    CHECK(api.hasTag(&world, id, wall, "壊せる") && !api.hasTag(&world, id, wall, "氷"));
    CHECK(api.data(&world, id, wall, "かたさ", buf, sizeof(buf)) == 1 && std::string(buf) == "3");
    CHECK(api.name(&world, id, wall, buf, sizeof(buf)) > 0 && std::string(buf) == "壁");
    CHECK(api.set(&world, id, c, 0) && Layer(s.scene, s.layer).chunks.empty());  // (空の区画は持たない)
    const int32_t lo[2] = {0, 0}, hi[2] = {39, 1};
    CHECK(api.fill(&world, id, lo, hi, wall) && Layer(s.scene, s.layer).chunks.size() == 2);
    const int32_t far[2] = {70, 70};
    CHECK(api.paint(&world, id, far, "草") && api.get(&world, id, far) == MakeTile(1, 5, 0));
    CHECK(api.kind(&world, id, api.get(&world, id, far), buf, sizeof(buf)) > 0 && std::string(buf) == "草");
    CHECK(api.paint(&world, id, far, "") && api.get(&world, id, far) == 0);
}

// --- 段階 4 の後: 当たりの性質 (すり抜け床・ベルト) と仕掛けのタイル (ばね・壊せる・中身の箱) --------------------

namespace {

// 床のタイルの情報を `change` で変えた TileWorld。箱は `start` から速さ `velocity` で。
void MakeGimmickWorld(TileWorld& w, Vec2 start, const std::function<void(TileInfo&)>& change, const std::function<void(Tileset&)>& more = {}) {
    MakeTileWorld(w, start.x);
    Tileset set;
    set.sources.push_back({});
    TileInfo floor;
    floor.source = 1;
    floor.shape = tilemap::TileShape::Full;
    change(floor);
    SetTile(set, floor);
    if (more) more(set);
    w.tileset = WriteTileset(set);
    static_cast<space2d::Transform2D*>(w.scene.Find(w.box)->FindComponent(reflect::TypeOf<space2d::Transform2D>().name)->value.Get())->position = start;
}

// 物理と仕掛けのシステムを 1/60 秒ずつ `steps` 回。起きたイベントの名前を返す。
std::vector<std::string> RunSteps(TileWorld& w, int steps, Vec2 velocity = {0, 0}) {
    std::vector<std::string> names;
    std::vector<game_production::HookCall> hooks;
    std::vector<game_production::SystemEvent> events;
    for (int i = 0; i < steps; ++i) {
        game_production::SystemContext ctx{w.scene};
        ctx.dt = 1.f / 60.f;
        ctx.assets = &w.assets;
        ctx.registry = &w.registry;
        ctx.hooks = &hooks;
        ctx.events = &events;
        if (i == 0 && (velocity.x != 0 || velocity.y != 0)) physics::WorldOf(w.scene).SetVelocity(w.scene, w.box, {velocity.x, velocity.y, 0});
        physics::RunPhysics(ctx);
        tilemap_x_physics::RunTileGimmicks(ctx);
    }
    for (const auto& e : events) names.push_back(e.name + " " + e.text);
    return names;
}

TileValue CellOfLayer(TileWorld& w, Cell c) {
    const auto& layer = *static_cast<game_x_tilemap::TileLayer*>(w.scene.Find(w.layer)->FindComponent(reflect::TypeOf<game_x_tilemap::TileLayer>().name)->value.Get());
    TileStore store;
    store.Load(layer.chunks);
    return store.Get(c);
}

}  // namespace

RM_TEST(TilemapOneWayFloorLetsThingsThroughFromBelow) {
    TileWorld w;
    MakeGimmickWorld(w, {5.5f, -2.f}, [](TileInfo& t) { t.oneWay = true; });
    RunSteps(w, 30, {0, 12});
    CHECK(BoxAt(w).y > 1.6f);  // (下から通り抜けた)
    RunSteps(w, 240);
    CHECK(BoxAt(w).y > 1.3f && BoxAt(w).y < 1.7f);  // (上からは乗る)
    // ふつうの床なら下からはぶつかって戻る。
    TileWorld solid;
    MakeGimmickWorld(solid, {5.5f, -2.f}, [](TileInfo&) {});
    RunSteps(solid, 30, {0, 12});
    CHECK(BoxAt(solid).y < 0.f);
}

RM_TEST(TilemapConveyorCarriesAndSpringLaunches) {
    TileWorld belt;
    MakeGimmickWorld(belt, {5.5f, 1.6f}, [](TileInfo& t) {
        t.gimmick = tilemap::TileGimmick::Conveyor;
        t.beltSpeed = 3;
        t.friction = 1;
    });
    RunSteps(belt, 120);
    CHECK(BoxAt(belt).x > 8.f && BoxAt(belt).y > 1.3f);
    TileWorld spring;
    MakeGimmickWorld(spring, {5.5f, 3.f}, [](TileInfo& t) {
        t.gimmick = tilemap::TileGimmick::Spring;
        t.springSpeed = 10;
    });
    float top = 0;
    std::vector<std::string> events;
    for (int i = 0; i < 90; ++i) {
        for (std::string& e : RunSteps(spring, 1)) events.push_back(e);
        if (i > 30) top = std::max(top, BoxAt(spring).y);
    }
    CHECK(top > 4.f);  // (3 m から落ちて、もっと高く跳ぶ)
    CHECK(!events.empty() && events.front() == "TileSpring 5,0");
}

RM_TEST(TilemapFlippedConveyorCarriesTheOtherWay) {
    CHECK(std::fabs(FlipDirection({3, 0}, kFlipX).x + 3) < 1e-4f && std::fabs(FlipDirection({3, 0}, kFlipY).x - 3) < 1e-4f);
    const Vec2 turned = FlipDirection({3, 0}, kFlipDiagonal);  // (斜め: 縦に運ぶ)
    CHECK(std::fabs(turned.x) < 1e-4f && std::fabs(std::fabs(turned.y) - 3) < 1e-4f);
    // 左右反転して置いたベルトは左へ運ぶ。
    TileWorld belt;
    MakeGimmickWorld(belt, {20.5f, 1.6f}, [](TileInfo& t) {
        t.gimmick = tilemap::TileGimmick::Conveyor;
        t.beltSpeed = 3;
        t.friction = 1;
    });
    auto& layer = *static_cast<game_x_tilemap::TileLayer*>(
        belt.scene.Find(belt.layer)->FindComponent(reflect::TypeOf<game_x_tilemap::TileLayer>().name)->value.Get());
    layer.chunks = {{0, 0, std::to_string(MakeTile(1, 0, 0, kFlipX)) + "*32,0*992"}};
    RunSteps(belt, 120);
    CHECK(BoxAt(belt).x < 18.f && BoxAt(belt).y > 1.3f);
}

RM_TEST(TilemapBreakableAndItemBlocksWorkWhenHitFromBelow) {
    TileWorld w;
    MakeGimmickWorld(w, {5.5f, -2.f}, [](TileInfo& t) { t.gimmick = tilemap::TileGimmick::Break; });
    const std::vector<std::string> events = RunSteps(w, 40, {0, 10});
    CHECK(events == std::vector<std::string>{"TileBroken 5,0"});
    CHECK(CellOfLayer(w, {5, 0}) == 0 && CellOfLayer(w, {4, 0}) == MakeTile(1, 0, 0));
    // 上に乗っても壊れない (下からだけ)。
    TileWorld above;
    MakeGimmickWorld(above, {5.5f, 4.f}, [](TileInfo& t) { t.gimmick = tilemap::TileGimmick::Break; });
    CHECK(RunSteps(above, 90).empty() && CellOfLayer(above, {5, 0}) == MakeTile(1, 0, 0));
    // 中身の箱: 叩くと「叩いた後のタイル」になる (1 回だけ)。
    TileWorld item;
    MakeGimmickWorld(
        item, {5.5f, -2.f},
        [](TileInfo& t) {
            t.gimmick = tilemap::TileGimmick::Box;
            t.after = "空の箱";
        },
        [](Tileset& set) {
            TileInfo used;
            used.source = 1;
            used.column = 1;
            used.shape = tilemap::TileShape::Full;
            used.name = "空の箱";
            SetTile(set, used);
        });
    CHECK(RunSteps(item, 40, {0, 10}) == std::vector<std::string>{"TileOpened 5,0"});
    CHECK(CellOfLayer(item, {5, 0}) == MakeTile(1, 1, 0));
    CHECK(RunSteps(item, 60, {0, 10}).empty());
}

// --- 2D のキャラクター (部品「キャラクター」を Transform 2D に) ------------------------------------------

namespace {

// 床のタイル (性質は `change`) と、2D のキャラクター (足元を `feet` に)。
struct CharacterWorld {
    TileWorld w;
    int hero = 0;
};

void MakeCharacterWorld(CharacterWorld& c, Vec2 feet, const std::function<void(TileInfo&)>& change = [](TileInfo&) {}) {
    MakeGimmickWorld(c.w, {-30.f, 50.f}, change);  // (箱は遠くへ)
    game_production::Scene& scene = c.w.scene;
    scene.SetComponentTypes({&reflect::TypeOf<space2d::Transform2D>(), &reflect::TypeOf<game_x_tilemap::TileGrid>(), &reflect::TypeOf<game_x_tilemap::TileLayer>(),
                             &reflect::TypeOf<physics::Rigidbody>(), &reflect::TypeOf<physics::Collider2D>(), &reflect::TypeOf<physics::Character>()});
    c.hero = scene.Create("hero");
    scene.AddComponent(c.hero, reflect::TypeOf<space2d::Transform2D>());
    static_cast<space2d::Transform2D*>(scene.Find(c.hero)->FindComponent(reflect::TypeOf<space2d::Transform2D>().name)->value.Get())->position = feet;
    scene.AddComponent(c.hero, reflect::TypeOf<physics::Character>());
}

Vec2 HeroAt(CharacterWorld& c) {
    return static_cast<space2d::Transform2D*>(c.w.scene.Find(c.hero)->FindComponent(reflect::TypeOf<space2d::Transform2D>().name)->value.Get())->position;
}

}  // namespace

RM_TEST(TilemapCharacter2DStandsWalksJumpsAndRidesTheBelt) {
    CharacterWorld c;
    MakeCharacterWorld(c, {5.5f, 3.f});
    RunSteps(c.w, 90);
    physics::PhysicsWorld& world = physics::WorldOf(c.w.scene);
    CHECK(world.Characters() == 1 && world.Grounded(c.hero) && std::fabs(HeroAt(c).y - 1.f) < 0.1f && std::fabs(HeroAt(c).x - 5.5f) < 0.05f);
    world.Move(c.w.scene, c.hero, {3, 0, 0});
    RunSteps(c.w, 60);
    CHECK(HeroAt(c).x > 8.f && world.Grounded(c.hero));
    world.Move(c.w.scene, c.hero, {0, 0, 0});
    world.Jump(c.w.scene, c.hero, 6);
    RunSteps(c.w, 20);
    CHECK(HeroAt(c).y > 2.f && !world.Grounded(c.hero));
    RunSteps(c.w, 90);
    CHECK(world.Grounded(c.hero));
    CharacterWorld belt;
    MakeCharacterWorld(belt, {5.5f, 1.05f}, [](TileInfo& t) {
        t.gimmick = tilemap::TileGimmick::Conveyor;
        t.beltSpeed = 2;
    });
    RunSteps(belt.w, 120);
    CHECK(HeroAt(belt).x > 8.f);
}

RM_TEST(TilemapCharacter2DPassesOneWayFloorsBreaksAndSprings) {
    // すり抜け床: 下から飛ばすと通り抜けて上に立つ。
    CharacterWorld oneway;
    MakeCharacterWorld(oneway, {5.5f, -4.f}, [](TileInfo& t) { t.oneWay = true; });
    RunSteps(oneway.w, 1);
    physics::WorldOf(oneway.w.scene).Launch(oneway.w.scene, oneway.hero, {0, 13, 0});
    RunSteps(oneway.w, 180);
    CHECK(physics::WorldOf(oneway.w.scene).Grounded(oneway.hero) && std::fabs(HeroAt(oneway).y - 1.f) < 0.1f);
    // 壊せるタイル: 下から頭で叩くと壊れて、落ちる (天井に張り付かない)。
    CharacterWorld hit;
    MakeCharacterWorld(hit, {5.5f, -4.f}, [](TileInfo& t) { t.gimmick = tilemap::TileGimmick::Break; });
    RunSteps(hit.w, 1);
    physics::WorldOf(hit.w.scene).Launch(hit.w.scene, hit.hero, {0, 11, 0});
    const std::vector<std::string> events = RunSteps(hit.w, 40);
    CHECK(events == std::vector<std::string>{"TileBroken 5,0"} && CellOfLayer(hit.w, {5, 0}) == 0);
    CHECK(HeroAt(hit).y < -2.f);
    // ばね: 落ちると高く跳ぶ。
    CharacterWorld spring;
    MakeCharacterWorld(spring, {5.5f, 3.f}, [](TileInfo& t) {
        t.gimmick = tilemap::TileGimmick::Spring;
        t.springSpeed = 9;
    });
    float top = 0;
    for (int i = 0; i < 90; ++i) {
        RunSteps(spring.w, 1);
        if (i > 30) top = std::max(top, HeroAt(spring).y);
    }
    CHECK(top > 4.f);
}

// --- 段階 6: とても大きなマップ (区画を外のファイルに・まわりだけ読む) ------------------------------------

namespace {

TileValue TileStoreGet(const rm::game_x_tilemap::TileLayer& layer, Cell c) {
    TileStore store;
    store.Load(layer.chunks);
    return store.Get(c);
}

rm::json::Value ExternalScene(SaveScene& s) {
    static_cast<rm::game_x_tilemap::TileGrid*>(s.scene.Find(s.scene.Find(s.layer)->data.parent)->FindComponent(
        rm::reflect::TypeOf<rm::game_x_tilemap::TileGrid>().name)->value.Get())->externalData = true;
    TileStore store;
    for (int x = 0; x < 20 * kChunkSize; x += kChunkSize) store.Set({x, 0}, MakeTile(1, 0, 0));  // 区画 0〜19
    Layer(s.scene, s.layer).chunks = store.Save();
    return s.scene.Save();
}

}  // namespace

RM_TEST(TilemapExternalChunksSplitAndJoin) {
    using namespace rm::game_production;
    SaveScene s = MakeSaveScene();
    rm::json::Value doc = ExternalScene(s);
    const rm::json::Value full = doc;
    RuntimeRegistry registry;
    registry.Contribute(kSceneDataPoint, rm::game_x_tilemap::TileSceneData());
    std::vector<SceneDataFile> files;
    SplitSceneData(doc, registry, "abc", files);
    CHECK(files.size() == 20 && files[0].path == "SceneData/abc/" + std::to_string(s.layer) + "/0_0.rmdata" && files[0].bytes);
    CHECK(rm::json::Write(doc).find("\"cells\"") == std::string::npos);
    CHECK(SceneDataPaths(doc, registry).size() == 20);
    // 読み戻すと元どおり。
    std::map<std::string, std::string> disk;
    for (const auto& f : files) disk[f.path] = *f.bytes;
    std::vector<std::string> warnings;
    rm::json::Value back = doc;
    JoinSceneData(back, registry, [&](const std::string& p) -> std::optional<std::string> { return disk.contains(p) ? std::optional(disk[p]) : std::nullopt; }, warnings);
    CHECK(warnings.empty());
    Scene a, b;
    a.SetComponentTypes(s.scene.ComponentTypes(), {});
    b.SetComponentTypes(s.scene.ComponentTypes(), {});
    a.Load(full);
    b.Load(back);
    CHECK(Layer(b, s.layer).chunks.size() == 20 && Layer(b, s.layer).external.empty() && rm::json::Write(a.Save()) == rm::json::Write(b.Save()));
    // 読めないファイルは指したまま残り、次の保存でも消さない。
    disk.erase(files[3].path);
    rm::json::Value partial = doc;
    JoinSceneData(partial, registry, [&](const std::string& p) -> std::optional<std::string> { return disk.contains(p) ? std::optional(disk[p]) : std::nullopt; }, warnings);
    CHECK(warnings.size() == 1);
    std::vector<SceneDataFile> again;
    SplitSceneData(partial, registry, "abc", again);
    CHECK(again.size() == 20 && std::count_if(again.begin(), again.end(), [](const SceneDataFile& f) { return !f.bytes; }) == 1);
}

RM_TEST(TilemapStreamLoadsAroundTheCameraAndKeepsChanges) {
    using namespace rm::game_production;
    SaveScene s = MakeSaveScene();
    rm::json::Value doc = ExternalScene(s);
    RuntimeRegistry registry;
    registry.Contribute(kSceneDataPoint, rm::game_x_tilemap::TileSceneData());
    std::vector<SceneDataFile> files;
    SplitSceneData(doc, registry, "abc", files);
    std::map<std::string, std::string> pack;
    for (const auto& f : files) pack[f.path] = *f.bytes;
    Scene game;
    game.SetComponentTypes(s.scene.ComponentTypes(), {});
    game.Load(doc);  // (ゲームは戻さない)
    const int camera = game.Create("camera");
    game.AddComponent(camera, rm::reflect::TypeOf<rm::space2d::Transform2D>());
    auto& at = *static_cast<rm::space2d::Transform2D*>(game.Find(camera)->FindComponent(rm::reflect::TypeOf<rm::space2d::Transform2D>().name)->value.Get());
    at.position = {16, 0};
    AssetAccess assets;
    assets.path = [&](std::string_view p) -> std::optional<std::string> {
        const auto it = pack.find(std::string(p));
        return it == pack.end() ? std::nullopt : std::optional(it->second);
    };
    auto run = [&] {
        SystemContext ctx{game};
        ctx.camera = static_cast<uint64_t>(camera);
        ctx.assets = &assets;
        rm::game_x_tilemap::RunTileStream(ctx);
    };
    CHECK(Layer(game, s.layer).chunks.empty());
    run();
    CHECK(Layer(game, s.layer).chunks.size() == 4);  // (区画 0〜3)
    // 区画 1 を変える (中身を全部消す): 手放さない・読み直さない。
    rm::game_x_tilemap::SetLayerChunk(Layer(game, s.layer), 1, 0, "");
    at.position = {16.f * 32.f, 0};  // 遠くへ (区画 16)
    run();
    const auto& chunks = Layer(game, s.layer).chunks;
    CHECK(chunks.size() == 8 && std::any_of(chunks.begin(), chunks.end(), [](const TileChunk& c) { return c.x == 1; }));  // 13〜19 と、変えた 1
    at.position = {16, 0};
    run();
    CHECK(TileStoreGet(Layer(game, s.layer), {32, 0}) == 0 && TileStoreGet(Layer(game, s.layer), {0, 0}) == MakeTile(1, 0, 0));
    // セーブ: 読んだときの印 (外の区画の指紋) と違うのは、消した区画 1 だけ。
    const std::vector<const WorldSavePartInfo*> parts{&rm::game_x_tilemap::TileSavePart()};
    Scene loaded;
    loaded.SetComponentTypes(s.scene.ComponentTypes(), {});
    loaded.Load(doc);
    const rm::json::Value baselines = WorldBaselines(loaded, parts);
    const rm::json::Value world = CaptureWorld(game, game.NextId(), {}, {}, {}, parts, &baselines);
    const rm::json::Value& layers = world.Get("parts").Get("rm_engine.game_x_tilemap").Get("layers");
    CHECK(layers.Items().size() == 1 && layers.Items()[0].Get("chunks").Items().size() == 1 &&
          layers.Items()[0].Get("chunks").Items()[0].Get("x").AsInt(-1) == 1);
}

// 動かない物 (置いただけの飾り) のまわりは読まない。動いた物のまわりは読む (当たりが要る)。
RM_TEST(TilemapStreamIgnoresThingsThatNeverMove) {
    using namespace rm::game_production;
    SaveScene s = MakeSaveScene();
    rm::json::Value doc = ExternalScene(s);
    RuntimeRegistry registry;
    registry.Contribute(kSceneDataPoint, rm::game_x_tilemap::TileSceneData());
    std::vector<SceneDataFile> files;
    SplitSceneData(doc, registry, "abc", files);
    std::map<std::string, std::string> pack;
    for (const auto& f : files) pack[f.path] = *f.bytes;
    Scene game;
    game.SetComponentTypes(s.scene.ComponentTypes(), {});
    game.Load(doc);
    const std::string transform = rm::reflect::TypeOf<rm::space2d::Transform2D>().name;
    auto place = [&](const char* name, rm::Vec2 at) {
        const int id = game.Create(name);
        game.AddComponent(id, rm::reflect::TypeOf<rm::space2d::Transform2D>());
        static_cast<rm::space2d::Transform2D*>(game.Find(id)->FindComponent(transform)->value.Get())->position = at;
        return id;
    };
    const int camera = place("camera", {16, 0});
    const int thing = place("thing", {16.f * 32.f, 0});  // 遠く (区画 16)
    AssetAccess assets;
    assets.path = [&](std::string_view p) -> std::optional<std::string> {
        const auto it = pack.find(std::string(p));
        return it == pack.end() ? std::nullopt : std::optional(it->second);
    };
    auto run = [&] {
        SystemContext ctx{game};
        ctx.camera = static_cast<uint64_t>(camera);
        ctx.assets = &assets;
        rm::game_x_tilemap::RunTileStream(ctx);
    };
    run();
    run();
    CHECK(Layer(game, s.layer).chunks.size() == 4);  // (カメラのまわりの区画 0〜3 だけ)
    static_cast<rm::space2d::Transform2D*>(game.Find(thing)->FindComponent(transform)->value.Get())->position.x += 1.f;
    run();
    CHECK(Layer(game, s.layer).chunks.size() > 4);  // (動いた: そのまわりも読む)
}

// 2D のカメラを引く (見える大きさを大きく) と、見える範囲の区画まで読む (半径 3 区画で止まらない)。
RM_TEST(TilemapStreamLoadsWhatTheCameraSees) {
    using namespace rm::game_production;
    SaveScene s = MakeSaveScene();
    rm::json::Value doc = ExternalScene(s);
    RuntimeRegistry registry;
    registry.Contribute(kSceneDataPoint, rm::game_x_tilemap::TileSceneData());
    std::vector<SceneDataFile> files;
    SplitSceneData(doc, registry, "abc", files);
    std::map<std::string, std::string> pack;
    for (const auto& f : files) pack[f.path] = *f.bytes;
    Scene game;
    std::vector<const rm::reflect::TypeDesc*> types = s.scene.ComponentTypes();
    types.push_back(&rm::reflect::TypeOf<rm::game_x_2d::Camera2D>());
    game.SetComponentTypes(types, {});
    game.Load(doc);
    const int camera = game.Create("camera");
    game.AddComponent(camera, rm::reflect::TypeOf<rm::space2d::Transform2D>());
    game.AddComponent(camera, rm::reflect::TypeOf<rm::game_x_2d::Camera2D>());
    static_cast<rm::space2d::Transform2D*>(game.Find(camera)->FindComponent(rm::reflect::TypeOf<rm::space2d::Transform2D>().name)->value.Get())->position = {16, 0};
    auto& cam = *static_cast<rm::game_x_2d::Camera2D*>(game.Find(camera)->FindComponent(rm::reflect::TypeOf<rm::game_x_2d::Camera2D>().name)->value.Get());
    AssetAccess assets;
    assets.path = [&](std::string_view p) -> std::optional<std::string> {
        const auto it = pack.find(std::string(p));
        return it == pack.end() ? std::nullopt : std::optional(it->second);
    };
    auto run = [&] {
        SystemContext ctx{game};
        ctx.camera = static_cast<uint64_t>(camera);
        ctx.assets = &assets;
        rm::game_x_tilemap::RunTileStream(ctx);
    };
    cam.size = 5;  // (近い: いつもの半径 3 区画)
    run();
    CHECK(Layer(game, s.layer).chunks.size() == 4);  // (区画 0〜3)
    cam.size = 200;  // (縦に 400・横に 800 以上: 区画 (32) で 12 以上先まで見える)
    run();
    CHECK(Layer(game, s.layer).chunks.size() >= 13);
}

// --- 段階 7: マスの形 (アイソメ・ずらし・六角)・背の高い絵の並び・Y で並べる --------------------------------

namespace {

const GridShape kShapes[] = {GridShape::Square, GridShape::Isometric, GridShape::Staggered, GridShape::HexPointy, GridShape::HexFlat};

bool Near2(rm::Vec2 a, rm::Vec2 b) { return std::fabs(a.x - b.x) < 1e-4f && std::fabs(a.y - b.y) < 1e-4f; }

}  // namespace

RM_TEST(TilemapShapesMapCellsToPlaneAndBack) {
    for (const GridShape s : kShapes) {
        const GridGeometry g{s, UsualCell(s)};
        for (int y = -5; y <= 5; ++y) {
            for (int x = -5; x <= 5; ++x) {
                const Cell c{x, y};
                const rm::Vec2 m = CenterOf(g, c);
                CHECK(CellOfPoint(g, m) == c);
                // 外形の内側の点はそのマス。
                for (const rm::Vec2& v : OutlineOf(g, c)) CHECK(CellOfPoint(g, {m.x + (v.x - m.x) * 0.9f, m.y + (v.y - m.y) * 0.9f}) == c);
                // 隣は辺を接し、隣の隣に自分がある。
                for (const Cell n : EdgeNeighbors(s, c)) {
                    const auto back = EdgeNeighbors(s, n);
                    CHECK(std::find(back.begin(), back.end(), c) != back.end());
                }
                CHECK(EdgeNeighbors(s, c).size() == (IsHex(s) ? 6u : 4u));
            }
        }
        // 線はすき間なく隣を通る。
        const std::vector<Cell> line = LineOf(s, {0, 0}, {6, -3});
        CHECK(!line.empty() && line.front() == (Cell{0, 0}) && line.back() == (Cell{6, -3}));
        for (size_t i = 1; i < line.size(); ++i) {
            const rm::Vec2 a = CenterOf(g, line[i - 1]), b = CenterOf(g, line[i]);
            CHECK(std::fabs(a.x - b.x) <= g.cell.x + 1e-4f && std::fabs(a.y - b.y) <= g.cell.y + 1e-4f);
        }
    }
    // ずらしたひし形はひし形と同じ並び。
    const GridGeometry iso{GridShape::Isometric, {1, 0.5f}}, stag{GridShape::Staggered, {1, 0.5f}};
    for (int y = -3; y <= 3; ++y) {
        const Cell c{2, y};
        CHECK(IsoToStaggered(StaggeredToIso(c)) == c);
        const rm::Vec2 a = CenterOf(stag, c), b = CenterOf(iso, StaggeredToIso(c));
        CHECK(Near2(a, {b.x + 0.5f, b.y}));
    }
    CHECK(CenterOf(iso, {1, 0}).x > 0 && CenterOf(iso, {0, 1}).x < 0);  // (+x は右上、+y は左上)
}

RM_TEST(TilemapShapedCollisionFloodAndHexAutotile) {
    Tileset set;
    set.sources.push_back({});
    TileInfo floor;
    floor.source = 1;
    floor.shape = rm::tilemap::TileShape::Full;
    SetTile(set, floor);
    std::vector<TileValue> cells(static_cast<size_t>(kChunkCells), 0);
    cells[0] = cells[1] = MakeTile(1, 0, 0);
    const GridGeometry iso{GridShape::Isometric, {1, 0.5f}};
    const ChunkCollision col = CollideChunk(cells, {0, 0}, iso, CollisionTable(set));
    CHECK(col.boxes.empty() && col.polygons.size() == 2 && col.polygons[0].size() == 4);
    // 六角の塗りつぶしは 6 つの隣へ。
    const auto filled = rm::paint::FloodCells({0, 0}, {-1, -1}, {1, 1}, [](Cell) { return true; },
                                              [](Cell c) { return EdgeNeighbors(GridShape::HexPointy, c); });
    CHECK(filled.size() == 9);
    // 六角のオートタイル: 6 つの印で選ぶ。
    AutoSet a;
    a.id = 1;
    a.mode = AutoMode::Sides;
    a.kinds.push_back({1, "草", {0, 1, 0, 1}});
    set.autoSets.push_back(a);
    auto add = [&](int column, std::vector<int> peering) {
        TileInfo t;
        t.source = 1;
        t.column = column;
        t.autoSet = 1;
        t.autoKind = 1;
        t.peering = std::move(peering);
        SetTile(set, t);
    };
    add(1, {0, 0, 0, 0, 0, 0, 0, 0});
    add(2, {0, 0, 1, 0, 0, 0, 0, 0});  // 右だけ
    add(3, {0, 0, 0, 0, 0, 0, 1, 0});  // 左だけ
    AutoTable table(set);
    table.shape = GridShape::HexPointy;
    TileStore store;
    ChunkSet touched;
    const Cell two[2] = {{0, 0}, {1, 0}};
    CHECK(PaintAuto(store, two, 1, 1, table, touched));
    CHECK(store.Get({0, 0}) == MakeTile(1, 2, 0) && store.Get({1, 0}) == MakeTile(1, 3, 0));
}

RM_TEST(TilemapSortByYDrawsHigherFeetFirst) {
    using rm::space2d::DrawKey;
    const std::vector<DrawKey> keys{
        {0, 0, 0, true, 1.f},   // 0: キャラクター (足元 1)
        {0, 0, 5, false, 0},    // 1: 並べない地面
        {0, 0, 1, true, 2.f},   // 2: 木の段 (奥)
        {0, 0, 2, true, 0.f},   // 3: 木の段 (手前)
        {1, 0, 0, false, 0},    // 4: 上の並び順
    };
    CHECK(rm::space2d::DrawOrder(keys) == (std::vector<size_t>{1, 2, 0, 3, 4}));
}
