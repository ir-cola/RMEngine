#pragma once
// アセットのプレビューの枠: 名前・置き場所のメニュー・中身 (AssetView.h の部品 1 つ)。
//
// 置き場所はアセットのパネルの右側か、インスペクターの下 (使う人が選ぶ)。どちらも、パネルが小さすぎるときは
// 出さない。「別の窓に出す」と、エディターには付けられない窓 (PreviewWindow.h) に移り、閉じると元の場所に戻る。
// エディターに 1 つ: 中身はいつも 1 か所にだけ出る。置き場所・大きさ・音量は UserSettings/Layout.json の
// "preview" (見え方なので Undo・未保存にはしない)。

#include "base/Json.h"
#include "editor/app/Worker.h"
#include "editor/assets/AssetLibrary.h"
#include "editor/assets/AssetView.h"
#include "editor/widgets/Widgets.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace rm::editor {

enum class PreviewPlace { Assets, Inspector };

class PreviewView {
public:
    // `redraw`: 全部の窓を描き直す。
    PreviewView(AssetLibrary& library, Thumbnails& thumbnails, const PluginRegistry& registry, std::function<void()> redraw);

    // 見せるアセット ("": 何も選んでいない)。
    void SetTarget(const std::string& guid) {
        if (guid == target_) return;
        target_ = guid;
        if (popped_) redraw_();  // (別の窓は、パネルと一緒には描き直されない)
    }

    PreviewPlace Place() const { return place_; }
    bool Shown() const { return shown_; }
    bool Popped() const { return popped_; }
    // その置き場所のパネルの中に出す (隠している・別の窓に出している間は false)。
    bool InPanel(PreviewPlace place) const { return shown_ && !popped_ && place_ == place; }
    void SetShown(bool shown);
    void MoveTo(PreviewPlace place);  // 置き場所を変える (別の窓に出していたら戻す)
    // 別の窓に出す / 元の場所に戻す。窓を作る・壊すのは onPopup (描画の外でする: 持ち主が Defer)。
    void SetPopped(bool popped);
    std::function<void(bool open)> onPopup;

    // アセットのパネルの右から / インスペクターの下から自分の場所を取って描く。小さすぎれば何もしない (場所も取らない)。
    static bool FitsAssets(const ui::Rect& r) { return r.w >= 560.f && r.h >= 140.f; }
    static bool FitsInspector(const ui::Rect& r) { return r.w >= 180.f && r.h >= 300.f; }
    void DrawBeside(ui::Context& c, ui::Rect& area);
    void DrawBelow(ui::Context& c, ui::Rect& area);
    // `r` いっぱいに (別の窓の中)。
    void Draw(ui::Context& c, const ui::Rect& r);

    // エディターのフレームの終わりに: しばらく描かれていなければ、音と動画を止める。
    void Tick(ui::Context& c);
    bool MenuOpen() const { return menu_.open; }

    // 別の窓の位置 (画面のピクセル。w が 0: まだ無い)。
    struct WindowRect {
        int x = 0, y = 0, w = 0, h = 0;
    };
    WindowRect window;

    json::Value SaveState() const;
    void LoadState(const json::Value& v);

    // 確かめる道具用: 中身を読み終えた。
    bool Ready() const { return part_ && !part_->Loading(); }
    bool Playing() const { return part_ && part_->Playing(); }
    const ui::Rect& Drawn() const { return drawn_; }  // 最後に描いた所

private:
    void DrawHeader(ui::Context& c, const ui::Rect& r);
    void Keep(const asset::Entry& e);  // 部品を、今見せるものに合わせる
    AssetViewRequest RequestFor(const asset::Entry& e);

    AssetLibrary& lib_;
    Thumbnails& thumbnails_;
    const PluginRegistry& registry_;
    std::function<void()> redraw_;
    UiWake wake_;

    PreviewPlace place_ = PreviewPlace::Assets;
    bool shown_ = true, popped_ = false;
    ui::Rect drawn_;
    float width_ = 320, height_ = 260, volume_ = 0.8f;
    json::Value saved_;  // 読んだもの (知らないキーを残す)

    std::string target_;
    w::Popup menu_;
    std::vector<w::Action> actions_;

    // 部品と、それが見せているもの。
    std::unique_ptr<AssetViewPart> part_;
    std::string guid_, path_;
    uint64_t generation_ = 0;
    std::filesystem::file_time_type time_{};
    size_t content_ = 0;   // 待っている編集の中身のハッシュ (0: 無い)
    std::string import_;   // 取り込みの設定 (文字にしたもの)
    double checkedAt_ = -1e9, drawnAt_ = -1e9;
    uint64_t assetsVersion_ = ~uint64_t{0};
    std::shared_ptr<const std::unordered_map<std::string, std::filesystem::path>> assets_;
};

}  // namespace rm::editor
