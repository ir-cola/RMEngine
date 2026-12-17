// タイルマップ - Tiled / LDtk の読み込み (docs/TILEMAP.md 24 章): 小さな XML の読み手・パスのつなぎ・当たりの形・
// Tiled の .tmx (CSV・外のタイルセット・反転・プロパティ・当たり・動き・オブジェクト) と .tmj (base64 の zlib / gzip・
// ひし形・グループ)・無限のマップの区画・LDtk (タイル・重なり・IntGrid・自動タイル・エンティティ・レベル)・Prefab にしたもの。

#include "Test.h"

#include "core/reflect/Data.h"
#include "rm_engine/game_production/runtime/Prefab.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_x_tilemap/editor/TileImport.h"
#include "rm_engine/game_x_tilemap/runtime/TileLayer.h"
#include "rm_engine/space2d/runtime/Transform2D.h"
#include "rm_engine/tilemap/editor/MapImport.h"
#include "rm_engine/tilemap/editor/Xml.h"
#include "rm_engine/tilemap/runtime/TileAnim.h"
#include "rm_engine/tilemap/runtime/TileStore.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>

using namespace rm;
using namespace rm::tilemap;

namespace {

bool Close(float a, float b) { return std::abs(a - b) < 1e-4f; }
bool Close(Vec2 a, Vec2 b) { return Close(a.x, b.x) && Close(a.y, b.y); }

TileValue At(const ImportedLayer& l, Cell c) {
    TileStore s;
    s.Load(l.chunks);
    return s.Get(c);
}
size_t Filled(const ImportedLayer& l) {
    TileStore s;
    s.Load(l.chunks);
    return s.FilledCount();
}

// 見本のフォルダ docs/samples/maps のファイル (読めない: nullopt)。
std::optional<std::string> SampleFile(const std::string& name) {
    std::ifstream in(rmtest::RepoRoot() / "docs" / "samples" / "maps" / std::filesystem::path(name), std::ios::binary);
    if (!in) return std::nullopt;
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

MapFileLoader Files(std::map<std::string, std::string> files) {
    return [files = std::move(files)](const std::string& path) -> std::optional<std::string> {
        const auto it = files.find(path);
        if (it == files.end()) return std::nullopt;
        return it->second;
    };
}

const ImportedLayer* LayerNamed(const ImportedGrid& g, std::string_view name) {
    for (const ImportedLayer& l : g.layers)
        if (l.name == name) return &l;
    return nullptr;
}

const char* kGroundTsx = R"(<?xml version="1.0" encoding="UTF-8"?>
<tileset version="1.10" name="ground" tilewidth="16" tileheight="16" spacing="1" margin="2" tilecount="8" columns="4">
 <image source="ground.png" width="70" height="38"/>
 <tile id="0" probability="0.5">
  <properties>
   <property name="hard" type="bool" value="true"/>
   <property name="cost" type="int" value="3"/>
   <property name="note" value="a &amp; b"/>
  </properties>
  <objectgroup><object id="1" x="0" y="0" width="16" height="16"/></objectgroup>
 </tile>
 <tile id="1">
  <objectgroup><object id="1" x="0" y="0"><polygon points="0,16 16,16 16,0"/></object></objectgroup>
  <animation><frame tileid="1" duration="100"/><frame tileid="5" duration="100"/></animation>
 </tile>
 <tile id="2"><objectgroup><object id="1" x="0" y="0" width="16" height="8"/></objectgroup></tile>
</tileset>
)";

const char* kLevelTmx = R"(<?xml version="1.0" encoding="UTF-8"?>
<!-- 見本のマップ -->
<map version="1.10" orientation="orthogonal" width="3" height="2" tilewidth="16" tileheight="16" infinite="0">
 <tileset firstgid="1" source="../tilesets/ground.tsx"/>
 <tileset firstgid="10" name="items" tilewidth="16" tileheight="32">
  <tile id="0"><image source="img/chest.png" width="16" height="32"/></tile>
 </tileset>
 <layer id="1" name="Ground" width="3" height="2" opacity="0.5">
  <data encoding="csv">
1,2,0,
2147483649,10,0
</data>
 </layer>
 <objectgroup id="2" name="Things" offsetx="16" offsety="0">
  <object id="1" name="Start" class="Spawn" x="8" y="24"><point/></object>
  <object id="2" name="Box" type="Crate" x="0" y="0" width="32" height="16"/>
 </objectgroup>
 <imagelayer id="3" name="bg"><image source="bg.png"/></imagelayer>
</map>
)";

}  // namespace

RM_TEST(TilemapImportXmlReadsElementsAndRefusesBrokenOnes) {
    const auto doc = xml::Parse(R"(<?xml version="1.0"?><!-- c --><a x="1" y='&lt;2&gt;'>t&amp;<b/><![CDATA[<raw>]]><c n="&#x41;&#66;">in</c></a>)");
    CHECK(doc.has_value());
    CHECK(doc->name == "a" && doc->Int("x") == 1 && doc->Text("y") == "<2>");
    CHECK(doc->children.size() == 2 && doc->children[0].name == "b" && doc->Child("c")->text == "in");
    CHECK(doc->Child("c")->Text("n") == "AB");
    CHECK(doc->text == "t&<raw>");
    CHECK(doc->Int("missing", 7) == 7 && doc->Number("x") == 1.0);
    std::string why;
    CHECK(!xml::Parse("<a><b></a>", &why) && !why.empty());
    CHECK(!xml::Parse("<a x=1/>"));
    CHECK(!xml::Parse("<a>&nope;</a>"));
    CHECK(!xml::Parse("<a/><b/>"));
}

RM_TEST(TilemapImportJoinsPaths) {
    CHECK(JoinMapPath("", "../tilesets/a.tsx") == "../tilesets/a.tsx");
    CHECK(JoinMapPath("../tilesets", "ground.png") == "../tilesets/ground.png");
    CHECK(JoinMapPath("maps/sub", "../../img/./a.png") == "img/a.png");
    CHECK(JoinMapPath("a", "..\\..\\b.png") == "../b.png");
    CHECK(JoinMapPath("maps", "C:/art/a.png") == "C:/art/a.png");
    CHECK(MapFolderOf("../tilesets/a.tsx") == "../tilesets" && MapFolderOf("a.tsx").empty());
}

RM_TEST(TilemapImportShapesFromPolygons) {
    TileInfo t;
    SetTileShapeFrom(t, {{{0, 0}, {1, 0}, {1, 1}, {0, 1}}});
    CHECK(t.shape == TileShape::Full);
    SetTileShapeFrom(t, {{{0, 0.5f}, {1, 0.5f}, {1, 1}, {0, 1}}});
    CHECK(t.shape == TileShape::Top);
    SetTileShapeFrom(t, {{{0.5f, 0}, {1, 0}, {1, 1}, {0.5f, 1}}});
    CHECK(t.shape == TileShape::Right);
    SetTileShapeFrom(t, {{{0, 0}, {1, 0}, {0, 1}}});
    CHECK(t.shape == TileShape::SlopeBottomLeft);
    SetTileShapeFrom(t, {{{1, 0}, {1, 1}, {0, 1}}});
    CHECK(t.shape == TileShape::SlopeTopRight);
    SetTileShapeFrom(t, {{{0.25f, 0}, {0.75f, 0}, {0.5f, 0.5f}}});
    CHECK(t.shape == TileShape::Custom && t.points.size() == 3);
    bool merged = false;
    SetTileShapeFrom(t, {{{0, 0}, {0.5f, 0}, {0.5f, 1}, {0, 1}}, {{0.5f, 0}, {1, 0}, {1, 1}, {0.5f, 1}}}, &merged);
    CHECK(merged && t.shape == TileShape::Full && t.points.empty());  // (2 つの半分を合わせて、いっぱい)
    // 2 つ (合わせても決まった形にならない): 自分で描く形の 1 つ目と 2 つ目。3 つ以上: 合わせた凸の形。
    merged = false;
    SetTileShapeFrom(t, {{{0, 0}, {0.3f, 0}, {0.3f, 1}, {0, 1}}, {{0.6f, 0.6f}, {1, 0.6f}, {1, 0.8f}}}, &merged);
    CHECK(!merged && t.shape == TileShape::Custom && t.points.size() == 4 && t.points2.size() == 3);
    SetTileShapeFrom(t, {{{0, 0}, {0.3f, 0}, {0.3f, 0.3f}}, {{0.6f, 0.6f}, {1, 0.6f}, {1, 0.8f}}, {{0, 0.7f}, {0.2f, 0.7f}, {0.1f, 0.9f}}}, &merged);
    CHECK(merged && t.shape == TileShape::Custom && t.points.size() >= 3 && t.points2.empty());
    SetTileShapeFrom(t, {});
    CHECK(t.shape == TileShape::None && t.points.empty() && t.points2.empty());
    CHECK(IsSolidTagName("Solid") && IsSolidTagName("WALL") && !IsSolidTagName("Shiny"));
    CHECK((ParseHexColor("#ff0000") == Color{1, 0, 0, 1}));
    CHECK(Close(ParseHexColor("#80ffffff").a, 128.f / 255.f));
    CHECK((ParseHexColor("nope", {0, 0, 0, 0}) == Color{0, 0, 0, 0}));
}

RM_TEST(TilemapImportTiledTmxWithExternalTileset) {
    std::string why;
    const auto map = ImportMapFile("Level.tmx", kLevelTmx, Files({{"../tilesets/ground.tsx", kGroundTsx}}), &why);
    CHECK(map.has_value());
    if (!map) return;
    // 絵の元: タイルセット 1 つ (画像 1 枚) と、画像を集めたタイルセットのタイル 1 つ。
    CHECK(map->tileset.sources.size() == 2);
    const TileSource& ground = map->tileset.sources[0];
    CHECK(ground.id == 1 && ground.name == "ground" && ground.margin == 2 && ground.spacing == 1 && !ground.tall);
    const TileSource& chest = map->tileset.sources[1];
    CHECK(chest.id == 2 && chest.tileHeight == 32 && chest.tall);
    CHECK(map->images.size() == 2 && map->images[0].path == "../tilesets/ground.png" && map->images[1].path == "img/chest.png");
    // タイルの情報: 重み・プロパティ (真偽はタグにも)・当たり・動き。
    const TileInfo* t0 = FindTile(map->tileset, 1, 0, 0);
    CHECK(t0 && Close(t0->weight, 0.5f) && t0->shape == TileShape::Full);
    CHECK(t0 && TileData(map->tileset, *t0, "hard") == "true" && TileData(map->tileset, *t0, "cost") == "3" && TileData(map->tileset, *t0, "note") == "a & b");
    CHECK(t0 && std::find(t0->tags.begin(), t0->tags.end(), "hard") != t0->tags.end());
    CHECK(FindField(map->tileset, "cost") && FindField(map->tileset, "cost")->kind == TileFieldKind::Int);
    CHECK(FindField(map->tileset, "hard")->kind == TileFieldKind::Bool && FindField(map->tileset, "note")->kind == TileFieldKind::Text);
    const TileInfo* t1 = FindTile(map->tileset, 1, 1, 0);
    CHECK(t1 && t1->shape == TileShape::SlopeBottomRight);
    CHECK(t1 && (t1->motion.frames == std::vector<int>{PackFrame(1, 0), PackFrame(1, 1)}) && Close(t1->motion.framesPerSecond, 10.f));
    CHECK(FindTile(map->tileset, 1, 2, 0) && FindTile(map->tileset, 1, 2, 0)->shape == TileShape::Top);
    // 層: Y を逆さに。左右反転のビット。
    CHECK(map->grids.size() == 1);
    const ImportedGrid& g = map->grids[0];
    CHECK(g.shape == GridShape::Square && Close(g.cell, {1, 1}));
    CHECK(g.layers.size() == 2);
    const ImportedLayer& ground0 = g.layers[0];
    CHECK(ground0.name == "Ground" && Close(ground0.color.a, 0.5f) && !ground0.objects);
    CHECK(At(ground0, {0, -1}) == MakeTile(1, 0, 0) && At(ground0, {1, -1}) == MakeTile(1, 1, 0));
    CHECK(At(ground0, {0, -2}) == MakeTile(1, 0, 0, kFlipX) && At(ground0, {1, -2}) == MakeTile(2, 0, 0));
    CHECK(Filled(ground0) == 4);
    // オブジェクト: 場所は箱の真ん中 (点はその点)。型はタグ。
    const ImportedLayer& things = g.layers[1];
    CHECK(things.objects && Close(things.offset, {1, 0}) && things.items.size() == 2);
    CHECK(things.items[0].name == "Start" && things.items[0].type == "Spawn" && Close(things.items[0].position, {0.5f, -1.5f}));
    CHECK(things.items[1].type == "Crate" && Close(things.items[1].position, {1, -0.5f}) && Close(things.items[1].size, {2, 1}));
    // 画像の層は読まない (警告)。
    CHECK(std::any_of(map->warnings.begin(), map->warnings.end(), [](const std::string& w) { return w.find("bg") != std::string::npos; }));
}

RM_TEST(TilemapImportTiledJsonCompressedAndIsometric) {
    const std::string tmj = R"({"orientation":"isometric","width":2,"height":2,"tilewidth":32,"tileheight":16,"infinite":false,
 "tilesets":[{"firstgid":1,"name":"t","tilewidth":32,"tileheight":16,"columns":4,"image":"t.png","imagewidth":128,"imageheight":16}],
 "layers":[{"type":"tilelayer","name":"z","width":2,"height":2,"encoding":"base64","compression":"zlib","data":"eJxjZGBgYGKAAGYGhgYAAMQAhw=="},
  {"type":"group","name":"g","offsetx":32,"layers":[
   {"type":"tilelayer","name":"gz","width":2,"height":2,"encoding":"base64","compression":"gzip","data":"H4sIAAAAAAAC/2NkYGBgYoAAZgaGBgCVaOVREAAAAA=="},
   {"type":"tilelayer","name":"zs","width":2,"height":2,"encoding":"base64","compression":"zstd","data":"AAAA"}]}]})";
    std::string why;
    const auto map = ImportMapFile("iso.tmj", tmj, Files({}), &why);
    CHECK(map.has_value());
    if (!map) return;
    const ImportedGrid& g = map->grids[0];
    CHECK(g.shape == GridShape::Isometric && Close(g.cell, {1, 0.5f}));
    // ひし形: Tiled (tx, ty) → RM (-ty-1, -tx-1)。
    const ImportedLayer* z = LayerNamed(g, "z");
    CHECK(z && At(*z, {-1, -1}) == MakeTile(1, 0, 0) && At(*z, {-1, -2}) == MakeTile(1, 1, 0) && At(*z, {-2, -2}) == MakeTile(1, 2, 0, kFlipX));
    CHECK(z && Filled(*z) == 3);
    const ImportedLayer* gz = LayerNamed(g, "g/gz");
    CHECK(gz && Close(gz->offset, {1, 0}) && At(*gz, {-2, -2}) == MakeTile(1, 2, 0, kFlipX));
    // zstd は読めない: 層はできるが空・警告。
    const ImportedLayer* zs = LayerNamed(g, "g/zs");
    CHECK(zs && Filled(*zs) == 0);
    CHECK(std::any_of(map->warnings.begin(), map->warnings.end(), [](const std::string& w) { return w.find("zstd") != std::string::npos; }));
}

RM_TEST(TilemapImportTiledInfiniteChunksAndStaggered) {
    const std::string tmx = R"(<map orientation="staggered" staggeraxis="y" staggerindex="odd" width="4" height="4" tilewidth="32" tileheight="16" infinite="1">
 <tileset firstgid="1" name="t" tilewidth="32" tileheight="16" columns="4"><image source="t.png" width="128" height="16"/></tileset>
 <layer name="L" width="4" height="4"><data encoding="base64"><chunk x="-16" y="0" width="2" height="2">
   AQAAAAIAAAAAAAAAAwAAgA==
 </chunk></data></layer>
</map>)";
    std::string why;
    const auto map = ImportMapFile("s.tmx", tmx, Files({}), &why);
    CHECK(map.has_value());
    if (!map) return;
    const ImportedGrid& g = map->grids[0];
    CHECK(g.shape == GridShape::Staggered);
    // 奇数の行をずらす: (tx, ty) → (tx, -ty-2) (RM の奇数の行がずれる)。
    const ImportedLayer& l = g.layers[0];
    CHECK(At(l, {-16, -2}) == MakeTile(1, 0, 0) && At(l, {-15, -2}) == MakeTile(1, 1, 0) && At(l, {-15, -3}) == MakeTile(1, 2, 0, kFlipX));
    CHECK(Filled(l) == 3);
    // 読めないもの。
    CHECK(!ImportMapFile("x.tmx", "<tileset/>", Files({}), &why) && !why.empty());
    CHECK(!ImportMapFile("x.png", "", Files({}), &why));
    CHECK(IsImportableMap("A.TMX") && IsImportableMap("b.ldtk") && !IsImportableMap("c.tsx"));
}

namespace {

const char* kLdtk = R"({"jsonVersion":"1.5.3","defaultGridSize":16,"worldLayout":"Free",
 "defs":{
  "layers":[{"uid":1,"identifier":"Collisions","type":"IntGrid","gridSize":16,"autoTilesetDefUid":5,
             "intGridValues":[{"value":1,"identifier":"wall","color":"#FF0000"},{"value":2,"identifier":"water","color":"#0000FF"}]},
            {"uid":2,"identifier":"Tiles","type":"Tiles","gridSize":16,"tilesetDefUid":5},
            {"uid":3,"identifier":"Entities","type":"Entities","gridSize":16},
            {"uid":4,"identifier":"Small","type":"Tiles","gridSize":8,"tilesetDefUid":5}],
  "tilesets":[{"uid":5,"identifier":"Cavern","relPath":"atlas/cavern.png","pxWid":64,"pxHei":32,"tileGridSize":16,"spacing":0,"padding":0,"__cWid":4,"__cHei":2,
     "enumTags":[{"enumValueId":"Solid","tileIds":[0,1]},{"enumValueId":"Shiny","tileIds":[5]}],
     "customData":[{"tileId":5,"data":"gem"}]},
     {"uid":6,"identifier":"Icons","relPath":null,"embedAtlas":"LdtkIcons","pxWid":16,"pxHei":16,"tileGridSize":16}]},
 "levels":[
  {"identifier":"Level_0","worldX":0,"worldY":0,"pxWid":32,"pxHei":32,"layerInstances":[
     {"__identifier":"Entities","__type":"Entities","__gridSize":16,"__opacity":1,"__pxTotalOffsetX":0,"__pxTotalOffsetY":0,"visible":true,"layerDefUid":3,
      "entityInstances":[{"__identifier":"Player","__pivot":[0.5,1],"px":[8,32],"width":16,"height":16}]},
     {"__identifier":"Tiles","__type":"Tiles","__gridSize":16,"__opacity":0.8,"__pxTotalOffsetX":0,"__pxTotalOffsetY":0,"__tilesetDefUid":5,"visible":false,"layerDefUid":2,
      "gridTiles":[{"px":[0,0],"src":[0,0],"f":1,"t":0},{"px":[0,0],"src":[16,0],"f":0,"t":1},{"px":[16,16],"src":[16,16],"f":3,"t":5}]},
     {"__identifier":"Collisions","__type":"IntGrid","__cWid":2,"__cHei":2,"__gridSize":16,"__opacity":1,"__pxTotalOffsetX":0,"__pxTotalOffsetY":0,
      "__tilesetDefUid":5,"visible":true,"layerDefUid":1,"intGridCsv":[1,0,2,1],"autoLayerTiles":[{"px":[0,16],"src":[0,0],"f":0,"t":0}]}]},
  {"identifier":"Level_1","worldX":64,"worldY":32,"pxWid":32,"pxHei":32,"externalRelPath":"World/Level_1.ldtkl","layerInstances":null}]})";

const char* kLevel1 = R"({"identifier":"Level_1","worldX":64,"worldY":32,"pxWid":32,"pxHei":32,"layerInstances":[
  {"__identifier":"Small","__type":"Tiles","__gridSize":8,"__opacity":1,"__pxTotalOffsetX":4,"__pxTotalOffsetY":8,"__tilesetDefUid":5,"visible":true,"layerDefUid":4,
   "gridTiles":[{"px":[8,8],"src":[0,0],"f":0,"t":2}]}]})";

}  // namespace

RM_TEST(TilemapImportLdtkLevelsLayersIntGridAndEntities) {
    std::string why;
    const auto map = ImportMapFile("Assets/World.ldtk", kLdtk, Files({{"World/Level_1.ldtkl", kLevel1}}), &why);
    CHECK(map.has_value());
    if (!map) return;
    // 絵の元: タイルセットと、作った IntGrid の色の画像 (組み込みの Icons は読まない)。
    CHECK(map->tileset.sources.size() == 2);
    CHECK(map->images.size() == 2 && map->images[0].path == "atlas/cavern.png");
    const ImportedImage& made = map->images[1];
    CHECK(made.path.empty() && made.madeName == "World_intgrid.png" && made.width == 16 && made.height == 8 && made.rgba.size() == 16u * 8 * 4);
    CHECK(made.rgba[(3 * 16 + 3) * 4] == 255 && made.rgba[(3 * 16 + 3) * 4 + 2] == 0);        // (1 つ目の数は赤)
    CHECK(made.rgba[(3 * 16 + 11) * 4 + 2] == 255 && made.rgba[(3 * 16 + 11) * 4] == 0);      // (2 つ目は青)
    CHECK(map->tileset.sources[0].tall);  // (8 画素の層もこのタイルセットを使う: 大きさが違う)
    // 印と独自データ。Solid は当たり。
    const TileInfo* solid = FindTile(map->tileset, 1, 0, 0);
    CHECK(solid && solid->shape == TileShape::Full && std::find(solid->tags.begin(), solid->tags.end(), "Solid") != solid->tags.end());
    const TileInfo* shiny = FindTile(map->tileset, 1, 1, 1);
    CHECK(shiny && shiny->shape == TileShape::None && TileData(map->tileset, *shiny, "customData") == "gem");
    const TileInfo* wall = FindTile(map->tileset, 2, 0, 0);
    CHECK(wall && wall->shape == TileShape::Full && wall->name == "wall" && TileData(map->tileset, *wall, "intgrid") == "1");
    CHECK(FindTile(map->tileset, 2, 1, 0) && TileData(map->tileset, *FindTile(map->tileset, 2, 1, 0), "intgrid") == "2");
    // レベル 0: 層は奥から (LDtk の逆)。重なったタイルは上の層へ。
    CHECK(map->grids.size() == 2);
    const ImportedGrid& g0 = map->grids[0];
    CHECK(g0.name == "Level_0" && Close(g0.position, {0, 0}));
    CHECK(g0.layers.size() == 5);
    CHECK(g0.layers[0].name == "Collisions" && At(g0.layers[0], {0, -2}) == MakeTile(1, 0, 0));
    const ImportedLayer& ig = g0.layers[1];
    CHECK(ig.name == "Collisions (IntGrid)" && Close(ig.color.a, 0.3f));
    CHECK(At(ig, {0, -1}) == MakeTile(2, 0, 0) && At(ig, {0, -2}) == MakeTile(2, 1, 0) && At(ig, {1, -2}) == MakeTile(2, 0, 0) && Filled(ig) == 3);
    const ImportedLayer& tiles = g0.layers[2];
    CHECK(tiles.name == "Tiles" && !tiles.visible && Close(tiles.color.a, 0.8f));
    CHECK(At(tiles, {0, -1}) == MakeTile(1, 0, 0, kFlipX) && At(tiles, {1, -2}) == MakeTile(1, 1, 1, kFlipX | kFlipY));
    CHECK(g0.layers[3].name == "Tiles 2" && At(g0.layers[3], {0, -1}) == MakeTile(1, 1, 0) && Filled(g0.layers[3]) == 1);
    const ImportedLayer& ents = g0.layers[4];
    CHECK(ents.objects && ents.items.size() == 1 && ents.items[0].type == "Player" && Close(ents.items[0].position, {0.5f, -1.5f}));
    // レベル 1 (別のファイル): 世界の中の場所・マスの小さい層の大きさとずれ。
    const ImportedGrid& g1 = map->grids[1];
    CHECK(g1.name == "Level_1" && Close(g1.position, {4, -2}));
    CHECK(g1.layers.size() == 1 && Close(g1.layers[0].scale, {0.5f, 0.5f}) && Close(g1.layers[0].offset, {0.25f, -0.5f}));
    CHECK(At(g1.layers[0], {1, -2}) == MakeTile(1, 2, 0));
    // 読めないもの。
    CHECK(!ImportMapFile("a.ldtk", "{}", Files({}), &why) && !why.empty());
}

RM_TEST(TilemapImportPrefabHasGridsLayersAndObjects) {
    std::string why;
    const auto map = ImportMapFile("World.ldtk", kLdtk, Files({{"World/Level_1.ldtkl", kLevel1}}), &why);
    CHECK(map.has_value());
    if (!map) return;
    const AssetRef tileset{"0123456789abcdef0123456789abcdef"};
    const json::Value prefab = game_x_tilemap::ImportedPrefab(*map, tileset, "World");
    CHECK(game_production::IsPrefab(prefab));
    game_production::Scene s;
    s.SetComponentTypes({&reflect::TypeOf<space2d::Transform2D>(), &reflect::TypeOf<game_x_tilemap::TileGrid>(), &reflect::TypeOf<game_x_tilemap::TileLayer>()});
    const int root = s.PlacePrefab(prefab, AssetRef{"fedcba9876543210fedcba9876543210"});
    CHECK(root != 0);
    if (!root) return;
    CHECK(s.Find(root)->data.name == "World");
    const auto levels = s.Children(root);
    CHECK(levels.size() == 2);
    if (levels.size() != 2) return;
    auto component = [&s](int id, const reflect::TypeDesc& type) -> void* {
        game_production::SceneEntity* e = s.Find(id);
        game_production::Component* c = e ? e->FindComponent(type.name) : nullptr;
        return c && c->Known() ? c->value.Get() : nullptr;
    };
    CHECK(component(levels[0], reflect::TypeOf<game_x_tilemap::TileGrid>()) != nullptr);
    const auto* level1 = static_cast<space2d::Transform2D*>(component(levels[1], reflect::TypeOf<space2d::Transform2D>()));
    CHECK(level1 && Close(level1->position, {4, -2}));
    const auto layers = s.Children(levels[0]);
    CHECK(layers.size() == 5);
    if (layers.size() != 5) return;
    // 並び順は奥から 0・10・20 …。見えない層は無効。タイルセットはみな同じ。
    const auto* ig = static_cast<game_x_tilemap::TileLayer*>(component(layers[1], reflect::TypeOf<game_x_tilemap::TileLayer>()));
    CHECK(ig && ig->order == 10 && ig->tileset == tileset && Close(ig->color.a, 0.3f) && !ig->chunks.empty());
    const auto* tilesLayer = static_cast<game_x_tilemap::TileLayer*>(component(layers[2], reflect::TypeOf<game_x_tilemap::TileLayer>()));
    CHECK(tilesLayer && tilesLayer->order == 20 && !s.Find(layers[2])->data.active);
    // エンティティの層: 部品「タイルの層」は無く、子にエンティティ (名前と型のタグ・場所)。
    CHECK(component(layers[4], reflect::TypeOf<game_x_tilemap::TileLayer>()) == nullptr);
    const auto objects = s.Children(layers[4]);
    CHECK(objects.size() == 1 && s.Find(objects[0])->data.name == "Player" && s.Find(objects[0])->data.tag == "Player");
    const auto* player = static_cast<space2d::Transform2D*>(component(objects[0], reflect::TypeOf<space2d::Transform2D>()));
    CHECK(player && Close(player->position, {0.5f, -1.5f}));
    // グリッドが 1 つのマップ (Tiled) は、一番上がそのグリッド。
    const auto one = ImportMapFile("Level.tmx", kLevelTmx, Files({{"../tilesets/ground.tsx", kGroundTsx}}), &why);
    CHECK(one.has_value());
    if (!one) return;
    game_production::Scene s2;
    s2.SetComponentTypes({&reflect::TypeOf<space2d::Transform2D>(), &reflect::TypeOf<game_x_tilemap::TileGrid>(), &reflect::TypeOf<game_x_tilemap::TileLayer>()});
    const int r2 = s2.PlacePrefab(game_x_tilemap::ImportedPrefab(*one, tileset, "Level"), AssetRef{"fedcba9876543210fedcba9876543211"});
    CHECK(r2 != 0 && s2.Find(r2)->FindComponent(reflect::TypeOf<game_x_tilemap::TileGrid>().name) != nullptr && s2.Children(r2).size() == 2);
}

RM_TEST(TilemapImportSampleMapsConvertWithoutWarnings) {
    // HOW_TO_TRY 7-79 で使う見本 (docs/samples/maps)。
    const MapFileLoader load = [](const std::string& path) { return SampleFile(path); };
    for (const char* name : {"sample.tmx", "sample.ldtk"}) {
        const auto bytes = SampleFile(name);
        CHECK(bytes.has_value());
        if (!bytes) continue;
        std::string why;
        const auto map = ImportMapFile(name, *bytes, load, &why);
        CHECK(map.has_value() && map->warnings.empty());
        if (!map) continue;
        CHECK(!map->grids.empty() && !map->grids[0].layers.empty() && Filled(map->grids[0].layers[0]) > 0);
        CHECK(!map->images.empty() && (map->images[0].path == "tiles.png"));
    }
}
