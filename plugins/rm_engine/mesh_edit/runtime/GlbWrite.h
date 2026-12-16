#pragma once
// 形の加工 - 形 (MeshData) を .glb (glTF 2.0 のバイナリ) に書く。エディターの試し斬りがかけらをアセットに残すのに使う
// (設計 docs/SLICE.md 4-b)。純粋: tests/TestMeshEdit.cpp で、読み直して同じ形に戻ることを確かめる。
//
// glTF は Y が上の右手系。このエンジンの読み方の既定 (取り込みの設定「自動」) は左右を反転して読むので、書くときにも
// 左右を反転し、三角形の向きを戻す: 既定の設定で読むと、書いた形とそのまま同じになる。
// 書くもの: 位置・法線・UV・三角形 (パーツごとに 1 つのプリミティブ)・マテリアル (色・金属・粗さ・光る色・アルファ・絵)。
// 骨・クリップ・ブレンドシェイプは書かない (斬った形には無い)。

#include "rm_engine/space3d/runtime/Mesh.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace rm::mesh_edit {

// 絵のバイト列 (モデルの中に無く、隣のファイルの絵: 呼ぶ側が読む)。読めない: nullopt (その絵は使わない)。
using ImageBytes = std::function<std::optional<std::vector<uint8_t>>(const space3d::MeshImage& image)>;

// `mesh` の .glb のバイト列。`images` (null 可): バイト列の無い絵を読む。PNG と JPEG だけを入れる (ほかは捨てる)。
std::string WriteGlb(const space3d::MeshData& mesh, const ImageBytes& images = {});

}  // namespace rm::mesh_edit
