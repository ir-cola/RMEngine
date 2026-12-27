#pragma once
// アセットのプレビュー (AssetView.h) が文字を出すための計算 (GPU も画面も使わない。テスト: tests/TestAssetView.cpp)。
//
//   DecodeTextFile  文字のファイルのバイト列 → 文字。UTF-8・UTF-16 (BOM つき)・それ以外は Shift-JIS とみなす
//   WrapText        長い文字を、等幅の文字のマス目で折り返した行に分ける (見える行だけを描けるように、先に全部の行の
//                   始まりを出しておく)。全角は 2 マス、タブは 4 マスごと
//   OutlineOf       JSON の中身を「名前: 値」の段の付いた一覧に。型の表 (reflect) があれば、名前と選択肢を日本語の
//                   表示の名前で出す (インスペクターと同じ名前。憲法 1)

#include "base/Json.h"
#include "core/reflect/Reflect.h"

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace rm::editor {

// 文字のファイルではなさそう (絵や音などのバイト列)。
bool LooksBinary(std::string_view bytes);
std::wstring DecodeTextFile(std::string_view bytes);

struct TextLine {
    uint32_t start = 0, length = 0;
    uint32_t number = 0;  // ファイルの中の行の番号 (1 から)。0: 前の行の続き (折り返した)
};
// `cells`: 1 行に入るマスの数 (少なくとも 8 にする)。改行は \r\n・\n・\r のどれでも。
std::vector<TextLine> WrapText(std::wstring_view text, int cells);

struct OutlineRow {
    int depth = 0;
    std::wstring name, value;
    bool heading = false;  // 中に続きがある (値は「3 個」など)
};
struct OutlineOptions {
    const reflect::TypeDesc* type = nullptr;  // null: キーの名前をそのまま
    // アセットの id → 名前 (無ければ空: id をそのまま出す)。null: そのまま。
    std::function<std::wstring(std::string_view guid)> nameOf;
    size_t most = 2000;  // 行の数の上限 (超えたら truncated)
};
std::vector<OutlineRow> OutlineOf(const json::Value& value, const OutlineOptions& options, bool* truncated = nullptr);
// 1 つの値の短い文字 (配列とオブジェクトは「3 個」。短い数の並びは「1, 2, 3」)。
std::wstring ShortValue(const json::Value& v);

}  // namespace rm::editor
