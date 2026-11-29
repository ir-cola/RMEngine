#include "rm_engine/game_x_tilemap/runtime/TileSave.h"

#include "core/reflect/Data.h"
#include "rm_engine/game_x_tilemap/runtime/TileLayer.h"

#include <format>
#include <set>
#include <string>

namespace rm::game_x_tilemap {

namespace {

using game_production::Scene;
using game_production::SceneEntity;

// FNV-1a 64 (区画の文字の印。比べるだけ)。
std::string Hash(const std::string& s) {
    uint64_t h = 1469598103934665603ull;
    for (const char c : s) {
        h ^= static_cast<unsigned char>(c);
        h *= 1099511628211ull;
    }
    return std::format("{:016x}", h);
}

std::string ChunkKey(int x, int y) { return std::format("{},{}", x, y); }

// 層の欄 (区画は除く)。
json::Value Fields(const TileLayer& layer) {
    json::Value v = reflect::Save(layer, nullptr);
    v.Erase("chunks");
    v.Erase("chunk");
    return v;
}

json::Value Baseline(const Scene& scene) {
    json::Value out = json::Value::MakeObject();
    for (const SceneEntity& e : scene.Entities()) {
        const TileLayer* l = LayerOf(scene, e.data.id);
        if (!l) continue;
        json::Value chunks = json::Value::MakeObject();
        for (const tilemap::TileChunk& ch : l->chunks) chunks.Set(ChunkKey(ch.x, ch.y), Hash(ch.cells));
        out.Set(std::to_string(e.data.id), std::move(chunks));
    }
    return out;
}

json::Value Capture(const Scene& scene, const json::Value& baseline, int base) {
    const std::string mark = reflect::TypeOf<game_production::Saveable>().name;
    json::Value layers = json::Value::MakeArray();
    for (const game_production::TreeEntry& t : scene.TreeOrder()) {
        const int id = t.entity->data.id;
        if (base > 0 && id >= base) continue;  // (ゲームの中で作った物: 部品の値のほうで書く)
        const TileLayer* l = LayerOf(scene, id);
        const game_production::Component* m = t.entity->FindComponent(mark);
        if (!l || !m || !m->Known()) continue;
        const auto& saveable = *static_cast<const game_production::Saveable*>(m->value.Get());
        const json::Value& before = baseline.Get(std::to_string(id));
        json::Value chunks = json::Value::MakeArray();
        std::set<std::string> now;
        auto put = [&](int x, int y, const std::string& cells) {
            json::Value c = json::Value::MakeObject();
            c.Set("x", x);
            c.Set("y", y);
            c.Set("cells", cells);
            chunks.Push(std::move(c));
        };
        for (const tilemap::TileChunk& ch : l->chunks) {
            const std::string key = ChunkKey(ch.x, ch.y);
            now.insert(key);
            if (!before.IsObject() || before.Get(key).AsString() != Hash(ch.cells)) put(ch.x, ch.y, ch.cells);
        }
        if (before.IsObject()) {
            for (const auto& [key, value] : before.Members()) {
                if (now.contains(key)) continue;
                const size_t comma = key.find(',');
                if (comma != std::string::npos) put(std::atoi(key.c_str()), std::atoi(key.c_str() + comma + 1), "");  // 空になった区画
            }
        }
        if (chunks.Items().empty() && !saveable.everything) continue;
        json::Value rec = json::Value::MakeObject();
        rec.Set("id", id);
        if (saveable.everything) rec.Set("layer", Fields(*l));
        rec.Set("chunks", std::move(chunks));
        layers.Push(std::move(rec));
    }
    if (layers.Items().empty()) return {};
    json::Value out = json::Value::MakeObject();
    out.Set("format", 1);
    out.Set("layers", std::move(layers));
    return out;
}

void Apply(Scene& scene, const json::Value& data, std::vector<std::string>& warnings) {
    const std::string type = reflect::TypeOf<TileLayer>().name;
    for (const json::Value& rec : data.Get("layers").Items()) {
        const int id = static_cast<int>(rec.Get("id").AsInt(0));
        SceneEntity* e = scene.Find(id);
        if (!e) {
            warnings.push_back(std::format("タイルの層 (id {}) がシーンにありません。飛ばします", id));
            continue;
        }
        game_production::Component* c = e->FindComponent(type);
        const json::Value* fields = rec.Find("layer");
        if (!c && fields) {  // (ゲームの中で足した層: 足し直す)
            if (const reflect::TypeDesc* t = reflect::FindTypeNamed(scene.ComponentTypes(), type); t && scene.AddComponent(id, *t)) {
                c = scene.Find(id)->FindComponent(type);
            }
        }
        if (!c || !c->Known()) {
            warnings.push_back(std::format("「{}」にタイルの層がありません。飛ばします", scene.Find(id)->data.name));
            continue;
        }
        auto& layer = *static_cast<TileLayer*>(c->value.Get());
        if (fields && fields->IsObject()) {
            reflect::Warnings more;
            reflect::Load(layer, *fields, nullptr, &more);  // (区画の欄は無いので、そのまま)
            for (const auto& w : more) warnings.push_back(w);
        }
        for (const json::Value& ch : rec.Get("chunks").Items()) {
            tilemap::SetChunkCells(layer.chunks, static_cast<int>(ch.Get("x").AsInt(0)), static_cast<int>(ch.Get("y").AsInt(0)), ch.Get("cells").AsString());
        }
    }
}

}  // namespace

const game_production::WorldSavePartInfo& TileSavePart() {
    static const std::string kLayerType = reflect::TypeOf<TileLayer>().name;
    static const game_production::WorldSavePartInfo kPart{"rm_engine.game_x_tilemap", kLayerType.c_str(), &Baseline, &Capture, &Apply};
    return kPart;
}

}  // namespace rm::game_x_tilemap
