#pragma once
// アセットのプレビューのうち、核が見せるもの (口は AssetView.h)。プラグインが自分の部品を作るときの材料にもなる
// (絵のソフトの .rmillust: 重ねた絵を MakePictureView に渡す)。

#include "editor/assets/AssetView.h"
#include "editor/assets/AssetViewText.h"
#include "editor/assets/Gif.h"

#include <vector>

namespace rm::editor {

// 見せる絵: 1 枚か、動く絵 (GIF)。
struct ViewPicture {
    std::vector<GifFrame> frames;  // PremultipliedBgra
    uint32_t fullWidth = 0, fullHeight = 0;  // もとの大きさ (大きい絵は縮めて持つ)
    std::wstring note;                       // 大きさの後ろに出す (「レイヤー 5 枚」など)
};
using LoadPicture = std::function<std::shared_ptr<ViewPicture>(const AssetViewRequest& request, std::string* error)>;  // 別の糸で
std::unique_ptr<AssetViewPart> MakePictureView(const AssetViewRequest& request, LoadPicture load);

// 段の付いた一覧 (名前と値)。
using LoadOutline = std::function<std::shared_ptr<std::vector<OutlineRow>>(const AssetViewRequest& request, std::string* error)>;  // 別の糸で
std::unique_ptr<AssetViewPart> MakeOutlineView(const AssetViewRequest& request, LoadOutline load);

// JSON のファイルの中身を、型 `type` の名前と選択肢で並べる (null: キーの名前のまま)。
std::unique_ptr<AssetViewPart> MakeJsonView(const AssetViewRequest& request, const reflect::TypeDesc* type);

// 決まった文だけ (読めない形式: どうすればよいか)。
std::unique_ptr<AssetViewPart> MakeMessageView(std::wstring text);

// `request` を見せる部品 (プラグインのもの、無ければ核のもの)。いつも何かを返す。
std::unique_ptr<AssetViewPart> OpenAssetView(const AssetViewRequest& request);

}  // namespace rm::editor
