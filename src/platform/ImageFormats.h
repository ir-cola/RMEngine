#pragma once
// WIC (Windows) が読めない画像の形式を、自前で読む: TGA と PSD / PSB (Photoshop)。
// 標準ライブラリだけの純粋なコード (テスト: tests/TestImageFormats.cpp)。ふつうは platform/Image.h の
// DecodeImage を通して使う (そこが「WIC か、ここか」を選ぶ): テクスチャ・サムネイル・プレビューのどれでも同じに読める。
//
//   TGA  色 (24 / 32 ビット、15 / 16 ビット)・灰色・色の表つき。圧縮なしと RLE。どの向きの並びでも
//   PSD  Photoshop が一緒に保存する「全部のレイヤーを重ねた絵」を読む (レイヤー 1 枚ずつは読まない)。
//        RGB・灰色・色の表・CMYK・2 値、8 / 16 / 32 ビット。圧縮なしと RLE。「互換性を優先」を切って保存した
//        ファイルにはその絵が無い: 読めない理由にそう書く
//
// 返す絵は Rgba (ストレートアルファ)、行は上から。

#include "platform/Pixels.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>

namespace rm::platform {

bool IsPsd(std::span<const uint8_t> bytes);  // 先頭が "8BPS"
// TGA には決まった先頭が無い: ヘッダーの値がどれも TGA としてあり得るか (WIC が読めなかったものにだけ使う)。
bool LooksLikeTga(std::span<const uint8_t> bytes);

// nullopt: *error に理由 (日本語)。
std::optional<Image> DecodeTga(std::span<const uint8_t> bytes, std::string* error);
std::optional<Image> DecodePsd(std::span<const uint8_t> bytes, std::string* error);

// 先頭の部分 (64 バイトあれば足りる) から、ピクセルでの大きさ。どちらの形式でもなければ nullopt。
std::optional<std::pair<uint32_t, uint32_t>> OwnFormatSize(std::span<const uint8_t> head);

}  // namespace rm::platform
