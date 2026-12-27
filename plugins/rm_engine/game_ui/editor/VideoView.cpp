#include "rm_engine/game_ui/editor/VideoView.h"

#include "base/Utf.h"
#include "editor/assets/AssetView.h"
#include "editor/lang/Lang.h"
#include "editor/widgets/Theme.h"
#include "editor/widgets/Transport.h"
#include "editor/widgets/Widgets.h"
#include "rm_engine/game_ui/runtime/UiVideo.h"

#include <algorithm>
#include <format>

namespace rm::game_ui {

namespace {

using editor::Tr;
using editor::TrF;
using ui::Rect;

constexpr size_t kVideoBytes = 1u << 30;

class VideoView final : public editor::AssetViewPart {
public:
    explicit VideoView(const editor::AssetViewRequest& request) : gfx_(request.gfx), volume_(request.volume) {
        bytes_.Start(
            [request](std::stop_token, std::string* error) -> std::shared_ptr<std::string> {
                auto bytes = editor::ReadViewBytes(request, kVideoBytes, nullptr, error);
                return bytes ? std::make_shared<std::string>(std::move(*bytes)) : nullptr;
            },
            request.redraw);
    }
    bool Loading() const override { return bytes_.Busy() || (player_ && !player_->Failed() && !shown_); }
    bool Playing() const override { return play_; }
    void Pause() override {
        play_ = false;
        Tell();
    }

    void Draw(ui::Context& c, const Rect& r) override {
        if (bytes_.DrawInstead(c, r)) return;
        if (!player_ && why_.empty()) {
            player_ = VideoPlayer::Open(*gfx_, *bytes_.Get(), &why_);
            if (!player_ && why_.empty()) why_ = "動画を開けません";
        }
        if (!player_ || player_->Failed()) {
            editor::DrawViewMessage(c, r, why_.empty() ? Tr(L"この動画は流せません (Windows が読めない形式です)。.mp4 (H.264) にすると流せます。")
                                                       : TrF(L"読めません: {}", Utf8ToWide(why_)));
            return;
        }
        Rect area = r;
        const Rect bar = ui::TakeBottom(area, editor::w::kTransportH);
        const double length = player_->Length();
        if (play_ && player_->Ended()) play_ = false;  // (最後まで流れた: ▶ でまた最初から)
        Tell();
        editor::w::DrawCanvasBack(c, area);
        if (ID2D1Bitmap1* frame = player_->Frame(c.P().DC())) {
            shown_ = true;
            const auto size = frame->GetPixelSize();
            const float k = std::min(area.w / static_cast<float>(size.width), area.h / static_cast<float>(size.height));
            const float w = static_cast<float>(size.width) * k, h = static_cast<float>(size.height) * k;
            c.P().Image(frame, {area.x + (area.w - w) * 0.5f, area.y + (area.h - h) * 0.5f, w, h});
            size_ = std::format(L"{} x {}", size.width, size.height);
        }
        // 流れている間は毎フレーム。止まっていても、最初の絵や動かした先の絵が届くまでは描き直す。
        if (play_) {
            c.RequestAnimation();
        } else if (!shown_ || c.Time() < waitUntil_) {
            c.RequestFrameAfter(0.05);
        }
        const auto b = c.ButtonBehavior(c.MakeId("video.picture"), area);
        if (b.hovered && !size_.empty()) editor::w::Tooltip(c, size_);
        const auto res = editor::w::TransportBar(c, "video", bar, {play_, player_->Position(), length, volume_});
        if (res.seek) {
            player_->Seek(*res.seek);
            waitUntil_ = c.Time() + 1.0;
            c.RequestRedraw();
        }
        if (res.toggle || b.clicked) {
            if (!play_ && player_->Ended()) player_->Seek(0);
            play_ = !play_;
            Tell();
            c.RequestRedraw();
        }
    }

private:
    void Tell() {
        if (player_) player_->Set(play_, false, 1.f, volume_ ? *volume_ : 1.f, 0, 0);
    }

    platform::Gfx* gfx_;
    float* volume_;
    editor::ViewLoad<std::string> bytes_;
    std::unique_ptr<VideoPlayer> player_;
    std::string why_;
    std::wstring size_;
    bool play_ = false, shown_ = false;
    double waitUntil_ = 0;
};

std::unique_ptr<editor::AssetViewPart> OpenVideoView(const editor::AssetViewRequest& request) { return std::make_unique<VideoView>(request); }

}  // namespace

void RegisterVideoView(editor::PluginRegistry& registry) {
    // (Windows の Media Foundation が読む入れ物。中の形式によっては流せない: そのときは理由を出す)
    static const editor::AssetViewer kVideo{.kind = asset::Kind::Other, .extensions = ".mp4,.m4v,.mov,.wmv,.avi,.webm,.mkv", .open = &OpenVideoView};
    registry.Contribute(editor::kAssetViewPoint, kVideo);
}

}  // namespace rm::game_ui
