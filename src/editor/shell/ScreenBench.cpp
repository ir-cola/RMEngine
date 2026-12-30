#include "editor/shell/ScreenBench.h"

#include "base/Log.h"
#include "base/Utf.h"
#include "platform/Shell.h"
#include "platform/Win.h"

#include <cstdlib>
#include <fstream>
#include <sstream>

namespace rm::editor {

std::unique_ptr<ScreenBench> ScreenBench::FromEnvironment() {
    wchar_t* v = nullptr;
    size_t len = 0;
    std::unique_ptr<ScreenBench> made;
    if (_wdupenv_s(&v, &len, L"RM_BENCH_SCREEN") == 0 && v && *v) {
        made = std::make_unique<ScreenBench>();
        std::ifstream file(std::filesystem::path(v), std::ios::binary);
        for (std::string line; std::getline(file, line);) {
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
            if (!line.empty() && line[0] != '#') made->lines_.push_back(line);
        }
    }
    free(v);
    return made;
}

void ScreenBench::Tick(ui::Context& c, const Hooks& hooks) {
    if (done_) return;  // (終わった: もう描かない。描き続けると、終わる知らせ (WM_QUIT) がいつまでも届かない)
    c.RequestAnimation();
    const double now = platform::NowSeconds();
    if (now < until_) return;
    if (at_ >= lines_.size()) {
        log::Info("画面の検査: 終わり");
        done_ = true;
        PostQuitMessage(0);
        return;
    }
    std::istringstream in(lines_[at_]);
    std::string word;
    in >> word;
    const auto next = [&](double wait) {
        ++at_;
        sub_ = 0;
        until_ = now + wait;
    };
    if (word == "wait") {
        double seconds = 0;
        in >> seconds;
        next(seconds);
    } else if (word == "click" || word == "right" || word == "move" || word == "drag") {
        float x = 0, y = 0, x2 = 0, y2 = 0;
        in >> x >> y >> x2 >> y2;
        // 動かす・押す・離す を別のフレームに (人の操作と同じ順で届くように)。引くときは途中を 10 に分ける。
        const int steps = word == "drag" ? 10 : 0;
        const bool right = word == "right";
        if (sub_ == 0) {
            hooks.mouse(WM_MOUSEMOVE, x, y);
        } else if (word == "move") {
            return next(0.8);
        } else if (sub_ == 2) {
            hooks.mouse(right ? WM_RBUTTONDOWN : WM_LBUTTONDOWN, x, y);
        } else if (sub_ > 2 && sub_ <= 2 + steps) {
            const float t = static_cast<float>(sub_ - 2) / static_cast<float>(steps);
            hooks.mouse(WM_MOUSEMOVE, x + (x2 - x) * t, y + (y2 - y) * t);
        } else if (sub_ == 4 + steps) {
            hooks.mouse(right ? WM_RBUTTONUP : WM_LBUTTONUP, steps ? x2 : x, steps ? y2 : y);
            return next(0.3);
        }
        ++sub_;
    } else if (word == "key") {
        std::string key;
        in >> key;
        if (!key.empty()) hooks.key(key[0]);
        next(0.3);
    } else if (word == "tool" || word == "main") {
        tool_ = word == "tool";
        next(0);
    } else if (word == "shoot") {
        std::string path;
        std::getline(in >> std::ws, path);
        hooks.shoot(PathFromUtf8(path));
        next(0.2);
    } else {
        log::Warn("画面の検査: 知らない手順: {}", lines_[at_]);
        next(0);
    }
}

}  // namespace rm::editor
