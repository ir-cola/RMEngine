#pragma once
// アセットのプレビュー: 選んだアセットの中身を、その種類に合った形で見せる (PreviewView.h の枠の中)。
//
// 種類ごとの部品 (AssetViewPart) を開く口が kAssetViewPoint。核が持つのは画像・GIF・文章・Markdown・フォント・
// エンジンのファイルの中身の一覧 (AssetViews.h)。3D モデル・マテリアル・音・動画などはプラグインが出す:
//
//   // プラグインの RegisterEditor で:
//   static const editor::AssetViewer kModel{.kind = asset::Kind::Model, .open = &OpenModelView};
//   registry.Contribute(editor::kAssetViewPoint, kModel);
//
// 部品は選んだときに 1 つ作り、ほかの物を選ぶ・隠すと壊す。ファイルを読む・ほどく重い仕事は ViewLoad (別の糸) で
// する。部品はエディターのどの窓に出ているかを知らない (パネルから別の窓へ移っても、同じ部品のまま)。

#include "base/Json.h"
#include "core/asset/AssetIndex.h"
#include "editor/app/Worker.h"
#include "editor/assets/Thumbnails.h"
#include "platform/Gfx.h"
#include "ui/Context.h"

#include <exception>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace rm::editor {

class PluginRegistry;

inline constexpr char kAssetViewPoint[] = "core.asset_view";

// 見せるアセット。コピーしてよい (別の糸へ渡すときも。gfx・registry・thumbnails・volume は UI の糸だけ)。
struct AssetViewRequest {
    std::string guid;
    std::filesystem::path file, root;  // フルパスと、プロジェクトの Assets/
    asset::Kind kind = asset::Kind::Other;
    std::optional<std::string> content;  // エディターが持つ、まだファイルに書いていない中身 (AssetLibrary::Content)
    json::Value import;                  // 取り込みの設定 (.meta の "import"。待っている編集を含む)
    AssetFinder find;                    // ほかのアセットの id → ファイル (どの糸でも)
    platform::Gfx* gfx = nullptr;
    const PluginRegistry* registry = nullptr;
    Thumbnails* thumbnails = nullptr;
    float* volume = nullptr;  // 試し聞きの音量 (0..1。どの部品も同じ 1 つ)
    std::function<void()> redraw;  // どの糸からでも: もう 1 度描く
};

class AssetViewPart {
public:
    virtual ~AssetViewPart() = default;
    virtual void Draw(ui::Context& c, const ui::Rect& r) = 0;
    // 同じアセットのファイル・中身・取り込みの設定が変わった。自分で読み直すなら true (前の絵を見せたまま替えられる)。
    // false: 部品を開き直す。
    virtual bool Refresh(const AssetViewRequest& request) {
        (void)request;
        return false;
    }
    virtual void Pause() {}                       // 見えなくなった: 音と動画を止める
    virtual bool Playing() const { return false; }  // 鳴らしている (見えなくなったかを確かめ続ける)
    virtual bool Loading() const { return false; }  // まだ読んでいる
};

struct AssetViewer {
    asset::Kind kind = asset::Kind::Other;
    // 拡張子で選ぶ (小文字。カンマで: ".mp4,.mov")。null: `kind` で選ぶ。拡張子のものが先。
    const char* extensions = nullptr;
    // UI の糸で。null を返したら、核の見せ方 (AssetViews.h) に任せる。
    std::unique_ptr<AssetViewPart> (*open)(const AssetViewRequest& request) = nullptr;
};

// `request` の中身のバイト列 (エディターが持つもの、無ければファイル)。どの糸でも。`most` より大きければ、*cut を
// true にして先頭だけ (cut が null: 読まずに理由を返す)。
std::optional<std::string> ReadViewBytes(const AssetViewRequest& request, size_t most, bool* cut, std::string* error);
// 真ん中に短い文 (読めない理由・「読んでいます」)。
void DrawViewMessage(ui::Context& c, const ui::Rect& r, std::wstring_view text);

// 別の糸で 1 つ読む。読み直す間は、前に読めたものを持ったまま。
template <class T>
class ViewLoad {
public:
    using Load = std::function<std::shared_ptr<T>(std::stop_token stop, std::string* error)>;
    void Start(Load load, std::function<void()> redraw) {
        busy_ = true;
        worker_.Run([this, load = std::move(load), redraw = std::move(redraw)](std::stop_token stop, const Worker::Post& post) {
            std::string why;
            std::shared_ptr<T> made;
            try {
                made = load(stop, &why);
            } catch (const std::exception& e) {  // (メモリが足りないなど: プレビューだけをあきらめる)
                why = std::string("読んでいる途中で失敗しました: ") + e.what();
            }
            // (この部品が無くなっていたら、post したものは捨てられる: Worker.h)
            post([this, made, why, redraw] {
                value_ = made;
                error_ = why;
                busy_ = false;
                ++count_;
                if (redraw) redraw();
            });
        });
    }
    T* Get() const { return value_.get(); }
    std::shared_ptr<T> Share() const { return value_; }
    const std::string& Error() const { return error_; }
    bool Busy() const { return busy_; }
    uint64_t Count() const { return count_; }  // 読み終えるたびに増える
    // 読めていなければ、その理由 (か「読んでいます」) を描いて true。
    bool DrawInstead(ui::Context& c, const ui::Rect& r) const;

private:
    std::shared_ptr<T> value_;
    std::string error_;
    bool busy_ = false;
    uint64_t count_ = 0;
    Worker worker_;  // 最後に置く: 最初に壊れる
};

namespace detail {
void DrawLoadState(ui::Context& c, const ui::Rect& r, bool busy, const std::string& error);
}
template <class T>
bool ViewLoad<T>::DrawInstead(ui::Context& c, const ui::Rect& r) const {
    if (value_) return false;
    detail::DrawLoadState(c, r, busy_, error_);
    return true;
}

}  // namespace rm::editor
