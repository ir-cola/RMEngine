#pragma once
// アクセシビリティの Play の間のサービス (docs/ACCESSIBILITY.md)。毎フレーム遊ぶ人の設定を値の置き場 (ゲーム制作: 揺れの倍率・
// 動きを減らす) へ書き、字幕の並びを持つ。音量・文字の大きさ・会話や音の字幕はつなぎが、このサービスと各プラグインの間で行う。
// 字幕の帯は SubtitleDraw.cpp が描く。

#include "rm_engine/accessibility/runtime/Effective.h"
#include "rm_engine/accessibility/runtime/Subtitles.h"
#include "rm_engine/game_production/runtime/PlayServices.h"

#include <string>
#include <string_view>

namespace rm::accessibility {

inline constexpr char kServiceName[] = "rm_engine.accessibility";

class AccessibilityService final : public game_production::PlayService {
public:
    // (始めはゲームの設定の既定の値: 最初の Frame の前にスクリプトの BeginPlay が字幕を出しても、そのとおりに)
    explicit AccessibilityService(const game_production::PlayHost& host) : host_(host), options_(CurrentOptions(nullptr, host.settings)) {}
    ~AccessibilityService() override;

    void Frame(const game_production::PlayFrame& f) override;

    // 今のフレームの効かせる値 (遊ぶ人の設定 + ゲームの設定)。
    const AccessibilityOptions& Options() const { return options_; }
    // 字幕を足す (字幕がオフ: 何もしない)。`seconds` <= 0: ゲームの設定の「消える秒」。
    void ShowSubtitle(std::string text, std::string speaker, float seconds = 0);
    // 音の字幕を足す (「音の字幕も出す」がオフ: 何もしない)。向きは「音の向きを出す」がオフなら付けない。
    void ShowSoundCaption(std::string_view caption, std::string speaker, SoundSide side);

    void ClearSubtitles() { subtitles_.Clear(); }
    bool SubtitlesOn() const { return options_.subtitles; }
    const SubtitleQueue& Subtitles() const { return subtitles_; }
    SubtitleLook Look() const;

private:
    const game_production::PlayHost& host_;
    AccessibilityOptions options_;
    SubtitleQueue subtitles_;
    std::string told_;
    bool firstShown_ = false;  // (最初の字幕だけログに書く: 書き出したゲームの検査が読む)
};

}  // namespace rm::accessibility
