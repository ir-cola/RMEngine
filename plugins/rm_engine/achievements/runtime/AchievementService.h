#pragma once
// 実績の Play の間のサービス (docs/ACHIEVEMENTS.md 3 章)。Play / ゲームの間だけ生きる (PlayServices.h)。
//
//   一覧    ゲームの設定の「実績の一覧」(GameSettings::achievements) のファイルを、始めに 1 回読む
//   状態    セーブのフォルダ (ScriptWorld::saveFolder) の achievements.json。最初にスクリプトかフレームが来たときに読み、
//           変わったフレームの終わりに書く (1 フレームに何度変えても 1 回)。ほかの物 (パネルの「取り消す」) がファイルを
//           変えたら読み直す
//   取った  OnEvent に "AchievementUnlocked" (e.text = ID)・知らせの札の列に積む・つなぐ口 (Steam) に知らせる

#include "rm_engine/achievements/runtime/Achievements.h"
#include "rm_engine/game_production/runtime/PlayServices.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace rm::game_production {
struct ScriptWorld;
}

namespace rm::achievements {

inline constexpr char kAchievementServiceName[] = "rm_engine.achievements";

// つなぐ口 (RuntimeRegistry の点: 項目は AchievementBackend (static))。Steam のつなぎ (後で作る) がここに出す。サービスは
// 状態が変わるたびに、出された全部の口に知らせる。どれもゲームのスレッドから呼ぶ。
inline constexpr char kAchievementBackendPoint[] = "rm_engine.achievements.backend";
struct AchievementBackend {
    const char* name = "";                                       // ログに出す名前 ("Steam")
    void (*unlocked)(const char* id) = nullptr;                  // 取った
    void (*progress)(const char* id, int now, int goal) = nullptr;  // 進み具合が変わった (目標のある物)
    void (*cleared)(const char* id) = nullptr;                   // 取り消した (null: 全部)
    bool (*ownNotice)() = nullptr;                               // 自分で知らせを出す (Steam のオーバーレイ): 札を出さない
};

class AchievementService final : public game_production::PlayService {
public:
    explicit AchievementService(const game_production::PlayHost& host);
    ~AchievementService() override;
    AchievementService(const AchievementService&) = delete;
    AchievementService& operator=(const AchievementService&) = delete;

    void Frame(const game_production::PlayFrame& f) override;
    void SetPaused(bool paused) override { paused_ = paused; }

    // --- スクリプト (ScriptAchievements.cpp)。一覧に無い ID はコンソールに 1 回だけ警告 ---
    AchievementStep Unlock(game_production::ScriptWorld& world, std::string_view id);
    AchievementStep SetProgress(game_production::ScriptWorld& world, std::string_view id, int value);
    AchievementStep AddProgress(game_production::ScriptWorld& world, std::string_view id, int delta);
    bool IsUnlocked(game_production::ScriptWorld& world, std::string_view id);
    int Progress(game_production::ScriptWorld& world, std::string_view id);
    int Goal(game_production::ScriptWorld& world, std::string_view id);
    bool Clear(game_production::ScriptWorld& world, std::string_view id);
    void ClearAll(game_production::ScriptWorld& world);

    // --- 読むだけ (知らせの描き手・テスト) ---
    const AchievementList& List() const { return list_; }
    const AchievementState& State() const { return state_; }
    // 取ったがまだ知らせを出し終えていない ID (古い順)。
    const std::vector<std::string>& Notices() const { return notices_; }
    // 今出している知らせの ID (null: 出していない・知らせを出さない設定) と、出し始めてからの秒数 (実際の時間。⏸ の間は止まる)。
    const std::string* ShownNotice() const;
    float NoticeAge() const { return noticeAge_; }
    // 外のつなぎが自分の知らせを出す (札を出さない)。
    bool OutsideNotice() const;
    // 今の状態をすぐ書く (書くことがあれば)。書けない: false (ログに理由)。
    bool SaveNow();
    // テスト用: 今の時刻 (UNIX 秒) の代わり。
    void SetClock(std::function<int64_t()> now) { now_ = std::move(now); }

private:
    void Attach(game_production::ScriptWorld& world);
    const Achievement* Known(game_production::ScriptWorld& world, std::string_view id, const char* fn);
    void Apply(game_production::ScriptWorld& world, const Achievement& a, const AchievementStep& step);
    void ReloadIfChanged();
    std::filesystem::path File() const;

    game_production::PlayHost host_;
    AchievementList list_;
    bool listMissing_ = false;  // ゲームの設定に一覧が無い・読めない
    AchievementState state_;
    bool attached_ = false;
    std::filesystem::path folder_;  // 空: 書かない (テスト・セーブの場所が無い)
    bool dirty_ = false;
    std::filesystem::file_time_type seen_{};  // 最後に読んだ / 書いたファイルの時刻
    int framesSinceCheck_ = 0;
    std::vector<std::string> notices_;
    float noticeAge_ = 0;
    bool paused_ = false;
    std::vector<const AchievementBackend*> backends_;
    std::function<int64_t()> now_;
};

std::unique_ptr<game_production::PlayService> CreateAchievementService(const game_production::PlayHost& host);

}  // namespace rm::achievements
