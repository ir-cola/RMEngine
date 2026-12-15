// 絵のファイル .rmillust (plugins/rm_engine/illustration/editor/Picture。docs/PAINT.md 5 章): 保存して読むと同じ絵・
// 知らないキーが残る (憲法 6)・壊れたファイル・合成。PNG の代わりに、ピクセルをそのまま入れる見せかけの形で試す。

#include "Test.h"

#include "rm_engine/illustration/editor/Picture.h"

#include <cstring>
#include <string>

using namespace rm;
using namespace rm::illustration;

namespace {

// "RAW" + 幅 + 高さ + ピクセル (PNG の代わり)。
std::optional<std::string> FakeEncode(const paint::Raster& r) {
    std::string s = "RAW";
    const int wh[2] = {r.Width(), r.Height()};
    s.append(reinterpret_cast<const char*>(wh), sizeof(wh));
    s.append(reinterpret_cast<const char*>(r.Bytes().data()), r.Bytes().size());
    return s;
}

std::optional<paint::Raster> FakeDecode(std::string_view b) {
    if (b.size() < 3 + 2 * sizeof(int) || b.substr(0, 3) != "RAW") return std::nullopt;
    int wh[2];
    std::memcpy(wh, b.data() + 3, sizeof(wh));
    paint::Raster r(wh[0], wh[1]);
    if (b.size() != 3 + sizeof(wh) + r.Bytes().size()) return std::nullopt;
    std::memcpy(r.Bytes().data(), b.data() + 3 + sizeof(wh), r.Bytes().size());
    return r;
}

}  // namespace

RM_TEST(IllustPictureSaveLoadKeepsLayersAndUnknownKeys) {
    Picture pic = NewPicture(8, 4, "paper", "ink");
    CHECK(pic.layers.size() == 2);
    CHECK(pic.layers[0].pixels->At(3, 2) == (paint::Rgba8{255, 255, 255, 255}));  // 用紙は白
    CHECK(pic.Current() == &pic.layers[1]);
    pic.layers[1].pixels->Set(1, 1, {10, 20, 30, 128});
    pic.layers[1].info.opacity = 40;
    pic.layers[1].info.lockAlpha = true;
    pic.layers[0].info.visible = false;
    pic.doc = json::Value::MakeObject();
    pic.doc.Set("futureKey", "kept");
    pic.layers[1].extra = json::Value::MakeObject();
    pic.layers[1].extra.Set("blend", "multiply");  // (後の版のレイヤーのキー)

    std::string err;
    const auto bytes = SavePicture(pic, FakeEncode, &err);
    CHECK(bytes.has_value());
    std::vector<std::string> warnings;
    const auto back = LoadPicture(*bytes, FakeDecode, &err, &warnings);
    CHECK(back.has_value());
    CHECK(warnings.empty());
    CHECK(back->width == 8 && back->height == 4);
    CHECK(back->layers.size() == 2);
    CHECK(back->current == pic.current);
    CHECK(back->layers[1].id == pic.layers[1].id);
    CHECK(back->layers[1].info.name == "ink");
    CHECK(back->layers[1].info.opacity == 40 && back->layers[1].info.lockAlpha);
    CHECK(!back->layers[0].info.visible);
    CHECK(*back->layers[1].pixels == *pic.layers[1].pixels);
    CHECK(back->doc.Get("futureKey").AsString() == "kept");
    CHECK(back->layers[1].extra.Get("blend").AsString() == "multiply");
    // 書き直しても残る
    const auto again = SavePicture(*back, FakeEncode, &err);
    CHECK(again.has_value() && *again == *bytes);
}

RM_TEST(IllustPictureRejectsBadFiles) {
    std::string err;
    CHECK(!LoadPicture("not json", FakeDecode, &err, nullptr));
    CHECK(!LoadPicture(R"({"kind":"other","format":1,"width":4,"height":4,"layers":[{}]})", FakeDecode, &err, nullptr));
    CHECK(!LoadPicture(R"({"kind":"rm_engine.illust","format":99,"width":4,"height":4,"layers":[{}]})", FakeDecode, &err, nullptr));
    CHECK(!LoadPicture(R"({"kind":"rm_engine.illust","format":1,"width":0,"height":4,"layers":[{}]})", FakeDecode, &err, nullptr));
    CHECK(!LoadPicture(R"({"kind":"rm_engine.illust","format":1,"width":4,"height":4,"layers":[]})", FakeDecode, &err, nullptr));
    // 絵が読めないレイヤーは透明にして、知らせる。重なった ID は振り直す
    std::vector<std::string> warnings;
    const auto p = LoadPicture(R"({"kind":"rm_engine.illust","format":1,"width":4,"height":4,"layers":[{"id":3,"png":"!!"},{"id":3}]})", FakeDecode,
                               &err, &warnings);
    CHECK(p.has_value());
    size_t transparent = 0;  // (info が無いレイヤーの知らせも出てよい)
    for (const std::string& wmsg : warnings) transparent += wmsg.find("透明にしました") != std::string::npos;
    CHECK(transparent == 2);
    CHECK(p->layers.size() == 2 && p->layers[0].id != p->layers[1].id);
    CHECK(p->layers[0].pixels->At(0, 0).a == 0);
    CHECK(p->Find(p->current) != nullptr);
}

RM_TEST(IllustPictureCompositeSkipsHiddenAndUsesOpacity) {
    Picture pic = NewPicture(2, 1, "paper", "ink");
    pic.layers[1].pixels->Fill({0, 0, 0, 255});
    pic.layers[1].info.opacity = 50;
    paint::Raster flat = Flatten(pic);
    const paint::Rgba8 half = flat.At(0, 0);
    CHECK(half.a == 255 && half.r >= 126 && half.r <= 129);  // 白の上に半分の黒
    pic.layers[1].info.visible = false;
    CHECK(Flatten(pic).At(1, 0) == (paint::Rgba8{255, 255, 255, 255}));
    pic.layers[0].info.visible = false;
    CHECK(Flatten(pic).At(1, 0).a == 0);
}
