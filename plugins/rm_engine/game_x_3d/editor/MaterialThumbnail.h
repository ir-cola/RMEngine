#pragma once
// ゲーム制作 x 3D - マテリアルを塗った球のもと: サムネイル (MaterialEditor.cpp) とプレビュー (MaterialView.h) が同じ物を使う。

#include "editor/assets/Thumbnails.h"
#include "rm_engine/game_x_3d/runtime/Material.h"
#include "rm_engine/space3d/editor/Thumbnail.h"
#include "rm_engine/space3d/runtime/Renderer3D.h"

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rm::game_x_3d {

// 別の糸が作るもの: マテリアルと、その各スロットの絵 (読めたもの)。シェーダーがあれば、その
// 中身と絵の欄の絵 (アセットの id ごと)。
struct PreparedMaterial {
    Material material;
    std::array<std::optional<space3d::ThumbnailPicture>, space3d::kPictureSlots> pictures;
    std::optional<std::string> shaderCode;
    std::string shaderName;
    std::vector<std::pair<std::string, space3d::ThumbnailPicture>> shaderPictures;
};

// どの糸でも: .rmmat の中身 `bytes` から。絵は `size` の絵に足りる細かさで読む。null: *error に理由。
std::shared_ptr<PreparedMaterial> PrepareMaterial(std::string_view bytes, const editor::AssetFinder& find, uint32_t size, std::string* error);
// UI の糸: それを描く材質 (絵を `renderer` の GPU に上げる)。シーンビューとゲームと同じ道 (MaterialLook・MaterialShaders)。
space3d::DrawMaterial LookOf(space3d::Renderer& renderer, const PreparedMaterial& prepared);

}  // namespace rm::game_x_3d
