#include "rm_engine/space3d/editor/MeshLodCache.h"

#include "base/Utf.h"
#include "core/asset/ImportSettings.h"
#include "platform/Shell.h"
#include "rm_engine/space3d/editor/MeshSimplify.h"
#include "rm_engine/space3d/runtime/MeshBake.h"
#include "rm_engine/space3d/runtime/MeshFile.h"
#include "rm_engine/space3d/runtime/MeshLod.h"

#include <algorithm>
#include <cmath>
#include <cwctype>
#include <format>

namespace rm::space3d {

LodOptions LodOptionsOf(const asset::ModelImport& imp) {
    LodOptions o;
    o.on = imp.lod;
    o.levels = std::clamp(imp.lodLevels, 1, kMaxLods);
    o.ratio = {imp.lodRatio1, imp.lodRatio2, imp.lodRatio3};
    o.screen = {imp.lodScreen1, imp.lodScreen2, imp.lodScreen3};
    for (float& r : o.ratio) r = std::isfinite(r) ? std::clamp(r, 0.01f, 1.f) : 1.f;
    for (float& s : o.screen) s = std::isfinite(s) ? std::clamp(s, 0.f, 1.f) : 0.f;
    o.cull = std::isfinite(imp.lodCull) ? std::clamp(imp.lodCull, 0.f, 1.f) : 0.f;
    return o;
}

std::filesystem::path LodCacheFile(const std::filesystem::path& cacheDir, const std::filesystem::path& model) {
    std::wstring key = model.lexically_normal().wstring();
    for (wchar_t& c : key) c = static_cast<wchar_t>(std::towlower(c));  // (Windows のパスは大文字と小文字を分けない)
    uint64_t h = 1469598103934665603ull;
    for (const wchar_t c : key) h = (h ^ static_cast<uint64_t>(c)) * 1099511628211ull;
    return cacheDir / Utf8ToWide(std::format("{:016x}.rmlod", h));
}

void AddLods(MeshData& mesh, const std::filesystem::path& model, const std::filesystem::path& cacheDir) {
    asset::ModelImport imp;
    reflect::Load(reflect::TypeOf<asset::ModelImport>(), &imp, asset::ReadImportJson(model));
    const LodOptions o = LodOptionsOf(imp);
    // 段を作らない・自分で作った段がある (リーダーが読んだ): キャッシュは要らない。
    if (!o.on || !mesh.lods.empty() || mesh.indices.size() / 3 < kLodMinTriangles || cacheDir.empty()) {
        MakeLods(mesh, o);
        return;
    }
    const uint64_t key = LodCacheKey(mesh, o);
    const std::filesystem::path file = LodCacheFile(cacheDir, model);
    std::string why;
    if (const auto bytes = platform::ReadFileBytes(file, &why); bytes && ReadLodCache(*bytes, key, mesh)) {
        ApplyLodScreens(mesh, o);
        return;
    }
    MakeLods(mesh, o);
    std::error_code ec;
    std::filesystem::create_directories(cacheDir, ec);
    platform::WriteFileAtomic(file, WriteLodCache(mesh, key), &why);  // (書けない: 次もまた作るだけ)
}

MeshLoader::LoadFn LoadWithLodsFn(std::shared_ptr<const LodCacheFolder> folder) {
    return [folder = std::move(folder)](const std::filesystem::path& file, std::string* error, ReadBudget& budget) {
        return LoadMeshWithLods(file, folder ? folder->Get() : std::filesystem::path(), error, &budget);
    };
}

std::optional<MeshData> LoadMeshWithLods(const std::filesystem::path& file, const std::filesystem::path& cacheDir, std::string* error,
                                         ReadBudget* budget) {
    auto mesh = LoadMeshFile(file, error, budget);
    if (mesh) AddLods(*mesh, file, cacheDir);
    return mesh;
}

}  // namespace rm::space3d
