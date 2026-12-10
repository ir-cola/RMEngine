#pragma once
// タイルマップ - 小さな XML の読み手 (Tiled の .tmx / .tsx を読むため。docs/TILEMAP.md 24 章)。純粋 (std だけ)。
// tests/TestTilemapImport.cpp でテストする。
//
// 読むもの: 要素・属性・中の文字・<?xml ?> と <!-- --> (読み飛ばす)・<![CDATA[ ]]>・文字参照
// (&lt; &gt; &amp; &quot; &apos; &#10; &#x41;)。読まないもの: DTD (<!DOCTYPE> は読み飛ばす)・名前空間
// (接頭辞は名前の一部のまま)。壊れたもの (閉じていない・閉じる名前が違う) は nullopt。

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rm::tilemap::xml {

struct Node {
    std::string name;
    std::vector<std::pair<std::string, std::string>> attributes;  // 書いた順
    std::vector<Node> children;                                    // 要素だけ (書いた順)
    std::string text;                                              // 中の文字 (子の間の文字もつなげる)

    // 属性 (無い: null)。
    const std::string* Attr(std::string_view key) const;
    // 属性を文字 / 数で (無い・数でない: def)。
    std::string Text(std::string_view key, std::string_view def = {}) const;
    int Int(std::string_view key, int def = 0) const;
    double Number(std::string_view key, double def = 0) const;
    // その名前の最初の子 (無い: null)。
    const Node* Child(std::string_view childName) const;
};

// 文書の一番上の要素。壊れている: nullopt (*error に日本語の理由と行)。
std::optional<Node> Parse(std::string_view text, std::string* error = nullptr);

}  // namespace rm::tilemap::xml
