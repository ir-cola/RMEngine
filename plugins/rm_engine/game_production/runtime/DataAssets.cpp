#include "rm_engine/game_production/runtime/DataAssets.h"

#include <algorithm>
#include <cstring>
#include <format>
#include <limits>

namespace rm::game_production {

std::optional<DataDoc> ParseDataAsset(std::string_view bytes, std::string* why) {
    const auto fail = [&](const char* text) -> std::optional<DataDoc> {
        if (why) *why = text;
        return std::nullopt;
    };
    const auto v = json::Parse(bytes);
    if (!v || !v->IsObject()) return fail("JSON として読めません");
    if (v->Get("kind").AsString() != kDataAssetKind) return fail("データのアセットではありません (kind が違います)");
    DataDoc d;
    d.type = v->Get("type").AsString();
    if (d.type.empty()) return fail("型 (type) がありません");
    d.data = v->Get("data");
    if (!d.data.IsObject()) d.data = json::Value::MakeObject();
    return d;
}

std::string WriteDataAsset(std::string_view type, const json::Value& data, const json::Value* doc) {
    json::Value out = doc && doc->IsObject() ? *doc : json::Value::MakeObject();
    out.Set("kind", json::Value(std::string(kDataAssetKind)));
    out.Set("format", json::Value(kDataAssetFormat));
    out.Set("type", json::Value(std::string(type)));
    out.Set("data", data);
    return json::Write(out);
}

std::string FreshDataAsset(const DataTypeInfo& type) {
    if (!type.type) return WriteDataAsset(type.name, json::Value::MakeObject());
    const reflect::Object fresh(*type.type);
    return WriteDataAsset(type.name, reflect::Save(*type.type, fresh.Get()));
}

std::string DataAssetName(std::string_view file) {
    const size_t slash = file.find_last_of("/\\");
    std::string_view name = slash == std::string_view::npos ? file : file.substr(slash + 1);
    const std::string_view ext = kDataAssetExtension;
    if (name.size() <= ext.size()) return {};
    std::string tail(name.substr(name.size() - ext.size()));
    std::transform(tail.begin(), tail.end(), tail.begin(), [](char c) { return static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c); });
    if (tail != ext) return {};
    return std::string(name.substr(0, name.size() - ext.size()));
}

// --- 遊んでいる間 -----------------------------------------------------------------------------------

DataCache::DataCache(std::vector<DataAssetEntry> entries, Reader read, TypeOf typeOf, Log log)
    : entries_(std::move(entries)), read_(std::move(read)), typeOf_(std::move(typeOf)), log_(std::move(log)) {
    std::stable_sort(entries_.begin(), entries_.end(), [](const DataAssetEntry& a, const DataAssetEntry& b) {
        return a.name != b.name ? a.name < b.name : a.guid < b.guid;
    });
}

void DataCache::Tell(int level, const std::string& text) {
    if (std::find(told_.begin(), told_.end(), text) != told_.end()) return;
    told_.push_back(text);
    if (log_) log_(level, text);
}

DataCache::Loaded* DataCache::Load(const DataAssetEntry& e) {
    if (auto it = byGuid_.find(e.guid); it != byGuid_.end()) return it->second.get();
    auto l = std::make_unique<Loaded>();
    l->name = e.name;
    Loaded* at = l.get();
    byGuid_.emplace(e.guid, std::move(l));
    const std::optional<std::string> bytes = read_ ? read_(AssetRef{e.guid}) : std::nullopt;
    if (!bytes) {
        Tell(1, std::format("データ「{}」を読めません", e.name));
        return at;
    }
    std::string why;
    std::optional<DataDoc> doc = ParseDataAsset(*bytes, &why);
    if (!doc) {
        Tell(1, std::format("データ「{}」: {}", e.name, why));
        return at;
    }
    at->type = doc->type;
    const reflect::TypeDesc* type = typeOf_ ? typeOf_(doc->type) : nullptr;
    if (!type) {
        Tell(1, std::format("データ「{}」の型 {} がスクリプトにありません (RM_STRUCT を消したか、スクリプトのビルドがまだです)", e.name, doc->type));
        return at;
    }
    at->object = reflect::Object(*type);
    reflect::Warnings warnings;
    reflect::Load(*type, at->object.Get(), doc->data, &at->unknowns, &warnings);
    for (const std::string& w : warnings) Tell(1, std::format("データ「{}」: {}", e.name, w));
    at->ok = !at->object.Empty();
    if (at->ok) byValue_[at->object.Get()] = at;
    return at;
}

const void* DataCache::Get(std::string_view guid, std::string_view type) {
    const auto e = std::find_if(entries_.begin(), entries_.end(), [&](const DataAssetEntry& x) { return x.guid == guid; });
    if (e == entries_.end()) {
        Tell(1, std::format("データ ({}) がプロジェクトにありません", guid));
        return nullptr;
    }
    const Loaded* l = Load(*e);
    if (!l->ok) return nullptr;
    if (l->type != type) {
        Tell(1, std::format("データ「{}」は {} です ({} として読もうとしました)", l->name, l->type, type));
        return nullptr;
    }
    return l->object.Get();
}

const std::vector<const void*>& DataCache::All(std::string_view type) {
    if (auto it = byType_.find(type); it != byType_.end()) return it->second;
    std::vector<const void*> out;
    for (const DataAssetEntry& e : entries_) {
        const Loaded* l = Load(e);
        if (l->ok && l->type == type) out.push_back(l->object.Get());
    }
    return byType_.emplace(std::string(type), std::move(out)).first->second;
}

const void* DataCache::Find(std::string_view type, std::string_view name) {
    for (const DataAssetEntry& e : entries_) {
        if (e.name != name) continue;
        const Loaded* l = Load(e);
        if (l->ok && l->type == type) return l->object.Get();
    }
    return nullptr;
}

const std::string* DataCache::NameOf(const void* value) const {
    const auto it = byValue_.find(value);
    return it == byValue_.end() ? nullptr : &it->second->name;
}

DataCache* DataCacheOf(ScriptWorld& world) {
    if (world.dataCache) return world.dataCache.get();
    if (!world.dataAssets || !world.asset || !world.dataType) return nullptr;
    auto log = world.log;
    world.dataCache = std::make_shared<DataCache>(world.dataAssets(), world.asset, world.dataType,
                                                  [log](int level, std::string_view t) {
                                                      if (log) log(level, t);
                                                  });
    return world.dataCache.get();
}

namespace {

ScriptWorld& W(void* ctx) { return *static_cast<ScriptWorld*>(ctx); }
std::string_view Text(const char* s) { return s ? std::string_view(s) : std::string_view(); }

const void* ApiGet(void* ctx, const char* guid, const char* type) {
    DataCache* c = DataCacheOf(W(ctx));
    return c && guid && *guid ? c->Get(Text(guid), Text(type)) : nullptr;
}
uint32_t ApiCount(void* ctx, const char* type) {
    DataCache* c = DataCacheOf(W(ctx));
    return c ? static_cast<uint32_t>(std::min<size_t>(c->All(Text(type)).size(), std::numeric_limits<uint32_t>::max())) : 0;
}
const void* ApiAt(void* ctx, const char* type, uint32_t i) {
    DataCache* c = DataCacheOf(W(ctx));
    if (!c) return nullptr;
    const std::vector<const void*>& all = c->All(Text(type));
    return i < all.size() ? all[i] : nullptr;
}
const void* ApiFind(void* ctx, const char* type, const char* name) {
    DataCache* c = DataCacheOf(W(ctx));
    return c ? c->Find(Text(type), Text(name)) : nullptr;
}
uint32_t ApiName(void* ctx, const void* value, char* buf, uint32_t cap) {
    DataCache* c = DataCacheOf(W(ctx));
    const std::string* n = c ? c->NameOf(value) : nullptr;
    const std::string_view s = n ? std::string_view(*n) : std::string_view();
    if (buf && cap > 0) {
        const size_t k = std::min<size_t>(s.size(), cap - 1);
        std::memcpy(buf, s.data(), k);
        buf[k] = '\0';
    }
    return static_cast<uint32_t>(std::min<size_t>(s.size(), std::numeric_limits<uint32_t>::max()));
}
constexpr RmDataApi kTable{&ApiGet, &ApiCount, &ApiAt, &ApiFind, &ApiName};

}  // namespace

const ScriptApiPart& ScriptDataPart() {
    static const ScriptApiPart part{RM_PART_DATA, RM_PART_DATA_VERSION, &kTable};
    return part;
}

}  // namespace rm::game_production
