#pragma once
// 字幕の並び (docs/ACCESSIBILITY.md 2-c): 会話の行 (つなぎ アクセシビリティ × 会話)・音の字幕 (つなぎ アクセシビリティ × 音)・
// スクリプトの rm::Subtitle::Show が足し、字幕の帯 (SubtitleDraw.cpp) が古い順に上から並べて出す。
// ここは純粋な計算 (テスト: tests/TestAccessibility.cpp)。

#include "base/Math.h"

#include <string>
#include <string_view>
#include <vector>

namespace rm::accessibility {

inline constexpr float kSubtitleSeconds = 4.f;  // 秒を決めなかった字幕を出す秒
inline constexpr float kSubtitleFade = 0.3f;    // 消える前に薄くなる秒
inline constexpr int kSubtitleMaxLines = 3;     // 帯に一度に出す行の数 (古い物から押し出す)
inline constexpr float kSoundCenter = 0.5f;     // 聞く人からこれより近い音は向きを付けない (単位)

struct Subtitle {
    std::string text;
    std::string speaker;  // 話す人・誰の音か (空: なし)
    float left = 0;       // 残りの秒
};

class SubtitleQueue {
public:
    // 足す。一番新しい物と同じ文・同じ人なら足さず、その秒を延ばす (続けて同じ字幕を出さない: 足音が何度も鳴っても 1 行)。
    // 空の文は足さない。`seconds` <= 0 (や NaN): kSubtitleSeconds。行が多すぎれば一番古い物を消す。
    void Show(std::string text, std::string speaker, float seconds);
    // 秒を進め、出し終えた物を消す。
    void Step(float dt);
    void Clear() { lines_.clear(); }
    // 一度に出す行の数 (1 から)。減らしたら古い物を消す。
    void SetMaxLines(int lines);
    int MaxLines() const { return maxLines_; }
    const std::vector<Subtitle>& Lines() const { return lines_; }  // 古い順

private:
    std::vector<Subtitle> lines_;
    int maxLines_ = kSubtitleMaxLines;
};

// 帯に出す 1 行 ("話す人: 文"。`speaker` が false か、話す人がいない: 文だけ)。
std::string SubtitleText(const Subtitle& s, bool speaker);
// 消える前に薄くする割合 (残りが kSubtitleFade より短いと 1 から 0 へ)。
float SubtitleAlpha(const Subtitle& s);

// 帯の見た目 (遊ぶ人の設定 + ゲームの設定の「字幕の帯」から)。
struct SubtitleLook {
    float size = 1;          // 字幕の大きさの倍率 (0.5..2)
    float background = 0.6f; // 下地の黒の濃さ (0..1)
    bool speaker = true;     // 話す人の名前を出す
    bool top = false;        // 画面の上に
};
inline constexpr float kSubtitleTextShare = 0.045f;    // 字幕の文字の高さ (ゲームの画面の高さに対して。倍率 1 のとき)
inline constexpr float kSubtitleWidthShare = 0.8f;     // 1 行の幅の上限 (画面の幅に対して)
inline constexpr float kSubtitleMarginShare = 0.06f;   // 画面の端からのすき間 (画面の高さに対して)
// 字幕の文字の大きさ (DIP): 画面の高さ × kSubtitleTextShare × 倍率 (0.5..2 に収める。数でない: 1)。
float SubtitleTextSize(float screenHeight, float sizeScale);

// 聞く人から見た音の向き (【決定】字幕の設定「音の向きを出す」既定オン)。
enum class SoundSide { None, Left, Right, Front, Back };
// 聞く人 (場所 `ear`・前 `forward`・上 `up`) から見た `at` の向き。左右と前後の大きい方 (同じなら左右)。
// `flat` (2D の物): 左右だけ (画面の x)。近すぎる (kSoundCenter より近い): None。
SoundSide SoundSideOf(Vec3 ear, Vec3 forward, Vec3 up, Vec3 at, bool flat);
// 音の字幕の文: "[足音]" に向きの矢印 (左 "← [足音]"・右 "[足音] →"・前 "↑ [足音]"・後ろ "↓ [足音]")。空の字幕: 空。
std::string SoundCaption(std::string_view caption, SoundSide side);

}  // namespace rm::accessibility
