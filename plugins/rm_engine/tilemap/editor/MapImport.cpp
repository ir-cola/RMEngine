#include "rm_engine/tilemap/editor/MapImport.h"

#include "rm_engine/tilemap/editor/MapImportParts.h"
#include "rm_engine/tilemap/runtime/TileCollision.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <format>

namespace rm::tilemap {

namespace {

std::string Lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

bool Near(float a, float b) { return std::abs(a - b) < 0.02f; }
bool Near(Vec2 a, Vec2 b) { return Near(a.x, b.x) && Near(a.y, b.y); }

// 点の並びが、軸にそろった四角か。そうなら最小と最大。
std::optional<std::pair<Vec2, Vec2>> AxisRect(const std::vector<Vec2>& p) {
    if (p.size() != 4) return std::nullopt;
    Vec2 mn = p[0], mx = p[0];
    for (const Vec2& q : p) {
        mn = {std::min(mn.x, q.x), std::min(mn.y, q.y)};
        mx = {std::max(mx.x, q.x), std::max(mx.y, q.y)};
    }
    for (const Vec2& q : p)
        if (!(Near(q.x, mn.x) || Near(q.x, mx.x)) || !(Near(q.y, mn.y) || Near(q.y, mx.y))) return std::nullopt;
    return std::make_pair(mn, mx);
}

}  // namespace

// --- 部品 ----------------------------------------------------------------------------------------

std::string MapFolderOf(std::string_view path) {
    const size_t slash = path.find_last_of("/\\");
    return slash == std::string_view::npos ? std::string() : std::string(path.substr(0, slash));
}

std::string JoinMapPath(std::string_view folder, std::string_view path) {
    std::string p(path);
    std::replace(p.begin(), p.end(), '\\', '/');
    const bool absolute = p.starts_with('/') || (p.size() > 1 && p[1] == ':');
    std::string all = absolute || folder.empty() ? p : std::string(folder) + "/" + p;
    std::replace(all.begin(), all.end(), '\\', '/');
    // "." と ".." をたたむ (先頭の ".." は残す: マップのフォルダより上)。
    std::vector<std::string> parts;
    std::string prefix;
    size_t at = 0;
    if (all.size() > 1 && all[1] == ':') {
        prefix = all.substr(0, 2) + "/";
        at = 2;
    } else if (all.starts_with('/')) {
        prefix = "/";
    }
    while (at <= all.size()) {
        const size_t slash = all.find('/', at);
        const std::string part = all.substr(at, slash == std::string::npos ? std::string::npos : slash - at);
        if (part == "..") {
            if (!parts.empty() && parts.back() != "..") parts.pop_back();
            else if (prefix.empty()) parts.push_back(part);
        } else if (!part.empty() && part != ".") {
            parts.push_back(part);
        }
        if (slash == std::string::npos) break;
        at = slash + 1;
    }
    std::string out = prefix;
    for (size_t i = 0; i < parts.size(); ++i) out += (i ? "/" : "") + parts[i];
    return out;
}

void SetTileShapeFrom(TileInfo& info, const std::vector<std::vector<Vec2>>& polygons, bool* merged) {
    std::vector<const std::vector<Vec2>*> used;
    for (const auto& p : polygons)
        if (p.size() >= 3) used.push_back(&p);
    info.points.clear();
    info.points2.clear();
    if (used.empty()) {
        info.shape = TileShape::None;
        return;
    }
    if (used.size() == 1) {
        const std::vector<Vec2>& p = *used[0];
        if (const auto rect = AxisRect(p)) {
            const auto [mn, mx] = *rect;
            struct Known {
                Vec2 mn, mx;
                TileShape shape;
            };
            static constexpr Known kRects[] = {
                {{0, 0}, {1, 1}, TileShape::Full},      {{0, 0.5f}, {1, 1}, TileShape::Top},   {{0, 0}, {1, 0.5f}, TileShape::Bottom},
                {{0, 0}, {0.5f, 1}, TileShape::Left}, {{0.5f, 0}, {1, 1}, TileShape::Right},
            };
            for (const Known& k : kRects) {
                if (Near(mn, k.mn) && Near(mx, k.mx)) {
                    info.shape = k.shape;
                    return;
                }
            }
        }
        if (p.size() == 3) {
            // 直角三角形で、3 つの角がマスの角: 無い角の向かいが直角の角。
            static constexpr Vec2 kCorners[4] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};  // 左下・右下・右上・左上
            bool has[4] = {};
            int found = 0;
            for (const Vec2& q : p) {
                for (int i = 0; i < 4; ++i) {
                    if (Near(q, kCorners[i]) && !has[i]) {
                        has[i] = true;
                        ++found;
                        break;
                    }
                }
            }
            if (found == 3) {
                static constexpr TileShape kByMissing[4] = {TileShape::SlopeTopRight, TileShape::SlopeTopLeft, TileShape::SlopeBottomLeft,
                                                            TileShape::SlopeBottomRight};
                for (int i = 0; i < 4; ++i) {
                    if (!has[i]) {
                        info.shape = kByMissing[i];
                        return;
                    }
                }
            }
        }
    }
    std::vector<Vec2> all;
    for (const auto* p : used)
        for (const Vec2& q : *p) all.push_back({std::clamp(q.x, 0.f, 1.f), std::clamp(q.y, 0.f, 1.f)});
    std::vector<Vec2> hull = ConvexHull(std::move(all));
    if (hull.size() < 3) {
        info.shape = TileShape::None;
        return;
    }
    // (凸包が四角いっぱいなどになったら決まった形で)
    TileInfo again;
    if (used.size() > 1 || hull.size() != used[0]->size()) {
        SetTileShapeFrom(again, {hull});
        if (again.shape != TileShape::Custom) {
            if (merged && used.size() > 1) *merged = true;
            info.shape = again.shape;
            return;
        }
    }
    info.shape = TileShape::Custom;
    if (used.size() == 2) {  // (2 つ: 自分で描く形の 1 つ目と 2 つ目。それぞれ包む凸の形)
        std::vector<Vec2> hulls[2];
        for (int k = 0; k < 2; ++k) {
            std::vector<Vec2> one;
            for (const Vec2& q : *used[static_cast<size_t>(k)]) one.push_back({std::clamp(q.x, 0.f, 1.f), std::clamp(q.y, 0.f, 1.f)});
            hulls[k] = ConvexHull(std::move(one));
        }
        if (hulls[0].size() >= 3 && hulls[1].size() >= 3) {
            info.points = std::move(hulls[0]);
            info.points2 = std::move(hulls[1]);
            return;
        }
    }
    if (merged && used.size() > 1) *merged = true;
    info.points = std::move(hull);
}

bool IsSolidTagName(std::string_view name) {
    static constexpr std::string_view kNames[] = {"solid", "wall", "walls", "collision", "collider", "block", "ground", "platform", "obstacle"};
    const std::string n = Lower(name);
    return std::find(std::begin(kNames), std::end(kNames), n) != std::end(kNames);
}

Color ParseHexColor(std::string_view text, Color def) {
    if (text.starts_with('#')) text.remove_prefix(1);
    if (text.size() != 6 && text.size() != 8) return def;
    uint32_t v = 0;
    for (char c : text) {
        int d = 0;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else return def;
        v = v * 16 + static_cast<uint32_t>(d);
    }
    const float alpha = text.size() == 8 ? static_cast<float>((v >> 24) & 0xFF) / 255.f : 1.f;
    return Color::Hex(v & 0xFFFFFF, alpha);
}

bool IsImportableMap(std::string_view fileName) {
    const std::string n = Lower(fileName);
    return n.ends_with(".tmx") || n.ends_with(".tmj") || n.ends_with(".ldtk");
}

std::optional<ImportedMap> ImportMapFile(std::string_view fileName, std::string_view bytes, const MapFileLoader& load, std::string* error) {
    const std::string n = Lower(fileName);
    if (n.ends_with(".tmx") || n.ends_with(".tmj")) return ImportTiled(bytes, load, error);
    if (n.ends_with(".ldtk")) {
        std::string_view stem = fileName;
        if (const size_t slash = stem.find_last_of("/\\"); slash != std::string_view::npos) stem.remove_prefix(slash + 1);
        stem.remove_suffix(5);
        return ImportLdtk(bytes, load, stem, error);
    }
    if (error) *error = "Tiled (.tmx / .tmj) か LDtk (.ldtk) のファイルではありません";
    return std::nullopt;
}

// --- 組み立て --------------------------------------------------------------------------------------

namespace import_parts {

void Warn(ImportedMap& map, std::string text) {
    if (std::find(map.warnings.begin(), map.warnings.end(), text) == map.warnings.end()) map.warnings.push_back(std::move(text));
}

int TilesetBuilder::AddSource(std::string name, std::string path, int tileWidth, int tileHeight, int margin, int spacing, bool tall) {
    if (map_.tileset.sources.size() >= static_cast<size_t>(kMaxSourceId)) {
        Warn(map_, std::format("絵の元が {} 個を超えたので、「{}」から後は読みません", kMaxSourceId, name));
        return 0;
    }
    TileSource s;
    s.id = static_cast<int>(map_.tileset.sources.size()) + 1;
    s.name = std::move(name);
    s.tileWidth = std::clamp(tileWidth, 1, 4096);
    s.tileHeight = std::clamp(tileHeight, 1, 4096);
    s.margin = std::clamp(margin, 0, 4096);
    s.spacing = std::clamp(spacing, 0, 4096);
    s.tall = tall;
    map_.tileset.sources.push_back(s);
    ImportedImage img;
    img.source = s.id;
    img.path = std::move(path);
    map_.images.push_back(std::move(img));
    return s.id;
}

int TilesetBuilder::AddMadeSource(std::string name, std::string fileName, int tileWidth, int tileHeight, int width, int height, std::vector<uint8_t> rgba) {
    const int id = AddSource(std::move(name), {}, tileWidth, tileHeight, 0, 0, false);
    if (id == 0) return 0;
    ImportedImage& img = map_.images.back();
    img.madeName = std::move(fileName);
    img.width = width;
    img.height = height;
    img.rgba = std::move(rgba);
    return id;
}

TileInfo& TilesetBuilder::Info(int source, int column, int row) {
    const TileValue key = MakeTile(source, column, row);
    auto it = infos_.find(key);
    if (it == infos_.end()) {
        TileInfo info;
        info.source = source;
        info.column = column;
        info.row = row;
        it = infos_.emplace(key, std::move(info)).first;
    }
    return it->second;
}

void TilesetBuilder::SetProperty(TileInfo& info, const std::string& name, TileFieldKind kind, const std::string& value) {
    if (name.empty()) return;
    const TileField* field = FindField(map_.tileset, name);
    if (!field) {
        TileField f;
        f.name = name;
        f.kind = kind;
        f.defaultValue = kind == TileFieldKind::Bool ? "false" : kind == TileFieldKind::Text ? "" : "0";
        map_.tileset.fields.push_back(std::move(f));
        field = &map_.tileset.fields.back();
    } else if (field->kind != kind && std::find(warnedFields_.begin(), warnedFields_.end(), name) == warnedFields_.end()) {
        warnedFields_.push_back(name);
        Warn(map_, std::format("プロパティ「{}」の種類がタイルによって違うので、最初の種類で読みます", name));
    }
    SetTileData(map_.tileset, info, name, value);
    if (field->kind == TileFieldKind::Bool && value == "true") AddTag(info, name);
}

void TilesetBuilder::AddTag(TileInfo& info, const std::string& tag) {
    if (!tag.empty() && std::find(info.tags.begin(), info.tags.end(), tag) == info.tags.end()) info.tags.push_back(tag);
}

void TilesetBuilder::Finish() {
    for (auto& [key, info] : infos_) SetTile(map_.tileset, std::move(info));  // (既定のままのものは入らない)
    infos_.clear();
}

void LayerBuilder::Put(Cell c, TileValue v) {
    if (IsEmpty(v)) return;
    for (TileStore& s : stores_) {
        if (IsEmpty(s.Get(c))) {
            s.Set(c, v);
            return;
        }
    }
    stores_.emplace_back().Set(c, v);
}

std::vector<ImportedLayer> LayerBuilder::Finish() {
    std::vector<ImportedLayer> out;
    if (stores_.empty()) {
        out.push_back(base_);
        return out;
    }
    for (size_t i = 0; i < stores_.size(); ++i) {
        ImportedLayer l = base_;
        if (i > 0) l.name += std::format(" {}", i + 1);
        l.chunks = stores_[i].Save();
        out.push_back(std::move(l));
    }
    return out;
}

}  // namespace import_parts

}  // namespace rm::tilemap
