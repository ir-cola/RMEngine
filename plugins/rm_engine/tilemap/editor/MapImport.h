#pragma once
// タイルマップ - ほかのツールのマップを読む: Tiled (.tmx / .tmj、タイルセット .tsx / .tsj) と LDtk (.ldtk)。
// 設計: docs/TILEMAP.md 24 章。純粋 (ファイルは `load` を通して読むだけ。書かない)。tests/TestTilemapImport.cpp。
//
// 読んだものは RM のタイルマップの形 (ImportedMap) にする: タイルセット 1 つ (マップのタイルセットを全部、
// 絵の元として並べる)・グリッド (Tiled: 1 つ。LDtk: レベルごと)・その層 (奥から手前)。ファイルにするのは
// ゲーム制作 × タイルマップの「タイルマップに変換」(game_x_tilemap/editor/TileImport)。
//
//   1 マス = 1 単位: マスの幅が 1 (高さはタイルの縦横の比)。Y は上。マップの左上の角が (0, 0)。
//   回転と反転: Tiled の左右・上下・斜めの反転はそのまま RM の反転 (同じ考え。TileCell.h)。LDtk は左右・上下。
//   当たり: Tiled のタイルの当たり (四角・三角・多角形・楕円) → 当たりの形。LDtk は IntGrid の 0 以外のマスと、
//           タイルの印 (enum) の名前が Solid・Wall・Collision など (IsSolidTagName) のタイル。
//   プロパティ: タイルのカスタムプロパティ → 独自データの欄と値 (真偽で true のものはタグにも)。
//   動くタイル: Tiled のタイルのアニメーション → 動き (同じ絵の元の中のコマ。速さはコマの長さの平均)。
//   オブジェクト: Tiled のオブジェクト層・LDtk のエンティティ → 名前・型 (タグ)・場所 (箱の真ん中)。

#include "base/Math.h"
#include "rm_engine/tilemap/runtime/TileGeometry.h"
#include "rm_engine/tilemap/runtime/TileStore.h"
#include "rm_engine/tilemap/runtime/Tileset.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rm::tilemap {

// オブジェクト (Tiled) / エンティティ (LDtk)。
struct ImportedObject {
    std::string name;  // 空なら型
    std::string type;  // Tiled の class (type)、LDtk のエンティティの名前 → エンティティのタグ
    Vec2 position;     // 層の中の平面 (単位、Y が上)。箱の真ん中 (点: その点)
    Vec2 size;         // 単位 (点: 0)
};

struct ImportedLayer {
    std::string name;
    bool visible = true;
    Color color{1, 1, 1, 1};  // 色合いと不透明度
    bool collision = true;
    Vec2 offset;              // グリッドの中の場所 (単位)
    Vec2 scale{1, 1};         // マスの大きさがグリッドと違う層 (LDtk)
    std::vector<TileChunk> chunks;  // タイル (区画ごとのランレングス)
    bool objects = false;           // オブジェクトの層 (chunks は空)
    std::vector<ImportedObject> items;
};

struct ImportedGrid {
    std::string name;
    Vec2 position;  // 単位 (LDtk のレベルの、世界の中の左上。Tiled: 0)
    GridShape shape = GridShape::Square;
    Vec2 cell{1, 1};
    std::vector<ImportedLayer> layers;  // 奥から手前の順
};

// 絵の元の画像: マップのファイルのフォルダからの相対パスか、作った画像 (LDtk の IntGrid の色)。
struct ImportedImage {
    int source = 0;        // 絵の元の番号
    std::string path;      // "tiles/terrain.png" (/ 区切り。".." を含むことがある)
    std::string madeName;  // 作った画像のファイル名 (path が空のとき)
    int width = 0, height = 0;
    std::vector<uint8_t> rgba;  // 作った画像 (1 画素 4 バイト、行は上から)
};

struct ImportedMap {
    Tileset tileset;
    std::vector<ImportedImage> images;
    std::vector<ImportedGrid> grids;
    std::vector<std::string> warnings;  // 読めなかった・変えて読んだもの (日本語)
};

// マップのファイルのフォルダからの相対パス (/ 区切り) → 中身。読めない: nullopt。
using MapFileLoader = std::function<std::optional<std::string>(const std::string& path)>;

// .tmx (XML) か .tmj (JSON)。中身で見分ける。`name`: 作る画像の名前に使う (マップのファイル名の拡張子なし)。
std::optional<ImportedMap> ImportTiled(std::string_view bytes, const MapFileLoader& load, std::string* error);
std::optional<ImportedMap> ImportLdtk(std::string_view bytes, const MapFileLoader& load, std::string_view name, std::string* error);
// 拡張子 (.tmx .tmj .ldtk) で選ぶ。知らない拡張子: nullopt。
std::optional<ImportedMap> ImportMapFile(std::string_view fileName, std::string_view bytes, const MapFileLoader& load, std::string* error);
bool IsImportableMap(std::string_view fileName);

// --- 部品 (テストする) --------------------------------------------------------------------------
// フォルダ `folder` ("a/b"。空: 同じ所) からの相対 `path` をつなぐ ("a/b" + "../c.png" = "a/c.png")。
// 絶対パス (C:/… や /…) はそのまま。区切りは /。
std::string JoinMapPath(std::string_view folder, std::string_view path);
std::string MapFolderOf(std::string_view path);
// タイルの中の形 (0〜1、Y が上) の並び → 当たりの形。四角いっぱい・半分・直角三角形は決まった形に、
// ほかは凸の多角形 (2 つなら自分で描く形の 1 つ目と 2 つ目。3 つ以上は合わせた凸包) に。形が無い: None。合わせた: *merged = true。
void SetTileShapeFrom(TileInfo& info, const std::vector<std::vector<Vec2>>& polygons, bool* merged = nullptr);
// LDtk のタイルの印のうち、当たりにする名前 (大文字小文字は見ない): solid・wall・collision・collider・
// block・ground・platform・obstacle。
bool IsSolidTagName(std::string_view name);
// "#RRGGBB" / "#AARRGGBB" (Tiled の tintcolor) → 色。読めない: def。
Color ParseHexColor(std::string_view text, Color def = {1, 1, 1, 1});

}  // namespace rm::tilemap
