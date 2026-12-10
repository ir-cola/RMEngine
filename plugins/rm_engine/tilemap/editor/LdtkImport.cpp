// タイルマップ - LDtk のマップ (.ldtk、レベルを分けたもの .ldtkl も) を読む。設計: docs/TILEMAP.md 24 章。
//
//   1 単位 = defaultGridSize 画素 (マスの大きさが違う層は、層の大きさを変える)。レベルは世界の中の場所に並べる。
//   層は上 (手前) から書いてあるので、逆に読む。同じマスに重なったタイル (自動タイルによくある) は、上の層に分ける。
//   自動タイル (AutoLayer・IntGrid の自動) は LDtk が出した結果のタイルを読む (規則は読まない)。
//   IntGrid の数: 数ごとの色の四角の画像 (<マップ>_intgrid.png) を作り、その層 (不透明度 0.3) にする。0 以外は当たり「全部」。

#include "rm_engine/tilemap/editor/MapImport.h"

#include "base/Json.h"
#include "rm_engine/tilemap/editor/MapImportParts.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <map>
#include <tuple>

namespace rm::tilemap {

namespace {

using import_parts::LayerBuilder;
using import_parts::TilesetBuilder;
using import_parts::Warn;

constexpr int kIntGridPixels = 8;        // 作る画像の 1 マスの画素
constexpr float kIntGridOpacity = 0.3f;  // IntGrid の層の不透明度

int IntOf(const json::Value& o, std::string_view key, int def = 0) { return static_cast<int>(std::lround(o.Get(key).AsDouble(def))); }
float FloatOf(const json::Value& o, std::string_view key, float def = 0) { return static_cast<float>(o.Get(key).AsDouble(def)); }

struct LdtkSet {
    int source = 0;
    int columns = 1;
};

struct IntGridDef {
    int row = 0;
    std::map<int, int> columnOf;  // 数 → 画像の列
};

class LdtkReader {
public:
    LdtkReader(const MapFileLoader& load, ImportedMap& out, std::string_view name) : load_(load), out_(out), sets_(out), name_(name) {}

    bool Read(const json::Value& doc, std::string* error) {
        const json::Value& defs = doc.Get("defs");
        unit_ = IntOf(doc, "defaultGridSize");
        if (unit_ <= 0) {
            for (const json::Value& l : defs.Get("layers").Items()) {
                unit_ = IntOf(l, "gridSize");
                if (unit_ > 0) break;
            }
        }
        if (unit_ <= 0) unit_ = 16;
        ReadTilesets(defs);
        ReadIntGridDefs(defs);
        sets_.Finish();

        // レベル (世界が分かれているものは、全部の世界のレベル)。
        std::vector<const json::Value*> levels;
        for (const json::Value& l : doc.Get("levels").Items()) levels.push_back(&l);
        for (const json::Value& w : doc.Get("worlds").Items())
            for (const json::Value& l : w.Get("levels").Items()) levels.push_back(&l);
        if (levels.empty()) {
            if (error) *error = "レベルがありません";
            return false;
        }
        const std::string layout = doc.Get("worldLayout").AsString();
        float nextX = 0, nextY = 0;
        for (const json::Value* level : levels) {
            const json::Value* data = level;
            std::optional<json::Value> loaded;
            if (const std::string& rel = level->Get("externalRelPath").AsString(); !rel.empty() && !level->Get("layerInstances").IsArray()) {
                const auto bytes = load_(rel);
                json::ParseError pe;
                loaded = bytes ? json::Parse(*bytes, &pe) : std::nullopt;
                if (!loaded) {
                    Warn(out_, std::format("レベルのファイル「{}」が読めません", rel));
                    continue;
                }
                data = &*loaded;
            }
            ImportedGrid grid;
            grid.name = data->Get("identifier").AsString();
            const float u = static_cast<float>(unit_);
            float wx = FloatOf(*data, "worldX", -1), wy = FloatOf(*data, "worldY", -1);
            if ((layout == "LinearHorizontal" || layout == "LinearVertical") && (wx < 0 || wy < 0)) {
                wx = nextX;
                wy = nextY;
                if (layout == "LinearHorizontal") nextX += FloatOf(*data, "pxWid") + u * 2;
                else nextY += FloatOf(*data, "pxHei") + u * 2;
            }
            grid.position = {std::max(0.f, wx) / u, -std::max(0.f, wy) / u};
            const json::Value& layers = data->Get("layerInstances");
            for (size_t i = layers.Size(); i-- > 0;) ReadLayer(layers.At(i), grid.layers);
            out_.grids.push_back(std::move(grid));
        }
        return true;
    }

private:
    const MapFileLoader& load_;
    ImportedMap& out_;
    TilesetBuilder sets_;
    std::string name_;
    int unit_ = 16;
    std::map<int, LdtkSet> sets_byUid_;
    std::map<int, IntGridDef> intGrids_;  // 層の定義の uid → 画像の行
    int intGridSource_ = 0;

    void ReadTilesets(const json::Value& defs) {
        for (const json::Value& t : defs.Get("tilesets").Items()) {
            const int uid = IntOf(t, "uid");
            const std::string& rel = t.Get("relPath").AsString();
            const std::string name = t.Get("identifier").AsString();
            if (rel.empty()) {
                if (!t.Get("embedAtlas").IsNull()) Warn(out_, std::format("LDtk の組み込みのタイルセット「{}」は読みません", name));
                continue;
            }
            const int grid = std::max(1, IntOf(t, "tileGridSize", unit_));
            const int spacing = IntOf(t, "spacing"), padding = IntOf(t, "padding");
            // 背の高い絵: このタイルセットを使う層のマスと大きさが違う。
            bool tall = false;
            for (const json::Value& l : defs.Get("layers").Items()) {
                if ((IntOf(l, "tilesetDefUid", -1) == uid || IntOf(l, "autoTilesetDefUid", -1) == uid) && IntOf(l, "gridSize", unit_) != grid) tall = true;
            }
            LdtkSet set;
            set.columns = IntOf(t, "__cWid");
            if (set.columns <= 0) set.columns = std::max(1, (IntOf(t, "pxWid") - 2 * padding + spacing) / (grid + spacing));
            set.source = sets_.AddSource(name, rel, grid, grid, padding, spacing, tall);
            if (!set.source) continue;
            // 印 (enum のタグ) と独自データ。
            for (const json::Value& tag : t.Get("enumTags").Items()) {
                const std::string& value = tag.Get("enumValueId").AsString();
                const bool solid = IsSolidTagName(value);
                for (const json::Value& id : tag.Get("tileIds").Items()) {
                    TileInfo* info = InfoOf(set, static_cast<int>(id.AsInt(-1)));
                    if (!info) continue;
                    sets_.AddTag(*info, value);
                    if (solid) info->shape = TileShape::Full;
                }
            }
            for (const json::Value& d : t.Get("customData").Items()) {
                if (TileInfo* info = InfoOf(set, IntOf(d, "tileId", -1))) sets_.SetProperty(*info, "customData", TileFieldKind::Text, d.Get("data").AsString());
            }
            sets_byUid_[uid] = set;
        }
    }

    TileInfo* InfoOf(const LdtkSet& set, int tileId) {
        if (tileId < 0) return nullptr;
        const int column = tileId % set.columns, row = tileId / set.columns;
        if (column > kMaxTileColumn || row > kMaxTileRow) return nullptr;
        return &sets_.Info(set.source, column, row);
    }

    TileValue TileOf(const LdtkSet& set, int tileId, int flags) const {
        if (tileId < 0) return 0;
        TileValue flips = 0;
        if (flags & 1) flips |= kFlipX;
        if (flags & 2) flips |= kFlipY;
        return MakeTile(set.source, tileId % set.columns, tileId / set.columns, flips);
    }

    // IntGrid の定義ごとに画像の 1 行 (数ごとに 1 マスの色の四角)。
    void ReadIntGridDefs(const json::Value& defs) {
        struct Row {
            int uid;
            std::vector<std::tuple<int, std::string, Color>> values;
        };
        std::vector<Row> rows;
        size_t columns = 0;
        for (const json::Value& l : defs.Get("layers").Items()) {
            if (l.Get("type").AsString() != "IntGrid" || l.Get("intGridValues").Size() == 0) continue;
            Row r{IntOf(l, "uid"), {}};
            for (const json::Value& v : l.Get("intGridValues").Items())
                r.values.emplace_back(IntOf(v, "value"), v.Get("identifier").AsString(), ParseHexColor(v.Get("color").AsString(), {0.5f, 0.5f, 0.5f, 1}));
            if (r.values.size() > static_cast<size_t>(kMaxTileColumn + 1)) r.values.resize(kMaxTileColumn + 1);
            columns = std::max(columns, r.values.size());
            rows.push_back(std::move(r));
        }
        if (rows.empty()) return;
        if (rows.size() > static_cast<size_t>(kMaxTileRow + 1)) rows.resize(kMaxTileRow + 1);
        const int px = kIntGridPixels, width = static_cast<int>(columns) * px, height = static_cast<int>(rows.size()) * px;
        std::vector<uint8_t> rgba(static_cast<size_t>(width) * height * 4, 0);
        for (size_t r = 0; r < rows.size(); ++r) {
            for (size_t c = 0; c < rows[r].values.size(); ++c) {
                const Color col = std::get<2>(rows[r].values[c]);
                for (int y = 0; y < px; ++y) {
                    for (int x = 0; x < px; ++x) {
                        const bool edge = x == 0 || y == 0 || x == px - 1 || y == px - 1;  // (縁を少し暗く: 隣と見分ける)
                        const float k = edge ? 0.7f : 1.f;
                        uint8_t* p = &rgba[((r * px + static_cast<size_t>(y)) * static_cast<size_t>(width) + c * px + static_cast<size_t>(x)) * 4];
                        p[0] = static_cast<uint8_t>(std::lround(std::clamp(col.r * k, 0.f, 1.f) * 255));
                        p[1] = static_cast<uint8_t>(std::lround(std::clamp(col.g * k, 0.f, 1.f) * 255));
                        p[2] = static_cast<uint8_t>(std::lround(std::clamp(col.b * k, 0.f, 1.f) * 255));
                        p[3] = 255;
                    }
                }
            }
        }
        intGridSource_ = sets_.AddMadeSource("IntGrid", name_ + "_intgrid.png", px, px, width, height, std::move(rgba));
        if (!intGridSource_) return;
        for (size_t r = 0; r < rows.size(); ++r) {
            IntGridDef def;
            def.row = static_cast<int>(r);
            for (size_t c = 0; c < rows[r].values.size(); ++c) {
                const auto& [value, id, color] = rows[r].values[c];
                def.columnOf[value] = static_cast<int>(c);
                TileInfo& info = sets_.Info(intGridSource_, static_cast<int>(c), static_cast<int>(r));
                info.shape = TileShape::Full;
                info.name = id;
                sets_.AddTag(info, id);
                sets_.SetProperty(info, "intgrid", TileFieldKind::Int, std::to_string(value));
            }
            intGrids_[rows[r].uid] = std::move(def);
        }
    }

    void ReadLayer(const json::Value& l, std::vector<ImportedLayer>& out) {
        const std::string type = l.Get("__type").AsString();
        const float u = static_cast<float>(unit_);
        const int g = std::max(1, IntOf(l, "__gridSize", unit_));
        ImportedLayer base;
        base.name = l.Get("__identifier").AsString();
        base.visible = l.Get("visible").AsBool(true);
        base.color.a = std::clamp(FloatOf(l, "__opacity", 1), 0.f, 1.f);
        base.offset = {FloatOf(l, "__pxTotalOffsetX") / u, -FloatOf(l, "__pxTotalOffsetY") / u};
        base.scale = {static_cast<float>(g) / u, static_cast<float>(g) / u};
        if (type == "Entities") {
            base.objects = true;
            base.collision = false;
            base.scale = {1, 1};
            for (const json::Value& e : l.Get("entityInstances").Items()) {
                ImportedObject o;
                o.type = e.Get("__identifier").AsString();
                o.name = o.type;
                const json::Value& px = e.Get("px");
                const json::Value& pivot = e.Get("__pivot");
                const float w = FloatOf(e, "width"), h = FloatOf(e, "height");
                const float x = static_cast<float>(px.Size() > 0 ? px.At(0).AsDouble() : 0), y = static_cast<float>(px.Size() > 1 ? px.At(1).AsDouble() : 0);
                const float pvx = static_cast<float>(pivot.Size() > 0 ? pivot.At(0).AsDouble() : 0), pvy = static_cast<float>(pivot.Size() > 1 ? pivot.At(1).AsDouble() : 0);
                const Vec2 center{x - pvx * w + w * 0.5f, y - pvy * h + h * 0.5f};
                o.position = {center.x / u, -center.y / u};
                o.size = {w / u, h / u};
                base.items.push_back(std::move(o));
            }
            out.push_back(std::move(base));
            return;
        }
        // タイル (手で置いたもの・自動タイルの結果)。
        const json::Value* tiles = l.Find(type == "Tiles" ? "gridTiles" : "autoLayerTiles");
        if (tiles && tiles->Size() > 0) {
            const auto set = sets_byUid_.find(IntOf(l, "__tilesetDefUid", -1));
            if (set == sets_byUid_.end()) {
                Warn(out_, std::format("層「{}」のタイルセットが読めないので、タイルを読みません", base.name));
            } else {
                LayerBuilder b(base);
                for (const json::Value& t : tiles->Items()) {
                    const json::Value& px = t.Get("px");
                    if (px.Size() < 2) continue;
                    const int cx = static_cast<int>(std::floor(px.At(0).AsDouble() / g)), cy = static_cast<int>(std::floor(px.At(1).AsDouble() / g));
                    b.Put({cx, -cy - 1}, TileOf(set->second, IntOf(t, "t", -1), IntOf(t, "f")));
                }
                for (ImportedLayer& made : b.Finish()) out.push_back(std::move(made));
            }
        }
        // IntGrid の数 (上に重ねる、当たりの層)。
        if (type == "IntGrid") {
            const auto def = intGrids_.find(IntOf(l, "layerDefUid", -1));
            const json::Value& csv = l.Get("intGridCsv");
            const int width = std::max(1, IntOf(l, "__cWid", 1));
            if (def == intGrids_.end() || !csv.IsArray()) return;
            ImportedLayer grid = base;
            if (tiles && tiles->Size() > 0) grid.name += " (IntGrid)";
            grid.color.a *= kIntGridOpacity;
            TileStore store;
            for (size_t i = 0; i < csv.Size(); ++i) {
                const int v = static_cast<int>(csv.At(i).AsInt());
                if (v == 0) continue;
                const auto column = def->second.columnOf.find(v);
                if (column == def->second.columnOf.end()) continue;
                const int cx = static_cast<int>(i % static_cast<size_t>(width)), cy = static_cast<int>(i / static_cast<size_t>(width));
                store.Set({cx, -cy - 1}, MakeTile(intGridSource_, column->second, def->second.row));
            }
            grid.chunks = store.Save();
            out.push_back(std::move(grid));
        }
    }
};

}  // namespace

std::optional<ImportedMap> ImportLdtk(std::string_view bytes, const MapFileLoader& load, std::string_view name, std::string* error) {
    json::ParseError pe;
    const auto doc = json::Parse(bytes, &pe);
    if (!doc || !doc->IsObject()) {
        if (error) *error = doc ? "JSON のオブジェクトではありません" : std::format("JSON が読めません ({} 行目): {}", pe.line, pe.message);
        return std::nullopt;
    }
    if (!doc->Find("defs") || (!doc->Find("levels") && !doc->Find("worlds"))) {
        if (error) *error = "LDtk のファイルではありません (defs と levels がありません)";
        return std::nullopt;
    }
    ImportedMap out;
    if (!LdtkReader(load, out, name.empty() ? "ldtk" : name).Read(*doc, error)) return std::nullopt;
    return out;
}

}  // namespace rm::tilemap
