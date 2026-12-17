#pragma once
// 3D 空間 (エディター) - 自動の LOD の段をモデルに足す (docs/LOD.md 2-b)。作った段は <project>/Cache/Meshes/<パスの指紋>.rmlod に
// 残し (MeshBake.h の WriteLodCache: 段 0 の形と設定の鍵つき)、次からはそれを読む。もとのファイルか .meta が変わると鍵が変わり、
// 作り直す。キャッシュはプロジェクトのデータではない (消してもまた作る)。
// シーンビューのモデルの読み込み (MeshLoader の作業スレッド) と、書き出しの焼き (ExportBake) が使う: どちらも同じ段になる。

#include "rm_engine/space3d/runtime/Mesh.h"
#include "rm_engine/space3d/runtime/MeshLoader.h"
#include "rm_engine/space3d/runtime/MeshLod.h"

#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>

namespace rm::asset {
struct ModelImport;  // (core/asset/ImportSettings.h)
}

namespace rm::space3d {

// 取り込みの設定 (.meta の ModelImport の lod*) を LodOptions に (幅の外の値はそろえる)。純粋。
LodOptions LodOptionsOf(const asset::ModelImport& imp);

// モデルのファイル `model` のキャッシュのファイル (`cacheDir` = <project>/Cache/Meshes)。純粋。
std::filesystem::path LodCacheFile(const std::filesystem::path& cacheDir, const std::filesystem::path& model);

// `model` の .meta の設定で `mesh` に段を足す (MeshSimplify.h の MakeLods)。`cacheDir` 空: キャッシュを使わない。
// キャッシュが読めない・書けないときも段は作る (書けないのは黙って諦める)。
void AddLods(MeshData& mesh, const std::filesystem::path& model, const std::filesystem::path& cacheDir);

// LoadMeshFile と同じに読み、段を足したもの。
std::optional<MeshData> LoadMeshWithLods(const std::filesystem::path& file, const std::filesystem::path& cacheDir, std::string* error,
                                         ReadBudget* budget = nullptr);

// キャッシュの場所 (プロジェクトを開いてから決まる)。どのスレッドからでもよい。
class LodCacheFolder {
public:
    void Set(const std::filesystem::path& folder) {
        std::lock_guard lock(mu_);
        folder_ = folder;
    }
    std::filesystem::path Get() const {
        std::lock_guard lock(mu_);
        return folder_;
    }

private:
    mutable std::mutex mu_;
    std::filesystem::path folder_;
};
// MeshLoader の読み方: LoadMeshWithLods (キャッシュは `folder` の今の場所)。
MeshLoader::LoadFn LoadWithLodsFn(std::shared_ptr<const LodCacheFolder> folder);

}  // namespace rm::space3d
