#pragma once
// 実績の一覧のファイル (.rmachievements) と、遊ぶ人の状態 (取った・進み具合) の計算と保存 (docs/ACHIEVEMENTS.md)。
// 純粋 (I/O なし: 読み書きはバイト列)。形は Steamworks の実績に合わせる: ID = API 名 (英数字と _ で 128 文字まで)・
// 進み具合は整数の統計・隠し・絵は取った / まだの 2 枚。
//
//   .rmachievements = { "kind": "rm_engine.achievements", "format": 1, "notice": { … },
//                       "achievements": [ { "id": "first_boss", "name": [ {lang, text} ], "description": [ … ],
//                                           "hidden": false, "goal": 0, "icon": "<guid>", "iconLocked": "<guid>" } ] }
//   achievements.json (セーブのフォルダ) = { "kind": "rm_engine.achievement_state", "format": 1,
//                       "unlocked": { "<ID>": <UNIX 秒> }, "progress": { "<ID>": <整数> } }

#include "base/Json.h"
#include "base/Ref.h"
#include "core/reflect/Data.h"
#include "core/reflect/Reflect.h"
#include "rm_engine/game_ui/runtime/TextTable.h"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rm::achievements {

inline constexpr char kListKind[] = "rm_engine.achievements";
inline constexpr char kListExtension[] = ".rmachievements";
inline constexpr char kStateKind[] = "rm_engine.achievement_state";
inline constexpr char kStateFileName[] = "achievements.json";   // セーブのフォルダの中
inline constexpr char kUnlockedEvent[] = "AchievementUnlocked";  // 取った (OnEvent。e.text = ID)
inline constexpr size_t kIdMaxLength = 128;                      // Steam の k_cchStatNameMax
inline constexpr int kGoalMax = 1000000000;                      // 進み具合の目標の上限 (Steam の統計は int32)
inline constexpr int kSteamIconSize = 256;                       // Steam の実績の絵 (正方形)

RM_ENUM(Label="知らせの位置")
enum class NoticeCorner {
    RM_ITEM(Label="右下") BottomRight,
    RM_ITEM(Label="左下") BottomLeft,
    RM_ITEM(Label="右上") TopRight,
    RM_ITEM(Label="左上") TopLeft,
    RM_ITEM(Label="上の真ん中") TopCenter,
};

RM_STRUCT(Label="実績の知らせ")
struct AchievementNotice {
    RM_PROPERTY(Edit, Label="知らせを出す", Tooltip="実績を取ったとき、ゲームの画面の隅に絵と名前の札を出します (オフ: 出さない。スクリプトの OnEvent の AchievementUnlocked で自分で出せます)") bool show = true;
    RM_PROPERTY(Edit, Label="位置", ShowIf="show") NoticeCorner corner = NoticeCorner::BottomRight;
    RM_PROPERTY(Edit, Label="出す時間 (秒)", Tooltip="1 枚の札を出す長さ (すべって出る・消えるを含む)。続けて取ったときは、前の札が消えてから次が出ます", Min=1, Max=10, Step=0.5, Decimals=1, ShowIf="show") float seconds = 4;
    RM_PROPERTY(Edit, Label="外の知らせがあれば出さない", Tooltip="Steam などのつなぎが自分の知らせを出すときは、この札を出しません (2 つ出ないように)", ShowIf="show") bool hideWhenOutside = true;
};

RM_STRUCT(Label="実績")
struct Achievement {
    RM_PROPERTY(Edit, Label="ID", Tooltip="スクリプトが rm::Achievements::Unlock(\"ID\") で名指す名前。英数字と _ だけ (Steam の API 名と同じ決まり)") std::string id;
    RM_PROPERTY(Edit, Label="名前", Tooltip="ゲームの設定の「言語の一覧」の言語ごと") std::vector<game_ui::TextInLanguage> name;
    RM_PROPERTY(Edit, Label="説明", Tooltip="取り方の説明 (言語ごと)") std::vector<game_ui::TextInLanguage> description;
    RM_PROPERTY(Edit, Label="隠す", Tooltip="取るまで名前と説明を見せない (Steam の隠し実績)") bool hidden = false;
    RM_PROPERTY(Edit, Label="目標", Tooltip="0: 取る / 取らないだけ。1 以上: 進み具合つき (rm::Achievements::AddProgress で数え、この数に届くと取る)", Min=0, Max=1000000000) int goal = 0;
    RM_PROPERTY(Edit, Label="絵 (取った)", Tooltip="Steam は 256 x 256 の正方形", AssetKind="image") AssetRef icon;
    RM_PROPERTY(Edit, Label="絵 (まだ)", Tooltip="取っていないときの絵 (空: 取った絵を灰色にして描きます)。Steam は 256 x 256 の正方形", AssetKind="image") AssetRef iconLocked;
};

// ファイルそのもの (kind と format を持つ)。アセットのパネルでファイルを選ぶと、インスペクターにこの欄が出る。
RM_STRUCT(Label="実績の一覧")
struct AchievementList {
    RM_PROPERTY() std::string kind;
    RM_PROPERTY() int format = 1;
    RM_PROPERTY(Edit, Label="知らせ") AchievementNotice notice;
    RM_PROPERTY(Edit, Label="実績", Tooltip="上から順に並びます (パネル「実績」で書くと楽です)") std::vector<Achievement> achievements;
};

// 読む: 実績の一覧のファイルでない・JSON でない: nullopt と *error (日本語)。`unknowns`: 知らないキー (書き戻す。憲法 6)。
std::optional<AchievementList> ReadAchievementList(std::string_view bytes, std::string* error = nullptr, reflect::Unknowns* unknowns = nullptr);
std::string WriteAchievementList(const AchievementList& list, const reflect::Unknowns* unknowns = nullptr);
// 新しいファイルの中身 (見本の 2 つ: 解除だけ・進み具合つき)。
AchievementList SampleAchievementList();

// ID が Steam の API 名の決まりに合うか (英数字と _、1〜128 文字)。
bool ValidAchievementId(std::string_view id);
// 一覧の問題 (ID の決まり・同じ ID・目標の範囲)。行の番号 (0 から) と文 (日本語)。空: 問題なし。
struct ListProblem {
    int row = -1;
    std::string text;
};
std::vector<ListProblem> CheckAchievementList(const AchievementList& list);
const Achievement* FindAchievement(const AchievementList& list, std::string_view id);
// スクリプトのソースが rm::Achievements の関数に文字のまま渡している ID (Unlock("first_boss") の first_boss)。出てきた順・同じ物は 1 回。
// 書き出しの検査が一覧と比べる (変数で渡した ID は見えない)。
std::vector<std::string> AchievementIdsInSource(std::string_view source);
// 書き出しを止める問題 (一覧の問題と、スクリプトが使う一覧に無い ID)。`sources`: スクリプトのソース。空: 問題なし。
std::vector<std::string> ExportProblems(const AchievementList& list, const std::vector<std::string>& sources);

// --- 遊ぶ人の状態 ---------------------------------------------------------------------------------
struct AchievementState {
    std::map<std::string, int64_t> unlocked;  // 取った ID → 取った時刻 (UNIX 秒)
    std::map<std::string, int> progress;      // 進み具合 (目標のある物だけ)
    json::Value rest;                         // ファイルの知らないキー (書き戻す。憲法 6)
    bool operator==(const AchievementState& o) const { return unlocked == o.unlocked && progress == o.progress; }
};

// 1 回の変え方の結果。
struct AchievementStep {
    bool known = false;        // 一覧にある ID
    bool changed = false;      // 状態が変わった (保存する)
    bool unlockedNow = false;  // この呼び出しで取った (イベントと知らせ)
    int progress = 0;          // 変えた後の進み具合 (ProgressOf と同じ)
};

bool IsUnlocked(const AchievementState& state, std::string_view id);
// 今の進み具合: 目標のある物は 0〜目標 (取っていれば目標)、解除だけの物は取った 1・まだ 0。
int ProgressOf(const AchievementState& state, const Achievement& a);
// 取る。もう取っている: changed なし。目標のある物は進み具合も目標に。
AchievementStep Unlock(AchievementState& state, const AchievementList& list, std::string_view id, int64_t now);
// 進み具合を `value` に (0〜目標に収める)。目標に届くと取る。取った後は下げても取ったまま (Steam と同じ)。解除だけの物:
// 1 以上で取る。
AchievementStep SetProgress(AchievementState& state, const AchievementList& list, std::string_view id, int value, int64_t now);
AchievementStep AddProgress(AchievementState& state, const AchievementList& list, std::string_view id, int delta, int64_t now);
// 取り消す (進み具合も 0 に)。一覧に無い ID の記録も消す。変わった: true。
bool ClearAchievement(AchievementState& state, std::string_view id);
bool ClearAllAchievements(AchievementState& state);

// 保存の往復。読めない・形が違う: nullopt と *error。一覧から消えた ID の記録もそのまま持つ (戻したときに消えないように)。
std::optional<AchievementState> ReadAchievementState(std::string_view bytes, std::string* error = nullptr);
std::string WriteAchievementState(const AchievementState& state);

}  // namespace rm::achievements
