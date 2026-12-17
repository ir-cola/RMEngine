// タイルマップ - Tiled のマップ (.tmx / .tmj) とタイルセット (.tsx / .tsj) を読む。設計: docs/TILEMAP.md 24 章。
//
// XML (.tmx / .tsx) は、先に Tiled の JSON (.tmj / .tsj) と同じ形の json::Value に直し、読むのは JSON の
// 道 1 本にする (憲法 3)。タイルの並びは CSV・base64 (圧縮なし / zlib / gzip)・<tile gid> のどれも。zstd は読まない。
//
//   Tiled のマス (tx, ty) (ty は下へ) → RM のマス:
//     四角          (tx, -ty-1)
//     ひし形        (-ty-1, -tx-1)               (Tiled の +x は右下・+y は左下。RM は右上・左上)
//     ずらしたひし形・六角 (行をずらす)   奇数をずらす: (tx, -ty-2)、偶数をずらす: (tx, -ty-1)
//     六角 (列をずらす)                  奇数をずらす: (tx+1, -ty-1)、偶数をずらす: (tx, -ty-1)
//   (RM のずらす形は「奇数の行を右へ」「奇数の列を上へ」。Y を逆さにした後の偶奇を合わせる。)

#include "rm_engine/tilemap/editor/MapImport.h"

#include "base/Base64.h"
#include "base/Json.h"
#include "base/Zip.h"
#include "rm_engine/tilemap/editor/MapImportParts.h"
#include "rm_engine/tilemap/editor/Xml.h"
#include "rm_engine/tilemap/runtime/TileAnim.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <format>
#include <numbers>
#include <tuple>

namespace rm::tilemap {

namespace {

using import_parts::LayerBuilder;
using import_parts::TilesetBuilder;
using import_parts::Warn;

constexpr uint32_t kGidFlipX = 0x80000000u, kGidFlipY = 0x40000000u, kGidFlipD = 0x20000000u, kGidRotate120 = 0x10000000u;
constexpr uint32_t kGidMask = 0x0FFFFFFFu;
constexpr size_t kMaxCells = 64u * 1024 * 1024;  // 1 つの層 (区画) で読むマスの上限 (壊れたファイルで止まらないように)

// --- XML → Tiled の JSON の形 -----------------------------------------------------------------------

// 属性を数に (整数なら整数)。無い: null。
json::Value Num(const xml::Node& n, std::string_view key) {
    const std::string* v = n.Attr(key);
    if (!v || v->empty()) return {};
    int64_t i = 0;
    if (auto [p, ec] = std::from_chars(v->data(), v->data() + v->size(), i); ec == std::errc{} && p == v->data() + v->size()) return json::Value(i);
    double d = 0;
    if (auto [p, ec] = std::from_chars(v->data(), v->data() + v->size(), d); ec == std::errc{} && p == v->data() + v->size()) return json::Value(d);
    return {};
}

void CopyNums(const xml::Node& n, json::Value& out, std::initializer_list<std::string_view> keys) {
    for (std::string_view k : keys)
        if (json::Value v = Num(n, k); !v.IsNull()) out.Set(k, std::move(v));
}
void CopyTexts(const xml::Node& n, json::Value& out, std::initializer_list<std::string_view> keys) {
    for (std::string_view k : keys)
        if (const std::string* v = n.Attr(k)) out.Set(k, *v);
}

json::Value PropertiesOf(const xml::Node& n) {
    json::Value arr = json::Value::MakeArray();
    const xml::Node* props = n.Child("properties");
    if (!props) return arr;
    for (const xml::Node& p : props->children) {
        if (p.name != "property") continue;
        json::Value o = json::Value::MakeObject();
        o.Set("name", p.Text("name"));
        o.Set("type", p.Text("type", "string"));
        o.Set("value", p.Attr("value") ? p.Text("value") : p.text);
        arr.Push(std::move(o));
    }
    return arr;
}

json::Value PointsOf(std::string_view text) {
    json::Value arr = json::Value::MakeArray();
    size_t at = 0;
    while (at < text.size()) {
        while (at < text.size() && text[at] == ' ') ++at;
        const size_t end = std::min(text.find(' ', at), text.size());
        const std::string_view pair = text.substr(at, end - at);
        if (const size_t comma = pair.find(','); comma != std::string_view::npos) {
            double x = 0, y = 0;
            std::from_chars(pair.data(), pair.data() + comma, x);
            std::from_chars(pair.data() + comma + 1, pair.data() + pair.size(), y);
            json::Value p = json::Value::MakeObject();
            p.Set("x", x);
            p.Set("y", y);
            arr.Push(std::move(p));
        }
        at = end + 1;
    }
    return arr;
}

json::Value ObjectOf(const xml::Node& o) {
    json::Value out = json::Value::MakeObject();
    CopyTexts(o, out, {"name"});
    out.Set("type", o.Attr("class") ? o.Text("class") : o.Text("type"));
    CopyNums(o, out, {"id", "x", "y", "width", "height", "rotation", "gid"});
    if (o.Child("ellipse")) out.Set("ellipse", true);
    if (o.Child("point")) out.Set("point", true);
    if (const xml::Node* p = o.Child("polygon")) out.Set("polygon", PointsOf(p->Text("points")));
    if (const xml::Node* p = o.Child("polyline")) out.Set("polyline", PointsOf(p->Text("points")));
    out.Set("properties", PropertiesOf(o));
    return out;
}

json::Value ObjectsOf(const xml::Node& group) {
    json::Value arr = json::Value::MakeArray();
    for (const xml::Node& o : group.children)
        if (o.name == "object") arr.Push(ObjectOf(o));
    return arr;
}

// <data> / <chunk> の中身: CSV と <tile> は数の並びに、base64 は文字のまま。
json::Value CellsOf(const xml::Node& d, std::string_view encoding) {
    if (encoding == "base64") {
        std::string s;
        for (char c : d.text)
            if (c != ' ' && c != '\n' && c != '\r' && c != '\t') s += c;
        return s;
    }
    json::Value arr = json::Value::MakeArray();
    if (encoding == "csv") {
        size_t at = 0;
        const std::string& t = d.text;
        while (at < t.size()) {
            while (at < t.size() && (t[at] < '0' || t[at] > '9')) ++at;
            if (at >= t.size()) break;
            uint32_t v = 0;
            const auto [p, ec] = std::from_chars(t.data() + at, t.data() + t.size(), v);
            if (ec != std::errc{}) break;
            arr.Push(json::Value(static_cast<int64_t>(v)));
            at = static_cast<size_t>(p - t.data());
        }
    } else {
        for (const xml::Node& c : d.children)
            if (c.name == "tile") arr.Push(json::Value(static_cast<int64_t>(static_cast<uint32_t>(std::strtoul(c.Text("gid", "0").c_str(), nullptr, 10)))));
    }
    return arr;
}

json::Value LayerOf(const xml::Node& n);

void LayersInto(const xml::Node& parent, json::Value& out) {
    json::Value arr = json::Value::MakeArray();
    for (const xml::Node& c : parent.children) {
        if (c.name == "layer" || c.name == "objectgroup" || c.name == "imagelayer" || c.name == "group") arr.Push(LayerOf(c));
    }
    out.Set("layers", std::move(arr));
}

json::Value LayerOf(const xml::Node& n) {
    json::Value out = json::Value::MakeObject();
    out.Set("type", n.name == "layer" ? "tilelayer" : n.name);
    CopyTexts(n, out, {"name", "tintcolor"});
    CopyNums(n, out, {"x", "y", "width", "height", "opacity", "offsetx", "offsety"});
    out.Set("visible", n.Text("visible", "1") != "0");
    out.Set("properties", PropertiesOf(n));
    if (n.name == "layer") {
        if (const xml::Node* d = n.Child("data")) {
            const std::string encoding = d->Text("encoding");
            if (!encoding.empty()) out.Set("encoding", encoding);
            if (const std::string* c = d->Attr("compression")) out.Set("compression", *c);
            if (d->Child("chunk")) {
                json::Value chunks = json::Value::MakeArray();
                for (const xml::Node& c : d->children) {
                    if (c.name != "chunk") continue;
                    json::Value o = json::Value::MakeObject();
                    CopyNums(c, o, {"x", "y", "width", "height"});
                    o.Set("data", CellsOf(c, encoding));
                    chunks.Push(std::move(o));
                }
                out.Set("chunks", std::move(chunks));
            } else {
                out.Set("data", CellsOf(*d, encoding));
            }
        }
    } else if (n.name == "objectgroup") {
        out.Set("objects", ObjectsOf(n));
    } else if (n.name == "group") {
        LayersInto(n, out);
    }
    return out;
}

json::Value TilesetOf(const xml::Node& n) {
    json::Value out = json::Value::MakeObject();
    CopyNums(n, out, {"firstgid", "tilewidth", "tileheight", "spacing", "margin", "columns", "tilecount"});
    CopyTexts(n, out, {"source", "name"});
    if (const xml::Node* img = n.Child("image")) {
        out.Set("image", img->Text("source"));
        CopyNums(*img, out, {"width", "height"});
        if (json::Value* w = out.Find("width")) out.Set("imagewidth", *w), out.Erase("width");
        if (json::Value* h = out.Find("height")) out.Set("imageheight", *h), out.Erase("height");
    }
    json::Value tiles = json::Value::MakeArray();
    for (const xml::Node& t : n.children) {
        if (t.name != "tile") continue;
        json::Value o = json::Value::MakeObject();
        CopyNums(t, o, {"id", "probability"});
        o.Set("type", t.Attr("class") ? t.Text("class") : t.Text("type"));
        o.Set("properties", PropertiesOf(t));
        if (const xml::Node* img = t.Child("image")) {
            o.Set("image", img->Text("source"));
            if (json::Value w = Num(*img, "width"); !w.IsNull()) o.Set("imagewidth", w);
            if (json::Value h = Num(*img, "height"); !h.IsNull()) o.Set("imageheight", h);
        }
        if (const xml::Node* g = t.Child("objectgroup")) {
            json::Value og = json::Value::MakeObject();
            og.Set("objects", ObjectsOf(*g));
            o.Set("objectgroup", std::move(og));
        }
        if (const xml::Node* a = t.Child("animation")) {
            json::Value frames = json::Value::MakeArray();
            for (const xml::Node& f : a->children) {
                if (f.name != "frame") continue;
                json::Value fo = json::Value::MakeObject();
                CopyNums(f, fo, {"tileid", "duration"});
                frames.Push(std::move(fo));
            }
            o.Set("animation", std::move(frames));
        }
        tiles.Push(std::move(o));
    }
    out.Set("tiles", std::move(tiles));
    return out;
}

json::Value MapOf(const xml::Node& n) {
    json::Value out = json::Value::MakeObject();
    CopyTexts(n, out, {"orientation", "staggeraxis", "staggerindex"});
    CopyNums(n, out, {"width", "height", "tilewidth", "tileheight", "hexsidelength"});
    out.Set("infinite", n.Text("infinite", "0") == "1");
    json::Value sets = json::Value::MakeArray();
    for (const xml::Node& c : n.children)
        if (c.name == "tileset") sets.Push(TilesetOf(c));
    out.Set("tilesets", std::move(sets));
    LayersInto(n, out);
    return out;
}

// XML でも JSON でも、Tiled の JSON の形に。
std::optional<json::Value> ReadTiledDocument(std::string_view bytes, std::string_view expectRoot, std::string* error) {
    size_t at = bytes.starts_with("\xEF\xBB\xBF") ? 3 : 0;
    while (at < bytes.size() && (bytes[at] == ' ' || bytes[at] == '\n' || bytes[at] == '\r' || bytes[at] == '\t')) ++at;
    if (at < bytes.size() && bytes[at] == '<') {
        auto root = xml::Parse(bytes, error);
        if (!root) return std::nullopt;
        if (root->name != expectRoot) {
            if (error) *error = std::format("<{}> ではありません (<{}> でした)", expectRoot, root->name);
            return std::nullopt;
        }
        return expectRoot == "map" ? MapOf(*root) : TilesetOf(*root);
    }
    json::ParseError pe;
    auto v = json::Parse(bytes, &pe);
    if (!v || !v->IsObject()) {
        if (error) *error = v ? "JSON のオブジェクトではありません" : std::format("JSON が読めません ({} 行目): {}", pe.line, pe.message);
        return std::nullopt;
    }
    return v;
}

// --- 読む ---------------------------------------------------------------------------------------

std::string ValueText(const json::Value& v) {
    switch (v.GetType()) {
        case json::Type::Bool: return v.AsBool() ? "true" : "false";
        case json::Type::Int: return std::to_string(v.AsInt());
        case json::Type::Double: return std::format("{}", v.AsDouble());
        case json::Type::String: return v.AsString();
        default: return json::Write(v, false);
    }
}

double NumOf(const json::Value& o, std::string_view key, double def = 0) { return o.Get(key).AsDouble(def); }
int IntOf(const json::Value& o, std::string_view key, int def = 0) { return static_cast<int>(std::lround(o.Get(key).AsDouble(def))); }

// 1 つのタイルセット (マップの中での番号の始まりつき)。
struct TiledSet {
    uint32_t firstGid = 1;
    int source = 0;   // 画像 1 枚のタイルセットの絵の元
    int columns = 1;
    std::map<int, int> tileSources;  // 画像を集めたタイルセット: タイルの番号 → 絵の元
    int tileWidth = 0, tileHeight = 0;
};

class TiledReader {
public:
    TiledReader(const MapFileLoader& load, ImportedMap& out) : load_(load), out_(out), sets_(out) {}

    bool Read(const json::Value& map, std::string* error) {
        tw_ = IntOf(map, "tilewidth");
        th_ = IntOf(map, "tileheight");
        if (tw_ <= 0 || th_ <= 0) {
            if (error) *error = "マップのタイルの大きさがありません";
            return false;
        }
        ImportedGrid grid;
        grid.name = "Tiled";
        grid.cell = {1.f, static_cast<float>(th_) / static_cast<float>(tw_)};
        const std::string orientation = map.Get("orientation").AsString();
        const bool xAxis = map.Get("staggeraxis").AsString() == "x";
        oddIndex_ = map.Get("staggerindex").AsString() != "even";
        if (orientation == "isometric") {
            mode_ = Mode::Iso;
            grid.shape = GridShape::Isometric;
        } else if (orientation == "staggered") {
            mode_ = Mode::Rows;
            grid.shape = GridShape::Staggered;
            if (xAxis) Warn(out_, "列をずらしたひし形 (staggeraxis = x) は RM に無いので、行をずらしたひし形として読みます");
        } else if (orientation == "hexagonal") {
            mode_ = xAxis ? Mode::Columns : Mode::Rows;
            grid.shape = xAxis ? GridShape::HexFlat : GridShape::HexPointy;
            const int side = IntOf(map, "hexsidelength");
            const int expect = xAxis ? tw_ / 2 : th_ / 2;
            if (side > 0 && std::abs(side - expect) > 1) Warn(out_, "六角の辺の長さが正六角形と違うので、正六角形として並べます");
        } else if (orientation != "orthogonal" && !orientation.empty()) {
            Warn(out_, std::format("知らない向き「{}」を四角として読みます", orientation));
        }
        geometry_ = {grid.shape, grid.cell};
        if (mode_ != Mode::Iso) {
            const Vec2 rm = CenterOf(geometry_, CellOf(0, 0)), tiled = PixelBase(Tiled00());
            delta_ = {rm.x - tiled.x, rm.y - tiled.y};
        }

        for (const json::Value& s : map.Get("tilesets").Items()) ReadTileset(s, "");
        std::sort(sets_list_.begin(), sets_list_.end(), [](const TiledSet& a, const TiledSet& b) { return a.firstGid < b.firstGid; });
        ReadLayers(map.Get("layers"), {}, Vec2{}, 1.f, Color{1, 1, 1, 1}, true, grid.layers);
        sets_.Finish();
        out_.grids.push_back(std::move(grid));
        return true;
    }

private:
    enum class Mode { Plain, Iso, Rows, Columns };
    const MapFileLoader& load_;
    ImportedMap& out_;
    TilesetBuilder sets_;
    std::vector<TiledSet> sets_list_;
    int tw_ = 0, th_ = 0;
    Mode mode_ = Mode::Plain;
    bool oddIndex_ = true;
    GridGeometry geometry_;
    Vec2 delta_;

    Cell CellOf(int tx, int ty) const {
        switch (mode_) {
            case Mode::Iso: return {-ty - 1, -tx - 1};
            case Mode::Rows: return {tx, oddIndex_ ? -ty - 2 : -ty - 1};
            case Mode::Columns: return {oddIndex_ ? tx + 1 : tx, -ty - 1};
            default: return {tx, -ty - 1};
        }
    }
    // Tiled のマス (0, 0) の真ん中 (画素、Y は下)。
    Vec2 Tiled00() const {
        const float w = static_cast<float>(tw_), h = static_cast<float>(th_);
        if (mode_ == Mode::Rows && !oddIndex_) return {w, h * 0.5f};
        if (mode_ == Mode::Columns && !oddIndex_) return {w * 0.5f, h};
        return {w * 0.5f, h * 0.5f};
    }
    Vec2 PixelBase(Vec2 px) const { return {px.x / static_cast<float>(tw_), -px.y / static_cast<float>(tw_)}; }
    // オブジェクトの画素の場所 → 平面。
    Vec2 PixelToPlane(Vec2 px) const {
        if (mode_ == Mode::Iso) {
            const float u = px.x / static_cast<float>(th_), v = px.y / static_cast<float>(th_);  // (ひし形のオブジェクトは軸ごとにタイルの高さ)
            return IsoLatticeToPlane(geometry_, {-v, -u});
        }
        const Vec2 base = PixelBase(px);
        return {base.x + delta_.x, base.y + delta_.y};
    }

    std::optional<json::Value> LoadDocument(const std::string& path, std::string_view root) {
        const auto bytes = load_(path);
        if (!bytes) {
            Warn(out_, std::format("「{}」が読めません", path));
            return std::nullopt;
        }
        std::string why;
        auto doc = ReadTiledDocument(*bytes, root, &why);
        if (!doc) Warn(out_, std::format("「{}」が読めません: {}", path, why));
        return doc;
    }

    void ReadTileset(const json::Value& entry, const std::string& folder) {
        TiledSet set;
        set.firstGid = static_cast<uint32_t>(entry.Get("firstgid").AsInt(1));
        const json::Value* data = &entry;
        std::optional<json::Value> loaded;
        std::string setFolder = folder;
        if (const std::string& source = entry.Get("source").AsString(); !source.empty()) {
            const std::string path = JoinMapPath(folder, source);
            loaded = LoadDocument(path, "tileset");
            if (!loaded) return;
            data = &*loaded;
            setFolder = MapFolderOf(path);
        }
        const json::Value& t = *data;
        const std::string name = t.Get("name").AsString().empty() ? std::format("tileset {}", sets_list_.size() + 1) : t.Get("name").AsString();
        set.tileWidth = IntOf(t, "tilewidth", tw_);
        set.tileHeight = IntOf(t, "tileheight", th_);
        const int margin = IntOf(t, "margin"), spacing = IntOf(t, "spacing");
        const bool tall = set.tileWidth != tw_ || set.tileHeight != th_;
        if (const std::string& image = t.Get("image").AsString(); !image.empty()) {
            set.columns = IntOf(t, "columns");
            if (set.columns <= 0) {
                const int width = IntOf(t, "imagewidth");
                set.columns = std::max(1, (width - 2 * margin + spacing) / std::max(1, set.tileWidth + spacing));
            }
            set.source = sets_.AddSource(name, JoinMapPath(setFolder, image), set.tileWidth, set.tileHeight, margin, spacing, tall);
            if (set.columns > kMaxTileColumn + 1) Warn(out_, std::format("タイルセット「{}」は列が 256 を超えるので、256 列目から右は読みません", name));
        } else {
            // 画像を集めたタイルセット: タイルごとに絵の元 1 つ。
            for (const json::Value& tile : t.Get("tiles").Items()) {
                const std::string& tileImage = tile.Get("image").AsString();
                if (tileImage.empty()) continue;
                const int w = IntOf(tile, "imagewidth", set.tileWidth), h = IntOf(tile, "imageheight", set.tileHeight);
                const int id = IntOf(tile, "id");
                const int s = sets_.AddSource(std::format("{} {}", name, id), JoinMapPath(setFolder, tileImage), w, h, 0, 0, w != tw_ || h != th_);
                if (s) set.tileSources[id] = s;
            }
        }
        // タイルごとの情報。
        for (const json::Value& tile : t.Get("tiles").Items()) {
            const int id = IntOf(tile, "id");
            const auto where = Locate(set, id);
            if (!where) continue;
            const auto [source, column, row] = *where;
            TileInfo& info = sets_.Info(source, column, row);
            if (const json::Value& p = tile.Get("probability"); p.IsNumber()) info.weight = std::clamp(static_cast<float>(p.AsDouble()), 0.f, 1000.f);
            if (const std::string& type = tile.Get("type").AsString(); !type.empty()) sets_.AddTag(info, type);
            else if (const std::string& cls = tile.Get("class").AsString(); !cls.empty()) sets_.AddTag(info, cls);
            ReadProperties(tile.Get("properties"), info);
            const int imgW = set.tileSources.empty() ? set.tileWidth : IntOf(tile, "imagewidth", set.tileWidth);
            const int imgH = set.tileSources.empty() ? set.tileHeight : IntOf(tile, "imageheight", set.tileHeight);
            ReadCollision(tile.Get("objectgroup").Get("objects"), info, imgW, imgH);
            ReadAnimation(tile.Get("animation"), set, source, info, name);
        }
        sets_list_.push_back(std::move(set));
    }

    std::optional<std::tuple<int, int, int>> Locate(const TiledSet& set, int id) const {
        if (id < 0) return std::nullopt;
        if (!set.tileSources.empty() || set.source == 0) {
            const auto it = set.tileSources.find(id);
            if (it == set.tileSources.end()) return std::nullopt;
            return std::make_tuple(it->second, 0, 0);
        }
        const int column = id % std::max(1, set.columns), row = id / std::max(1, set.columns);
        if (column > kMaxTileColumn || row > kMaxTileRow) return std::nullopt;
        return std::make_tuple(set.source, column, row);
    }

    void ReadProperties(const json::Value& props, TileInfo& info) {
        for (const json::Value& p : props.Items()) {
            const std::string& type = p.Get("type").AsString();
            const std::string& name = p.Get("name").AsString();
            if (type == "class") {
                Warn(out_, std::format("プロパティ「{}」(クラス) は読みません", name));
                continue;
            }
            const TileFieldKind kind = type == "bool" ? TileFieldKind::Bool : type == "int" ? TileFieldKind::Int : type == "float" ? TileFieldKind::Number : TileFieldKind::Text;
            sets_.SetProperty(info, name, kind, ValueText(p.Get("value")));
        }
    }

    // タイルの当たり (タイルの左上からの画素。Y は下) → マスの中の 0〜1 (Y は上)。
    void ReadCollision(const json::Value& objects, TileInfo& info, int width, int height) {
        if (!objects.IsArray() || objects.Size() == 0) return;
        const float w = static_cast<float>(std::max(1, width)), h = static_cast<float>(std::max(1, height));
        std::vector<std::vector<Vec2>> polys;
        for (const json::Value& o : objects.Items()) {
            const float x = static_cast<float>(NumOf(o, "x")), y = static_cast<float>(NumOf(o, "y"));
            const float ow = static_cast<float>(NumOf(o, "width")), oh = static_cast<float>(NumOf(o, "height"));
            std::vector<Vec2> local;  // (オブジェクトの場所からの画素)
            if (o.Get("point").AsBool() || o.Find("polyline")) continue;
            if (const json::Value* poly = o.Find("polygon")) {
                for (const json::Value& p : poly->Items()) local.push_back({static_cast<float>(NumOf(p, "x")), static_cast<float>(NumOf(p, "y"))});
            } else if (o.Get("ellipse").AsBool()) {
                for (int i = 0; i < 8; ++i) {
                    const float a = static_cast<float>(i) * std::numbers::pi_v<float> / 4.f;
                    local.push_back({ow * 0.5f * (1 + std::cos(a)), oh * 0.5f * (1 + std::sin(a))});
                }
            } else if (ow > 0 && oh > 0) {
                local = {{0, 0}, {ow, 0}, {ow, oh}, {0, oh}};
            }
            if (local.size() < 3) continue;
            const float rot = static_cast<float>(NumOf(o, "rotation")) * std::numbers::pi_v<float> / 180.f;  // (時計回り。Y が下の画素で)
            const float c = std::cos(rot), s = std::sin(rot);
            std::vector<Vec2> poly;
            for (const Vec2& q : local) {
                const Vec2 r{q.x * c - q.y * s, q.x * s + q.y * c};
                poly.push_back({(x + r.x) / w, 1.f - (y + r.y) / h});
            }
            polys.push_back(std::move(poly));
        }
        bool merged = false;
        SetTileShapeFrom(info, polys, &merged);
        if (merged) Warn(out_, "1 つのタイルに当たりの形が 3 つ以上あるもの (と、合わせると四角いっぱいなどになるもの) は、それを包む 1 つの凸の形にしました");
    }

    void ReadAnimation(const json::Value& frames, const TiledSet& set, int source, TileInfo& info, const std::string& setName) {
        if (!frames.IsArray() || frames.Size() < 2) return;
        std::vector<int> packed;
        double total = 0;
        for (const json::Value& f : frames.Items()) {
            const auto where = Locate(set, IntOf(f, "tileid"));
            if (!where || std::get<0>(*where) != source) {
                Warn(out_, std::format("タイルセット「{}」の、別の画像のタイルへ動くアニメーションは読みません", setName));
                return;
            }
            packed.push_back(PackFrame(std::get<1>(*where), std::get<2>(*where)));
            total += std::max(1.0, NumOf(f, "duration", 100));
        }
        info.motion.frames = std::move(packed);
        info.motion.framesPerSecond = static_cast<float>(std::clamp(1000.0 * static_cast<double>(info.motion.frames.size()) / total, 0.1, 240.0));
        info.motion.loop = true;
        if (std::any_of(frames.Items().begin(), frames.Items().end(), [&](const json::Value& f) { return std::abs(NumOf(f, "duration", 100) - NumOf(frames.At(0), "duration", 100)) > 0.5; }))
            Warn(out_, "コマごとに長さが違うアニメーションは、長さの平均の速さにしました");
    }

    TileValue ValueOf(uint32_t raw) {
        const uint32_t gid = raw & kGidMask;
        if (gid == 0) return 0;
        if (raw & kGidRotate120) Warn(out_, "六角の 120 度の回転は読みません");
        const TiledSet* set = nullptr;
        for (const TiledSet& s : sets_list_)
            if (s.firstGid <= gid) set = &s;
        if (!set) return 0;
        const auto where = Locate(*set, static_cast<int>(gid - set->firstGid));
        if (!where) return 0;
        TileValue flips = 0;
        if (raw & kGidFlipX) flips |= kFlipX;
        if (raw & kGidFlipY) flips |= kFlipY;
        if (raw & kGidFlipD) flips |= kFlipDiagonal;
        return MakeTile(std::get<0>(*where), std::get<1>(*where), std::get<2>(*where), flips);
    }

    // 層の数の並び (配列か base64)。読めない: nullopt (警告を出す)。
    std::optional<std::vector<uint32_t>> GidsOf(const json::Value& data, const json::Value& layer, size_t count, const std::string& name) {
        std::vector<uint32_t> out;
        if (data.IsArray()) {
            out.reserve(data.Size());
            for (const json::Value& v : data.Items()) out.push_back(static_cast<uint32_t>(v.AsInt()));
            return out;
        }
        if (!data.IsString()) return out;
        const auto raw = DecodeBase64(data.AsString());
        if (!raw) {
            Warn(out_, std::format("層「{}」の base64 が読めません", name));
            return std::nullopt;
        }
        const std::string& compression = layer.Get("compression").AsString();
        std::string bytes(raw->begin(), raw->end());
        if (compression == "zlib" || compression == "gzip") {
            std::string_view body = bytes;
            bool ok = true;
            if (compression == "zlib") {
                ok = body.size() >= 6 && (static_cast<uint8_t>(body[0]) & 0x0F) == 8;
                if (ok) body = body.substr(2, body.size() - 6);
            } else {
                ok = body.size() >= 18 && static_cast<uint8_t>(body[0]) == 0x1F && static_cast<uint8_t>(body[1]) == 0x8B && body[2] == 8;
                if (ok) {
                    const uint8_t flags = static_cast<uint8_t>(body[3]);
                    size_t at = 10;
                    if (flags & 4) at += 2 + (static_cast<uint8_t>(body[10]) | (static_cast<size_t>(static_cast<uint8_t>(body[11])) << 8));
                    for (const uint8_t f : {uint8_t{8}, uint8_t{16}}) {
                        if (flags & f) {
                            while (at < body.size() && body[at] != 0) ++at;
                            ++at;
                        }
                    }
                    if (flags & 2) at += 2;
                    ok = at + 8 <= body.size();
                    if (ok) body = body.substr(at, body.size() - at - 8);
                }
            }
            zip::Problem problem = zip::Problem::None;
            std::optional<std::string> inflated = ok ? zip::Inflate(body, std::max<size_t>(count, 1) * 4, &problem) : std::nullopt;
            if (!inflated) {
                Warn(out_, std::format("層「{}」の圧縮 ({}) が解けません", name, compression));
                return std::nullopt;
            }
            bytes = std::move(*inflated);
        } else if (!compression.empty()) {
            Warn(out_, std::format("層「{}」の圧縮 {} は読めません。Tiled のマップの設定で、層の形式を CSV か base64 (zlib) にしてください", name, compression));
            return std::nullopt;
        }
        out.resize(bytes.size() / 4);
        for (size_t i = 0; i < out.size(); ++i) {
            out[i] = static_cast<uint32_t>(static_cast<uint8_t>(bytes[i * 4])) | (static_cast<uint32_t>(static_cast<uint8_t>(bytes[i * 4 + 1])) << 8) |
                     (static_cast<uint32_t>(static_cast<uint8_t>(bytes[i * 4 + 2])) << 16) | (static_cast<uint32_t>(static_cast<uint8_t>(bytes[i * 4 + 3])) << 24);
        }
        return out;
    }

    void PutCells(LayerBuilder& b, const std::vector<uint32_t>& gids, int x0, int y0, int width) {
        if (width <= 0) return;
        for (size_t i = 0; i < gids.size() && i < kMaxCells; ++i) {
            if ((gids[i] & kGidMask) == 0) continue;
            const int tx = x0 + static_cast<int>(i % static_cast<size_t>(width)), ty = y0 + static_cast<int>(i / static_cast<size_t>(width));
            b.Put(CellOf(tx, ty), ValueOf(gids[i]));
        }
    }

    void ReadLayers(const json::Value& layers, const std::string& prefix, Vec2 offsetPx, float opacity, Color tint, bool visible, std::vector<ImportedLayer>& out) {
        for (const json::Value& l : layers.Items()) {
            const std::string& type = l.Get("type").AsString();
            const std::string name = prefix + l.Get("name").AsString();
            const Vec2 offset{offsetPx.x + static_cast<float>(NumOf(l, "offsetx")), offsetPx.y + static_cast<float>(NumOf(l, "offsety"))};
            const float alpha = opacity * static_cast<float>(NumOf(l, "opacity", 1));
            Color color = ParseHexColor(l.Get("tintcolor").AsString());
            color = {color.r * tint.r, color.g * tint.g, color.b * tint.b, color.a * tint.a};
            const bool shown = visible && l.Get("visible").AsBool(true);
            if (type == "group") {
                ReadLayers(l.Get("layers"), name + "/", offset, alpha, color, shown, out);
                continue;
            }
            ImportedLayer base;
            base.name = name;
            base.visible = shown;
            base.color = {color.r, color.g, color.b, color.a * alpha};
            base.offset = PixelBase(offset);
            if (type == "tilelayer") {
                LayerBuilder b(base);
                const int width = IntOf(l, "width");
                if (const json::Value* chunks = l.Find("chunks"); chunks && chunks->IsArray()) {
                    for (const json::Value& c : chunks->Items()) {
                        const int cw = IntOf(c, "width"), ch = IntOf(c, "height");
                        if (const auto gids = GidsOf(c.Get("data"), l, static_cast<size_t>(std::max(0, cw)) * static_cast<size_t>(std::max(0, ch)), name))
                            PutCells(b, *gids, IntOf(c, "x"), IntOf(c, "y"), cw);
                    }
                } else if (const auto gids = GidsOf(l.Get("data"), l, static_cast<size_t>(std::max(0, width)) * static_cast<size_t>(std::max(0, IntOf(l, "height"))), name)) {
                    PutCells(b, *gids, IntOf(l, "x"), IntOf(l, "y"), width);
                }
                for (ImportedLayer& made : b.Finish()) out.push_back(std::move(made));
            } else if (type == "objectgroup") {
                base.objects = true;
                base.collision = false;
                for (const json::Value& o : l.Get("objects").Items()) base.items.push_back(ObjectOf(o));
                out.push_back(std::move(base));
            } else if (type == "imagelayer") {
                Warn(out_, std::format("画像の層「{}」は読みません (スプライトで置いてください)", name));
            }
        }
    }

    ImportedObject ObjectOf(const json::Value& o) const {
        ImportedObject obj;
        obj.name = o.Get("name").AsString();
        obj.type = o.Get("type").AsString().empty() ? o.Get("class").AsString() : o.Get("type").AsString();
        const float x = static_cast<float>(NumOf(o, "x")), y = static_cast<float>(NumOf(o, "y"));
        float w = static_cast<float>(NumOf(o, "width")), h = static_cast<float>(NumOf(o, "height"));
        Vec2 center{x + w * 0.5f, y + h * 0.5f};
        if (o.Get("gid").AsInt() != 0) center.y = y - h * 0.5f;  // (タイルのオブジェクトは左下が場所)
        const json::Value* points = o.Find("polygon");
        if (!points) points = o.Find("polyline");
        if (points && points->Size() > 0) {
            Vec2 mn{1e30f, 1e30f}, mx{-1e30f, -1e30f};
            for (const json::Value& p : points->Items()) {
                const Vec2 q{static_cast<float>(NumOf(p, "x")), static_cast<float>(NumOf(p, "y"))};
                mn = {std::min(mn.x, q.x), std::min(mn.y, q.y)};
                mx = {std::max(mx.x, q.x), std::max(mx.y, q.y)};
            }
            center = {x + (mn.x + mx.x) * 0.5f, y + (mn.y + mx.y) * 0.5f};
            w = mx.x - mn.x;
            h = mx.y - mn.y;
        } else if (o.Get("point").AsBool()) {
            center = {x, y};
            w = h = 0;
        }
        obj.position = PixelToPlane(center);
        obj.size = {w / static_cast<float>(tw_), h / static_cast<float>(tw_)};
        return obj;
    }
};

}  // namespace

std::optional<ImportedMap> ImportTiled(std::string_view bytes, const MapFileLoader& load, std::string* error) {
    const auto doc = ReadTiledDocument(bytes, "map", error);
    if (!doc) return std::nullopt;
    if (!doc->Find("layers") || !doc->Find("tilewidth")) {
        if (error) *error = "Tiled のマップではありません (layers と tilewidth がありません)";
        return std::nullopt;
    }
    ImportedMap out;
    if (!TiledReader(load, out).Read(*doc, error)) return std::nullopt;
    return out;
}

}  // namespace rm::tilemap
