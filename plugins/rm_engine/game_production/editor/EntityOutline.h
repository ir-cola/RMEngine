#pragma once
// アセットのプレビュー (editor/assets/AssetView.h) のシーンと Prefab: 中にあるエンティティを、階層のとおりに段を付けて
// 並べ、それぞれに付いている部品の名前を書く。

#include "base/Json.h"
#include "editor/assets/AssetViewText.h"
#include "editor/plugin/Software.h"

#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace rm::game_production {

void RegisterEntityOutline(editor::PluginRegistry& registry);  // (EntityAssetView.cpp)

// 純粋 (テスト: tests/TestAssetView.cpp)。`sceneOrPrefab`: ファイルの中身。labelOf: 部品の型の名前 → 表示の名前。
// assetName: アセットの id → 名前 (置いた Prefab の名前がファイルに無いとき)。
std::vector<editor::OutlineRow> EntityOutline(const json::Value& sceneOrPrefab, const std::function<std::wstring(std::string_view type)>& labelOf,
                                              const std::function<std::wstring(std::string_view guid)>& assetName, size_t most = 2000);

}  // namespace rm::game_production
