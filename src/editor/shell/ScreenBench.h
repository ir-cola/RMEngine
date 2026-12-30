#pragma once
// 確かめる道具 (tools/shoot_editor.ps1。環境変数 RM_BENCH_SCREEN=<手順のファイル>): 見えない窓のエディターに、手順の
// とおりにマウスとキーを送り、画面を PNG に残して、終わったら自分で閉じる。手順は 1 行に 1 つ:
//   wait 1.5 / click x y / right x y / move x y / drag x y x2 y2 / key C / shoot <PNG のパス>
//   tool (この後は、最後に開いたソフトの窓 (ゲームの設定) に) / main (エディターの窓に戻す)   (# の行は読まない。x y は DIP)

#include "ui/Context.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace rm::editor {

class ScreenBench {
public:
    struct Hooks {
        std::function<void(const std::filesystem::path& png)> shoot;     // 次のフレームを残す
        std::function<void(unsigned message, float x, float y)> mouse;  // WM_* (DIP)
        std::function<void(char key)> key;
    };
    // 環境変数が無ければ null (ふだん)。
    static std::unique_ptr<ScreenBench> FromEnvironment();
    void Tick(ui::Context& c, const Hooks& hooks);
    bool ToTool() const { return tool_; }

private:
    std::vector<std::string> lines_;
    size_t at_ = 0;
    int sub_ = 0;  // その行の何番目のフレームか
    double until_ = 0;
    bool done_ = false;
    bool tool_ = false;
};

}  // namespace rm::editor
