#pragma once
// リプレイ (2026-12-11。設計: docs/NEXT_DESIGN.md 13-4、決まり: docs/REPLAY.md): エディターの Play の入力を記録し、同じシーンから
// 同じ入力を入れて、同じ動きをもう一度動かす (不具合の再現・自動テスト)。ここは純粋 (ファイルも窓も知らない): ホスト
// (エディターの GameSoftware) が 1 フレームごとに呼ぶ。
//
// 同じ動きになる理由 (2026-12-11 にコードで確かめた):
//   - 物理 (Jolt) は JPH_CROSS_PLATFORM_DETERMINISTIC。同じ順に同じ呼び出しなら同じ結果 (スレッドの数によらない)
//   - 固定の刻みが 1 フレームに何回進むかは「そのフレームの実際の秒数」で決まる (SystemRunner::Advance のたまった時間)
//     → 入力だけでなく、フレームごとの秒数も記録する
//   - スクリプトの時間 (rm::Time・実時間の待ち・切り替えの演出) は全部フレームの秒数から来る → 記録した秒数で同じになる
//   - rm::Random はエンジンが持つ 1 本の流れ (Random.h)。その種を記録する
//   - シーンの裏読み (rm::Game::LoadScene / AddScene) が読み終わるフレームは裏のスレッドの速さ次第 → 「読み終わったと見えた
//     フレーム」を記録し、再生ではそのフレームまで見せない (早く読めても)。そのフレームで読み終わっていなければ、ゲームを
//     進めずに待つ (ReplayLoads)
// 崩れる所: スクリプトが本当の時計・rm::Random 以外の乱数・PC ごとに違うファイル (セーブ) を使う、Play 中にインスペクターで
// 値を変える、Play 中にスクリプトを入れ替える。→ 1 秒ごとに全部の物の位置と有効のハッシュを記録の中に入れ、再生で比べて、
// ずれたらそのフレームとずれた物の名前を知らせる (ReplayRun::EndFrame)。

#include "base/Json.h"
#include "base/Math.h"
#include "rm_engine/game_production/runtime/Input.h"
#include "rm_engine/game_production/runtime/SceneLoad.h"
#include "ui/Types.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace rm::game_production {

class Scene;

inline constexpr char kReplayKind[] = "rm_engine.replay";
inline constexpr int64_t kReplayFormat = 1;
inline constexpr wchar_t kReplayExtension[] = L".rmreplay";
inline constexpr wchar_t kReplayFolder[] = L"Replays";  // <プロジェクト>/Replays/ (Assets の外: ゲームには入らない。git で共有できる)
inline constexpr double kReplayCheckSeconds = 1.0;    // 位置のハッシュを入れる間 (実際の秒数)

// ホストが外から受け取る物の全部 (1 フレーム分)。これだけを同じにすれば、ゲームは同じに動く。
struct ReplayFrame {
    double dt = 0;                    // 実際の秒数 (時間の倍率を掛ける前)
    InputFrame before, now;           // そのフレームの ScriptWorld::rawBefore / rawNow (読んだまま。パッドの番号の順)
    std::optional<Vec2> pointer;      // ゲーム画面の上のマウス (無い: 画面の外)
    std::optional<Vec2> lockedDelta;  // カーソルを閉じ込めている間に動いた量
    Vec2 screen{1280, 720};           // ゲーム画面の大きさ
    bool pointerDown = false, pointerUp = false;  // このフレームの左ボタンの押下 / 離し (ゲーム UI)
    ui::TypedText typed;              // ゲーム UI の入力欄に打った文字
};

// 位置のハッシュ (1 秒ごと)。each: 前のハッシュから変わった物だけ (id → その物のハッシュ。0: 消えた)。
struct ReplayCheck {
    uint64_t frame = 0;
    uint64_t total = 0;
    std::vector<std::pair<int, uint32_t>> each;
};

// シーンの裏読みが「読み終わった」と見えたフレーム (ReplayLoads)。
struct ReplayLoad {
    uint64_t frame = 0;
    int index = 0;  // ScriptWorld::sceneNames での位置
    bool ok = true;  // false: 読めなかった
};

struct ReplayFile {
    std::string scene;      // 始めのシーンのアセット id
    std::string sceneName;  // (見せる用)
    std::string engine;     // 記録したエンジンの版 (見せる用)
    std::string created;    // 記録した日時 (見せる用。"2026-12-11 14:03")
    uint64_t seed = 0;      // rm::Random の種
    uint64_t start = 0;     // 始めのシーンとゲームの設定の中身のハッシュ (違えば「記録した時と違う」と知らせる)
    std::vector<ReplayFrame> frames;
    std::vector<ReplayCheck> checks;
    std::vector<ReplayLoad> loads;

    double Seconds() const;  // 実際の秒数の合計
};

// ファイルの形 (自己記述の JSON。入力は前のフレームから変わった所だけ):
//   { "kind": "rm_engine.replay", "format": 1, "scene": id, "sceneName": .., "engine": .., "created": .., "seed": "16 進",
//     "start": "16 進", "frames": [ { "d": 秒, "k": [[キー, 値] …], "p": [[番号, 値] …], … } … ], "checks": [ … ], "loads": [ … ] }
json::Value ReplayToJson(const ReplayFile& file);
std::optional<ReplayFile> ReplayFromJson(const json::Value& doc, std::string* why);

// 物の位置と有効のハッシュ。placement: 置き場所の部品の型 (PlacementTypes)。物ごとのハッシュは id の順。
struct WorldPrint {
    uint64_t total = 0;
    std::unordered_map<int, uint32_t> each;
};
WorldPrint PrintWorld(const Scene& scene, std::span<const std::string> placement);
// 文字のハッシュ (FNV-1a 64)。始めのシーンとゲームの設定の中身 (ReplayFile::start) に。
uint64_t HashText(std::string_view text, uint64_t seed = 14695981039346656037ull);

// シーンの裏読みの門 (ScriptWorld::loadGate)。ゲームの道 (Scripts.cpp の LoadStatus) が裏読みの様子を聞くたびに通る。
//   記録: 本当の様子をそのまま返し、「読み終わった」と最初に見えたフレームを残す
//   再生: 記録のそのフレームになるまでは「読んでいる」と返す (早く読めても)
class ReplayLoads {
public:
    void StartRecording();
    void StartPlaying(std::vector<ReplayLoad> loads);
    void SetFrame(uint64_t frame) { frame_ = frame; }
    SceneReady Gate(size_t index, SceneReady actual);
    // Gate と同じ答えを、何も変えずに (読み込み画面の「読んでいるか」: 描くたびに聞かれる)。
    SceneReady Peek(size_t index, SceneReady actual) const;
    // 再生: フレーム `frame` に読み終わって見えるはずの物が、まだ読んでいる (ホストはそのフレームを進めずに待つ)。
    // status: ローダーの本当の様子。
    bool MustWait(uint64_t frame, const std::function<SceneReady(size_t)>& status) const;
    const std::vector<ReplayLoad>& Recorded() const { return events_; }

private:
    bool playing_ = false;
    uint64_t frame_ = 0;
    std::vector<ReplayLoad> events_;           // 記録: 残した物。再生: 記録の物
    std::vector<bool> used_;                   // 再生: もう見せた物
    std::unordered_map<size_t, bool> seen_;    // その頼みの「読み終わった」をもう返した
};

enum class ReplayMode : uint8_t { Off = 0, Record = 1, Play = 2 };

// 1 回の記録 / 再生。ホストの 1 フレーム:
//   再生なら、MustWait (裏読みの待ち) → BeginFrame(in) で in を記録の値に (false: 記録の終わり) → world.rawNow = in.before、
//     入力を読む関数は in.now を返す
//   記録なら、BeginFrame(in) で in を取っておく → スクリプトが入力を読んだ後 NoteInput(rawBefore, rawNow)
//   どちらも最後に EndFrame(シーン): 1 秒ごとに位置のハッシュを入れる / 比べる
class ReplayRun {
public:
    void StartRecording(ReplayFile header);
    void StartPlaying(ReplayFile file);
    void Stop();
    ReplayMode Mode() const { return mode_; }
    const ReplayFile& File() const { return file_; }
    // 記録を終えたファイル (裏読みの記録を入れる)。
    ReplayFile Finish();
    uint64_t Frame() const { return next_; }
    size_t Frames() const { return file_.frames.size(); }
    ReplayLoads& Loads() { return loads_; }

    bool BeginFrame(ReplayFrame& in);
    void NoteInput(const InputFrame& before, const InputFrame& now);
    // ずれを見つけた (再生で、最初の 1 回だけ): 知らせる文。names: id → 物の名前 (シーンから)。
    std::optional<std::string> EndFrame(const Scene& scene, std::span<const std::string> placement);
    bool Diverged() const { return diverged_; }

private:
    ReplayMode mode_ = ReplayMode::Off;
    ReplayFile file_;
    uint64_t next_ = 0;       // 次のフレームの番号
    size_t nextCheck_ = 0;    // 再生: 次に比べる記録のハッシュ
    double sinceCheck_ = 0;   // 記録: 前のハッシュからの秒数
    std::unordered_map<int, uint32_t> each_;  // 今までの物ごとのハッシュ (記録と再生で同じ道で作る)
    bool diverged_ = false;
    ReplayLoads loads_;
};

}  // namespace rm::game_production
