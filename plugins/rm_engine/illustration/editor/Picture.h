#pragma once
// 1 枚の絵 (レイヤーの並び) と、そのファイル .rmillust の読み書き。設計: docs/PAINT.md 4・5 章。
// PNG の変換 (WIC) は呼ぶ側が渡す (ここは Windows を知らない) - tests/TestPaint.cpp でテストする。
//
//   { "kind": "rm_engine.illust", "format": 1, "width": 1920, "height": 1080, "dpi": 350, "current": 2,
//     "layers": [ { "id": 1, "info": { LayerInfo }, "png": "<Base64 の PNG>" }, ... ] }   (layers は下から上)
//
// 知らないキー (ファイルの一番上・レイヤーごと・LayerInfo の中) は書き戻す (憲法 6)。

#include "base/Json.h"
#include "core/UndoHistory.h"
#include "core/paint/Halftone.h"
#include "core/paint/Raster.h"
#include "core/reflect/Data.h"
#include "rm_engine/illustration/editor/PaintSettings.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rm::illustration {

inline constexpr char kIllustExtension[] = ".rmillust";
inline constexpr char kIllustKind[] = "rm_engine.illust";
inline constexpr int64_t kIllustFormat = 1;
// 絵の解像度 (dpi) の既定と範囲。トーンの線数 (lpi) をピクセルにするときに使う (無いファイルは既定)。
inline constexpr int kDefaultDpi = 350;
inline constexpr int kMinDpi = 30, kMaxDpi = 2400;

struct Layer {
    uint64_t id = 0;  // 階層の木の項目の ID (並べ替えても変わらない)
    LayerInfo info;
    reflect::Unknowns infoUnknowns;  // "info" の知らないキー
    json::Value extra;               // レイヤーの知らないキー (オブジェクト)
    // ピクセル。レイヤーの足す・消す・並べ替えの Undo は並びを写して持つ (ピクセルは共有: 描いた所はタイルで戻す)。
    std::shared_ptr<paint::Raster> pixels;
};

struct Picture {
    int width = 0, height = 0;
    int dpi = kDefaultDpi;      // 絵の解像度 (トーンの線数に使う。編集のメニュー「絵の解像度…」)
    std::vector<Layer> layers;  // 下から上
    uint64_t current = 0;       // 描くレイヤー
    uint64_t nextId = 1;
    json::Value doc;  // 読んだままのファイル (知らないキーを書き戻す。"layers" などは書くときに作り直す)

    int IndexOf(uint64_t id) const;  // 無ければ -1
    Layer* Find(uint64_t id);
    const Layer* Find(uint64_t id) const;
    Layer* Current() { return Find(current); }
    uint64_t NewId() { return nextId++; }
};

using EncodePng = std::function<std::optional<std::string>(const paint::Raster& raster)>;
using DecodePng = std::function<std::optional<paint::Raster>(std::string_view bytes)>;

// 新しい絵: 白い用紙のレイヤー (名前 `paperName`) と、その上の透明なレイヤー (`layerName`。描くレイヤー)。
Picture NewPicture(int width, int height, std::string paperName, std::string layerName);
// 1 枚の絵 (PNG を読んだもの) から: その絵を 1 枚のレイヤーにする。
Picture PictureFromRaster(paint::Raster raster, std::string layerName);

std::optional<std::string> SavePicture(const Picture& pic, const EncodePng& encode, std::string* error);
std::optional<Picture> LoadPicture(std::string_view bytes, const DecodePng& decode, std::string* error, std::vector<std::string>* warnings);

// Undo の 1 件: する / 戻すの 2 つの関数と、持っているメモリの量。
class FnCommand final : public ICommand {
public:
    FnCommand(std::string label, std::function<void()> redo, std::function<void()> undo, size_t bytes)
        : label_(std::move(label)), redo_(std::move(redo)), undo_(std::move(undo)), bytes_(bytes) {}
    void Do() override { redo_(); }
    void Undo() override { undo_(); }
    std::string Label() const override { return label_; }
    size_t Bytes() const override { return bytes_; }

private:
    std::string label_;
    std::function<void()> redo_, undo_;
    size_t bytes_ = 0;
};

// 描いた結果 (触ったタイルの前と後。もう絵に入っている) の Undo の 1 件。find: そのときのレイヤー (消されていれば
// nullptr: 何もしない)。applied: 当てたあと、変わった所 (絵の合成し直し・未保存の印)。
std::unique_ptr<ICommand> MakePixelsCommand(std::string label, std::function<Layer*()> find, paint::TileEdit edit,
                                            std::function<void(paint::IRect)> applied);

// 見えているレイヤーを重ねた絵の `r` の所を `out` (絵と同じ大きさ) に書く (ほかの所はそのまま)。
// over: 1 枚のレイヤーの絵を、別の絵に差し替えて合成する (確定する前のグラデーションの見本。null: 差し替えない)。
struct LayerOverride {
    uint64_t layer = 0;
    const paint::Raster* pixels = nullptr;
};
void Composite(const Picture& pic, paint::Raster& out, paint::IRect r, const LayerOverride* over = nullptr);
// レイヤーのトーンの網点の作り方 (トーンでない: nullopt)。dpi: 絵の解像度 (線数をピクセルにする)。
std::optional<paint::ToneStyle> ToneStyleOf(const LayerInfo& info, int dpi);
// レイヤーの見た目 (トーンなら網点にした絵・ほかは絵そのものの写し。不透明度は掛けない)。
paint::Raster LayerLook(const Layer& layer, int dpi);
// 見えているレイヤーを全部重ねた 1 枚 (PNG の書き出し・塗りつぶしの「見えている全部」)。
paint::Raster Flatten(const Picture& pic);

}  // namespace rm::illustration
