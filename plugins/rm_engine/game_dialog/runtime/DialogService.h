#pragma once
// 会話の Play の間のサービス (docs/LANGUAGE_DIALOG.md 6 章): 会話の窓 (DialogBox) に名前・文・顔・選択肢を入れ、文字送り・早送り・
// ログ・イベントを行う。ゲーム UI のサービスの後に動く (選択肢のボタンが押されたかをそこから読む)。

#include "base/Ref.h"
#include "rm_engine/game_dialog/runtime/Dialog.h"
#include "rm_engine/game_production/runtime/PlayServices.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace rm::game_dialog {

inline constexpr char kDialogServiceName[] = "rm_engine.game_dialog";
inline constexpr char kDialogEndEvent[] = "DialogEnd";  // 会話が終わった (e.text = 会話のファイルの名前、e.entity = 相手)
inline constexpr float kSkipStep = 0.1f;               // 早送りの間、出し終えた文を進める間隔 (秒)

class DialogService final : public game_production::PlayService {
public:
    explicit DialogService(const game_production::PlayHost& host) : host_(host) {}
    void Frame(const game_production::PlayFrame& f) override;
    void SceneSwitched(std::span<const int> kept) override;

    // 会話のファイル `ref` を始める。`partner`: 相手 (イベントの e.entity)。`canvas`: 会話の窓 (0: シーンの最初の会話の窓)。
    // 前の会話は終わる (DialogEnd は送らない)。読めない・窓が無い: false (`why` に理由)。
    bool Start(game_production::ScriptWorld& world, const AssetRef& ref, int partner, int canvas, std::string* why = nullptr);
    // 会話を終える (DialogEnd を送る)。
    void Stop(game_production::ScriptWorld& world);
    bool Running() const { return running_; }
    // 決定を押したのと同じ (文字送りの途中なら全部出す・出し終えていれば次へ)。
    void Next() { nextAsked_ = true; }
    int LastChoice() const { return lastChoice_; }
    // 今出ている選択肢 `option` (ファイルの中の番号) を選ぶ (選択肢のボタンを押したのと同じ)。選ぶ所でない・出ていない: false。
    bool Choose(game_production::ScriptWorld& world, int option);
    // 今止まっている行 (テスト・デバッグ。-1: 会話していない)。
    int Line() const { return running_ ? stop_.line : -1; }
    bool Typing() const { return running_ && stop_.kind == DialogStopKind::Say && shown_ < total_; }
    // 出した行の数 (この Play で。新しい行を出すたびに 1 増える) と、一番新しい行の文・話す人・その会話の窓の「字幕でも出す」
    // (プラグイン「アクセシビリティ」のつなぎが読んで字幕に出す)。
    uint64_t Said() const { return said_; }
    const std::string& SaidText() const { return full_; }
    const std::string& SaidName() const { return saidName_; }
    bool SaidAsSubtitle() const { return saidSubtitle_; }

private:
    void Advance(game_production::ScriptWorld& world, int from);
    void ShowSay(game_production::ScriptWorld& world);
    void ShowChoice(game_production::ScriptWorld& world);
    void Finish(game_production::ScriptWorld& world, bool tell);
    void SetVisible(game_production::Scene& scene);
    void Warn(const std::string& text) const;

    const game_production::PlayHost& host_;
    bool running_ = false;
    Dialog dialog_;
    std::string name_;  // 会話のファイルの名前 (拡張子なし)
    int partner_ = 0;
    int canvas_ = 0;
    DialogStop stop_;
    std::string full_;   // 今の文
    int total_ = 0;      // その文字の数
    float shown_ = 0;    // 出した文字の数 (文字送り)
    float skipTimer_ = 0;
    bool nextAsked_ = false;
    bool startedNow_ = false;  // このフレームに始めた (始めたクリックで進めない)
    int lastChoice_ = -1;
    std::vector<int> buttonOption_;  // 選択肢のボタンごとの選択肢の番号 (-1: 出していない)
    std::string log_;
    uint64_t said_ = 0;
    std::string saidName_;
    bool saidSubtitle_ = false;
};

std::unique_ptr<game_production::PlayService> CreateDialogService(const game_production::PlayHost& host);

}  // namespace rm::game_dialog
