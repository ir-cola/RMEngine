#include "rm_engine/terrain/runtime/TerrainFile.h"

#include "base/Json.h"

#include <format>

namespace rm::terrain {

std::optional<TerrainFile> ReadTerrainFile(std::string_view bytes, std::string* error, reflect::Unknowns* unknowns) {
    json::ParseError pe;
    const auto v = json::Parse(bytes, &pe);
    if (!v) {
        if (error) *error = std::format("JSON として読めません ({} 行目: {})", pe.line, pe.message);
        return std::nullopt;
    }
    if (!v->IsObject() || v->Get("kind").AsString() != kTerrainKind) {
        if (error) *error = "地形のファイルではありません";
        return std::nullopt;
    }
    if (const json::Value* f = v->Find("format"); f && f->AsInt() > kTerrainFormat) {
        if (error) *error = std::format("新しい版で作った地形です (形式 {} / この版は {} まで)", f->AsInt(), kTerrainFormat);
        return std::nullopt;
    }
    TerrainFile t;
    reflect::Unknowns u;
    reflect::Load(t, *v, &u);
    if (unknowns) *unknowns = std::move(u);
    return t;
}

std::string WriteTerrainFile(const TerrainFile& file, const reflect::Unknowns* unknowns) {
    TerrainFile out = file;
    out.kind = kTerrainKind;
    out.format = kTerrainFormat;
    return json::Write(reflect::Save(out, unknowns));
}

std::string ChunkPartName(int x, int z) { return std::format("{}_{}", x, z); }

std::optional<TerrainChunkFile> ReadChunkPart(std::string_view bytes, std::string* error, reflect::Unknowns* unknowns) {
    json::ParseError pe;
    const auto v = json::Parse(bytes, &pe);
    if (!v) {
        if (error) *error = std::format("JSON として読めません ({} 行目: {})", pe.line, pe.message);
        return std::nullopt;
    }
    if (!v->IsObject() || v->Get("kind").AsString() != kChunkPartKind) {
        if (error) *error = "地形の区画のファイルではありません";
        return std::nullopt;
    }
    if (const json::Value* f = v->Find("format"); f && f->AsInt() > kChunkPartFormat) {
        if (error) *error = std::format("新しい版で作った区画です (形式 {} / この版は {} まで)", f->AsInt(), kChunkPartFormat);
        return std::nullopt;
    }
    TerrainChunkPart part;
    reflect::Unknowns u;
    reflect::Load(part, *v, &u);
    if (unknowns) *unknowns = std::move(u);
    return std::move(part.chunk);
}

std::string WriteChunkPart(const TerrainChunkFile& chunk, const reflect::Unknowns* unknowns) {
    TerrainChunkPart part;
    part.chunk = chunk;
    return json::Write(reflect::Save(part, unknowns));
}

}  // namespace rm::terrain
