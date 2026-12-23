#pragma once
// 3D 空間 (エディター) - アセットのパネルとインスペクターが 3D モデルについて見せる 1 行 (editor::AssetPreview::describe):
// 三角形の数と、自動の LOD の段ごとの数 ("三角形 12000  ·  LOD 6000 / 3000 / 1440")。docs/LOD.md 2-c。
// 専用のスレッドで読む (モデルと .meta の更新時刻ごとに 1 回)。段はシーンビューと同じに作る (同じキャッシュ: MeshLodCache.h)。

#include <filesystem>
#include <functional>
#include <string>

namespace rm::space3d {

// 分かっていればその 1 行。まだなら「調べています」を返して読み始め、できたら `known` を (そのスレッドで) 呼ぶ。
std::wstring DescribeModel(const std::filesystem::path& file, const std::function<void()>& known);
// モデルのファイルのプロジェクトの <project>/Cache/Meshes (Assets の外にあるファイル: 空)。純粋。
std::filesystem::path ModelLodCacheDir(const std::filesystem::path& model);

}  // namespace rm::space3d
