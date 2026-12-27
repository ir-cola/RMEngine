#include "editor/shell/PreviewBench.h"

#include "base/Log.h"
#include "base/Utf.h"
#include "platform/Shell.h"
#include "platform/Win.h"

#include <algorithm>
#include <cstdlib>
#include <format>

namespace rm::editor {

std::unique_ptr<PreviewBench> PreviewBench::FromEnvironment() {
    wchar_t* v = nullptr;
    size_t len = 0;
    std::unique_ptr<PreviewBench> made;
    if (_wdupenv_s(&v, &len, L"RM_BENCH_PREVIEW") == 0 && v && *v) {
        made = std::make_unique<PreviewBench>();
        made->out_ = v;
    }
    free(v);
    return made;
}

void PreviewBench::Tick(ui::Context& c, AssetLibrary& library, PreviewView& preview, const Hooks& hooks) {
    if (step_ == 100) return;  // (終わった: もう描かない。描き続けると、終わる知らせ (WM_QUIT) がいつまでも届かない)
    c.RequestAnimation();
    const double now = platform::NowSeconds();
    const auto next = [&](int step) {
        step_ = step;
        since_ = now;
        frames_ = 0;
    };
    ++frames_;
    const double waited = now - since_;
    const auto name = [&](std::string_view more) { return out_ / PathFromUtf8(std::format("{:02}{}.png", at_ + 1, more)); };
    switch (step_) {
        case 0:  // 開いた直後: 落ち着くまで待って、ファイルを並べる
            if (since_ == 0) since_ = now;
            if (now - since_ < 3) return;
            for (const asset::Entry& e : library.Index().Entries()) {
                if (!e.folder) files_.push_back({e.guid, e.path});
            }
            std::sort(files_.begin(), files_.end(), [](const File& a, const File& b) { return a.path < b.path; });
            log::Info("プレビューの検査: {} 個", files_.size());
            next(files_.empty() ? 9 : 1);
            return;
        case 1:
            hooks.select(files_[at_].guid);
            next(2);
            return;
        case 2: {
            const bool late = waited > 20;
            if (frames_ < 5 || (!preview.Ready() && !late)) return;
            log::Info("プレビューの検査: {:02} {} {:.0f} ms{}", at_ + 1, files_[at_].path, waited * 1000, late ? " 読み終わらない" : "");
            hooks.shoot(name(""), false);
            next(3);
            return;
        }
        case 3: {
            if (frames_ < 3) return;
            const asset::Kind kind = asset::KindOf(files_[at_].path, false);
            const bool video = files_[at_].path.ends_with(".mp4") || files_[at_].path.ends_with(".wmv");
            if (kind != asset::Kind::Audio && !video) return next(6);
            hooks.click(preview.Drawn().x + 19, preview.Drawn().Bottom() - 15);  // ▶
            next(4);
            return;
        }
        case 4:
            if (waited < 1.2) return;
            log::Info("プレビューの検査: {:02} 流している: {}", at_ + 1, preview.Playing() ? "はい" : "いいえ");
            hooks.shoot(name("_play"), false);
            next(5);
            return;
        case 5:
            if (frames_ < 3) return;
            next(6);
            return;
        case 6:
            if (++at_ < files_.size()) return next(1);
            preview.MoveTo(PreviewPlace::Inspector);  // (選んでいるのは最後のファイルのまま)
            next(7);
            return;
        case 7:
            if (frames_ < 10 || (!preview.Ready() && waited < 10)) return;
            if (frames_ < 1000) {
                hooks.shoot(out_ / L"place_inspector.png", false);
                next(8);
            }
            return;
        case 8:
            if (frames_ == 3) preview.SetPopped(true);
            if (frames_ < 20) return;
            if (frames_ == 20) hooks.shoot(out_ / L"window.png", true);
            if (frames_ == 25) hooks.shoot(out_ / L"window_editor.png", false);
            if (frames_ < 30) return;
            next(9);
            return;
        default:
            log::Info("プレビューの検査: 終わり");
            PostQuitMessage(0);
            step_ = 100;
            return;
    }
}

}  // namespace rm::editor
