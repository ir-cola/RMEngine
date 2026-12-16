#pragma once
// 3D 空間: VRM のモデルの利用条件を、アセットのインスペクターに見せる (読むだけのブロック。docs/TOON.md 7-b)。
// モデルを選んだときに 1 回だけファイルの頭 (GLB の JSON のチャンクまで) を読む。VRM でなければ何も出さない。

#include "editor/assets/AssetInspect.h"

namespace rm::space3d {

std::function<std::vector<editor::InspectBlock>()> OpenVrmLicense(const editor::AssetImportAccess& access);

}  // namespace rm::space3d
