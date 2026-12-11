#pragma once
// タイルマップ - ほかのツールのマップを読むときの、Tiled と LDtk で同じ部分 (MapImport.cpp)。
// MapImport の .cpp だけが使う。純粋。

#include "rm_engine/tilemap/editor/MapImport.h"

#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace rm::tilemap::import_parts {

// タイルセットを組み立てる: 絵の元を足し、タイルの情報 (当たり・タグ・値・動き) を集めて、最後にまとめて入れる。
class TilesetBuilder {
public:
    explicit TilesetBuilder(ImportedMap& map) : map_(map) {}

    // 絵の元を足す (画像は `path`: マップのフォルダからの相対)。番号 (足せない = 255 個を超える: 0)。
    int AddSource(std::string name, std::string path, int tileWidth, int tileHeight, int margin, int spacing, bool tall);
    // 作った画像の絵の元。
    int AddMadeSource(std::string name, std::string fileName, int tileWidth, int tileHeight, int width, int height, std::vector<uint8_t> rgba);
    // タイルの情報 (無ければ既定で作る)。
    TileInfo& Info(int source, int column, int row);
    // 独自データの値 (欄が無ければ `kind` で作る。既定値は false / 0 / 空)。真偽の true はタグにも。
    void SetProperty(TileInfo& info, const std::string& name, TileFieldKind kind, const std::string& value);
    void AddTag(TileInfo& info, const std::string& tag);
    // 集めた情報をタイルセットに入れる (既定のままのタイルは入れない)。
    void Finish();

private:
    ImportedMap& map_;
    std::map<TileValue, TileInfo> infos_;
    std::vector<std::string> warnedFields_;
};

// 1 つの層を組み立てる。同じマスに 2 枚目を置くと、その上の層 (名前に 2、3 … を足す) に置く (LDtk の重ね)。
class LayerBuilder {
public:
    explicit LayerBuilder(ImportedLayer base) : base_(std::move(base)) {}
    void Put(Cell c, TileValue v);
    // できた層 (重ねたものは後ろ = 手前)。何も置かなかった: 1 つ (空)。
    std::vector<ImportedLayer> Finish();

private:
    ImportedLayer base_;
    std::vector<TileStore> stores_;
};

void Warn(ImportedMap& map, std::string text);

}  // namespace rm::tilemap::import_parts
