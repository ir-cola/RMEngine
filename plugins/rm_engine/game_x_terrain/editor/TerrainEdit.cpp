#include "rm_engine/game_x_terrain/editor/TerrainEdit.h"

#include "base/FileName.h"
#include "base/Log.h"
#include "base/Utf.h"
#include "core/asset/AssetIndex.h"
#include "editor/assets/AssetContentCommand.h"
#include "editor/lang/Lang.h"
#include "editor/project/Project.h"
#include "platform/Image.h"
#include "platform/Shell.h"
#include "rm_engine/game_production/editor/SceneView.h"
#include "rm_engine/game_x_terrain/runtime/TerrainRenderer.h"
#include "rm_engine/space3d/runtime/Transform.h"
#include "rm_engine/terrain/runtime/TerrainFile.h"

#include <algorithm>
#include <filesystem>
#include <format>

namespace rm::game_x_terrain {

terrain::BrushSettings TerrainEditing::Brush() const {
    terrain::BrushSettings b;
    b.radius = settings.radius;
    b.strength = settings.strength;
    b.soft = settings.soft;
    b.target = settings.flatHeight;
    b.layer = settings.layer;
    return b;
}

const terrain::TerrainLayer* PaintLayer(const terrain::TerrainData& t) {
    if (t.layers.empty()) return nullptr;
    const int at = t.LayerIndex(Editing().settings.layer);
    return &t.layers[static_cast<size_t>(std::max(at, 0))];
}

std::wstring LayerName(const terrain::TerrainLayer& layer) {
    return layer.name.empty() ? editor::TrF(L"層 {}", layer.id) : Utf8ToWide(layer.name);
}

const terrain::TerrainFoliage* PaintFoliage(const terrain::TerrainData& t) {
    if (t.foliage.empty()) return nullptr;
    const int at = t.FoliageIndex(Editing().settings.foliage);
    return &t.foliage[static_cast<size_t>(std::max(at, 0))];
}

std::wstring FoliageName(editor::SoftwareHost& host, const terrain::TerrainFoliage& foliage) {
    if (foliage.kind.Empty()) return editor::TrF(L"草木 {}", foliage.id);
    const std::wstring stem = host.AssetFile(foliage.kind).stem().wstring();
    return stem.empty() ? editor::TrF(L"草木 {}", foliage.id) : stem;
}

std::optional<terrain::FoliageFile> ReadKind(editor::SoftwareHost& host, const AssetRef& ref) {
    if (ref.Empty()) return std::nullopt;
    const auto bytes = host.AssetContent(ref);
    return bytes ? terrain::ReadFoliageFile(*bytes, nullptr) : std::nullopt;
}

std::string NewFoliageBytes() { return terrain::WriteFoliageFile(terrain::FoliageFile{}); }

TerrainEditing& Editing() {
    static TerrainEditing editing;
    return editing;
}

std::optional<TerrainTarget> FindTarget(const game_production::Scene& scene, std::span<const int> selection) {
    const std::string type = reflect::TypeOf<TerrainRenderer>().name;
    auto of = [&](const game_production::SceneEntity* e) -> const TerrainRenderer* {
        const game_production::Component* c = e ? e->FindComponent(type) : nullptr;
        return c && c->Known() ? static_cast<const TerrainRenderer*>(c->value.Get()) : nullptr;
    };
    for (auto it = selection.rbegin(); it != selection.rend(); ++it) {
        if (const TerrainRenderer* t = of(scene.Find(*it))) return TerrainTarget{*it, t->terrain};
    }
    for (const game_production::TreeEntry& e : scene.TreeOrder()) {
        if (const TerrainRenderer* t = of(e.entity); t && !t->terrain.Empty()) return TerrainTarget{e.entity->data.id, t->terrain};
    }
    return std::nullopt;
}

StoredTerrain* EditTerrain(editor::SoftwareHost& host, const AssetRef& ref, double now, bool force) {
    const TerrainStore::Reader read{[&host](const AssetRef& r) { return host.AssetContent(r); },
                                    PartReader([&host](const AssetRef& r) { return host.AssetFile(r); }, {})};
    return Terrains().Get(ref, read, [&host](const AssetRef& r) { return PathToUtf8(host.AssetFile(r).filename().wstring()); }, now, true, force);
}

TerrainStore::PartWriter PartWriterFor(const std::filesystem::path& terrainFile) {
    if (terrainFile.empty()) return {};
    return [terrainFile](int x, int z, std::string_view bytes) {
        const std::filesystem::path at = ChunkPartFile(terrainFile, x, z);
        std::error_code ec;
        std::filesystem::create_directories(at.parent_path(), ec);
        std::string err;
        if (platform::WriteFileAtomic(at, bytes, &err)) return true;
        log::Warn("地形の区画のファイル {} に書けません: {}", PathToUtf8(at), err);
        return false;
    };
}

void WriteTerrain(editor::SoftwareHost& host, const AssetRef& ref, StoredTerrain& s) {
    if (!s.editable) return;
    host.SetAssetContent(ref, TerrainStore::Write(s, PartWriterFor(host.AssetFile(ref))));
}

namespace {

// 見出し (大きさ・層・草木の種類) の JSON: 区画の外が同じかを比べる。
std::string HeaderText(const terrain::TerrainData& t) {
    terrain::TerrainFile f;
    f.cell = t.size.cell;
    f.chunksX = t.size.chunksX;
    f.chunksZ = t.size.chunksZ;
    f.low = t.size.low;
    f.high = t.size.high;
    f.layers = t.layers;
    f.foliage = t.foliage;
    return terrain::WriteTerrainFile(f);
}

size_t ChunkBytes(const terrain::TerrainChunk& c) {
    return c.heights.size() * sizeof(float) + c.holes.size() + c.weights.size() + c.density.size() + c.plants.size() * sizeof(terrain::Plant);
}

}  // namespace

bool SameTerrain(const terrain::TerrainData& a, const terrain::TerrainData& b) { return a.chunks == b.chunks && HeaderText(a) == HeaderText(b); }

void EditTerrainLayers(editor::SoftwareHost& host, const AssetRef& ref, const std::string& label, uint64_t merge,
                       const std::function<bool(terrain::TerrainData&)>& change) {
    StoredTerrain* s = EditTerrain(host, ref, Terrains().Now(), true);
    if (!s || !s->editable) return;
    terrain::TerrainData after = s->data;  // (区画は同じ写しを指す: 変えるのは change が差し替えた物だけ)
    if (!change(after) || SameTerrain(after, s->data)) return;
    const uint64_t key = merge != 0 ? merge ^ editor::AssetContentCommand::MergeKey(ref.guid) : 0;
    host.History().Push(std::make_unique<TerrainContentCommand>(host, ref, s->data, std::move(after), label, key), false);
}

std::optional<terrain::HeightImage> ReadHeightImageFile(const std::filesystem::path& file, std::string* error) {
    const auto bytes = platform::ReadFileBytes(file, error);
    if (!bytes) return std::nullopt;
    const std::string ext = asset::Extension(PathToUtf8(file.filename()));
    if (ext == ".raw" || ext == ".r16") return terrain::ReadRaw16(*bytes, error);
    const auto gray = platform::DecodeGray16(platform::ThreadImagingFactory(),
                                             std::span(reinterpret_cast<const uint8_t*>(bytes->data()), bytes->size()), error);
    if (!gray) return std::nullopt;
    terrain::HeightImage out;
    out.width = static_cast<int>(gray->width);
    out.height = static_cast<int>(gray->height);
    out.pixels = std::move(gray->pixels);
    return out;
}

std::optional<std::string> HeightImagePng(const terrain::TerrainData& t, float black, float white, std::string* error) {
    terrain::HeightImage image = terrain::HeightImageOf(t, black, white);
    platform::Gray16 gray;
    gray.width = static_cast<uint32_t>(image.width);
    gray.height = static_cast<uint32_t>(image.height);
    gray.pixels = std::move(image.pixels);
    return platform::EncodeGray16Png(platform::ThreadImagingFactory(), gray, error);
}

terrain::TerrainData TerrainFromImage(const terrain::HeightImage& image) {
    const terrain::TerrainSize fresh;
    const terrain::TerrainData blank = terrain::NewTerrain(terrain::SizeForImage(image, 1.f, fresh.low, fresh.high), editor::TrU8("土"));
    return terrain::ApplyHeightImage(blank, image, 0.f, kHeightImageWhite);
}

std::string NewTerrainBytes() { return terrain::WriteTerrainFile(terrain::EncodeTerrain(terrain::NewTerrain({}, editor::TrU8("土")))); }

AssetRef CreateTerrainFile(editor::SoftwareHost& host, std::string name) {
    namespace fs = std::filesystem;
    const fs::path dir = host.GetProject().AssetsDir() / L"Terrains";
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (ValidateFileName(name, 48) != FileNameError::None) name = editor::TrU8("地形");
    fs::path file;
    for (int n = 1; n < 1000; ++n) {
        file = dir / PathFromUtf8(n == 1 ? name + terrain::kTerrainExtension : std::format("{} {}{}", name, n, terrain::kTerrainExtension));
        if (!fs::exists(file, ec)) break;
    }
    if (fs::exists(file, ec)) {  // (999 まで全部ある: 最後の候補を上書きして、前からある地形を消さない。2026-12-04)
        log::Error("地形を作れません: 「{}」という名前の地形が多すぎます (名前を変えるか、使わない地形を消してください)", name);
        return {};
    }
    std::string err;
    if (!platform::WriteFileAtomic(file, NewTerrainBytes(), &err)) {
        log::Error("地形を作れません ({}): {}", PathToUtf8(file), err);
        return {};
    }
    const AssetRef ref = host.AssetOf(file);
    if (ref.Empty()) {
        log::Warn("地形を作りましたが、アセットとして読めません: {}", PathToUtf8(file));
        return {};
    }
    log::Info("地形を作りました: {}", PathToUtf8(file));
    return ref;
}

int MakeTerrainEntity(game_production::Scene& scene, int parent, size_t index) {
    const int id = scene.Create(editor::TrU8("地形"), parent, index);
    if (auto* tr = game_production::AddComponentTo<space3d::Transform>(scene, id)) tr->position = {-256.f, 0.f, -256.f};
    game_production::AddComponentTo<TerrainRenderer>(scene, id);
    return id;
}

namespace {

bool SameSize(const terrain::TerrainSize& a, const terrain::TerrainSize& b) {
    return a.cell == b.cell && a.chunksX == b.chunksX && a.chunksZ == b.chunksZ && a.low == b.low && a.high == b.high;
}

}  // namespace

size_t TerrainStrokeCommand::Bytes() const {
    size_t n = 0;
    for (const ChunkChange& c : changes_) n += c.before.size() + c.after.size();
    return n;
}

void TerrainStrokeCommand::Apply(bool after) {
    StoredTerrain* s = EditTerrain(host_, ref_, Terrains().Now(), true);
    if (!s || !s->editable) {
        log::Warn("地形が読めないので、筆を{}", after ? "やり直せません" : "元に戻せません");
        return;
    }
    if (!SameSize(s->data.size, size_)) {
        log::Warn("地形の大きさか高さの範囲が変わっているので、筆を{}", after ? "やり直せません" : "元に戻せません");
        return;
    }
    for (const ChunkChange& c : changes_) {
        if (c.index < 0 || static_cast<size_t>(c.index) >= s->data.chunks.size()) continue;
        auto chunk = terrain::UnpackChunk(after ? c.after : c.before, size_, c.index % size_.chunksX, c.index / size_.chunksX);
        if (!chunk) {
            log::Warn("地形の区画 {} を戻せません (大きさが合いません)", c.index);
            continue;
        }
        s->data.chunks[static_cast<size_t>(c.index)] = std::move(chunk);  // (新しい版: 描く側が作り直す)
    }
    WriteTerrain(host_, ref_, *s);
}

size_t TerrainContentCommand::Bytes() const {
    size_t n = HeaderText(before_).size() + HeaderText(after_).size();
    const bool same = before_.chunks.size() == after_.chunks.size();
    for (size_t i = 0; i < after_.chunks.size(); ++i) {
        if (!same || after_.chunks[i] != before_.chunks[i]) n += ChunkBytes(*after_.chunks[i]);
    }
    for (size_t i = 0; i < before_.chunks.size(); ++i) {
        if (!same || after_.chunks[i] != before_.chunks[i]) n += ChunkBytes(*before_.chunks[i]);
    }
    return n;
}

bool TerrainContentCommand::IsNoOp() const { return SameTerrain(before_, after_); }

void TerrainContentCommand::Set(const terrain::TerrainData& data) {
    StoredTerrain* s = EditTerrain(host_, ref_, Terrains().Now(), true);
    if (!s || !s->editable) {
        log::Warn("地形が読めないので、「{}」を戻せません", label_);
        return;
    }
    TerrainStore::Replace(*s, data);  // (区画は同じ写し: 版の違う区画だけ書き直す)
    WriteTerrain(host_, ref_, *s);
}

}  // namespace rm::game_x_terrain
