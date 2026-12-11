// 書き出したゲームが受け取るスプライトの画像のテスト (plugins/rm_engine/game_x_2d/runtime/
// BakedImage): そのままのファイルの前にサイズと取り込みの設定を付けたものが、同じに読み戻せる。
// 焼いていない画像はそのまま返す。壊れたヘッダーは断る。新しい版のキーは読み飛ばす。

#include "Test.h"

#include "core/asset/BakedImage.h"
#include "platform/Image.h"

#include <cmath>
#include <cstring>

using namespace rm;
using namespace rm::asset;

RM_TEST(BakedImage_RoundTrip) {
    const std::string png = std::string("\x89PNG\r\n\x1a\n", 8) + std::string("\0\x01\x02 the picture", 16);
    BakedImageInfo info;
    info.width = 4000;
    info.height = 30;
    info.sharp = true;
    info.maxSize = 2048;
    const std::string bytes = WriteBakedImage(info, png);
    std::string err;
    const auto back = ReadBakedImage(bytes, &err);
    CHECK(back.has_value());
    if (!back) return;
    CHECK(back->info.width == 4000 && back->info.height == 30 && back->info.sharp && back->info.maxSize == 2048);
    CHECK(back->picture == png);
}

RM_TEST(BakedImage_NotBakedAndBroken) {
    std::string err;
    // そのままの画像ファイル (以前に書き出したゲーム): それ自身で、何も分からない。
    const std::string png = "\x89PNG\r\n\x1a\n....";
    const auto plain = ReadBakedImage(png, &err);
    CHECK(plain && plain->picture == png && plain->info.width == 0 && !plain->info.sharp && plain->info.maxSize == 0);
    // 壊れている: 途中で切れた、ヘッダーがバイト数より長い、ヘッダーが JSON ではない。
    const std::string bytes = WriteBakedImage({10, 20, false, 64}, "pic");
    CHECK(!ReadBakedImage(std::string_view(bytes).substr(0, 10), &err) && !err.empty());
    std::string longer = bytes;
    const uint32_t big = 1000;
    std::memcpy(longer.data() + 8, &big, 4);
    CHECK(!ReadBakedImage(longer, &err));
    std::string notJson = bytes;
    notJson[12] = 'x';
    CHECK(!ReadBakedImage(notJson, &err));
    // 新しい版のキー: 読み飛ばす。
    const std::string head = R"({"width":5,"height":6,"sharp":true,"maxSize":0,"later":[1,2]})";
    std::string newer("RMIMAGE\0", 8);
    const uint32_t n = static_cast<uint32_t>(head.size());
    newer.append(reinterpret_cast<const char*>(&n), 4);
    newer += head + "pic";
    const auto read = ReadBakedImage(newer, &err);
    CHECK(read && read->info.width == 5 && read->info.height == 6 && read->info.sharp && read->picture == "pic");
}

// 色を掛けた絵 (押したボタンなど) はエフェクトを通る。エフェクトは絵を描く先の DPI で読むので、その分を直す。
// 拡大率 150% (144 DPI) の画面で 96 DPI の絵: 出力では 2/3 の長さ。それで割れば元の大きさで描ける。
RM_TEST(Image_Tinted_EffectScaleUndoesTheScreenDpi) {
    CHECK(std::abs(rm::platform::EffectInputScale(96.f, 144.f) - 2.f / 3.f) < 1e-6f);
    CHECK(std::abs(rm::platform::EffectInputScale(96.f, 120.f) - 0.8f) < 1e-6f);
    CHECK(rm::platform::EffectInputScale(96.f, 96.f) == 1.f);
    CHECK(rm::platform::EffectInputScale(0.f, 144.f) == 1.f);  // (分からないときはそのまま)
    CHECK(rm::platform::EffectInputScale(nullptr, nullptr) == 1.f);
}
