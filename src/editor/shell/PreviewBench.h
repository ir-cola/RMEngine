#pragma once
// 確かめる道具 (tools/check_preview.ps1。環境変数 RM_BENCH_PREVIEW=<出す先のフォルダー>): 見えない窓のエディターで、
// Assets のファイルを 1 つずつ選び、プレビューが読み終えた画面を PNG に残して、終わったら自分で閉じる。
// 音と動画は ▶ も押して、少し流してからもう 1 枚。最後にインスペクターの下・別の窓も撮る。

#include "editor/assets/PreviewView.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace rm::editor {

class PreviewBench {
public:
    struct Hooks {
        std::function<void(const std::string& guid)> select;             // アセットのパネルで選ぶ
        std::function<void(const std::filesystem::path& png, bool window)> shoot;  // 次のフレームを残す (window: 別の窓の方)
        std::function<void(float x, float y)> click;                     // エディターの窓のその場所 (DIP) を押す
    };
    // 環境変数が無ければ null (ふだん)。
    static std::unique_ptr<PreviewBench> FromEnvironment();
    void Tick(ui::Context& c, AssetLibrary& library, PreviewView& preview, const Hooks& hooks);

private:
    struct File {
        std::string guid, path;
    };
    std::filesystem::path out_;
    std::vector<File> files_;
    size_t at_ = 0;
    int step_ = 0, frames_ = 0;
    double since_ = 0;
};

}  // namespace rm::editor
