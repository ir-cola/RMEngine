#pragma once
// 音 - 立体音響の試し聞き (docs/AUDIO_MIXER.md 9 章「エディター」)。ミキサーのパネル (ゲーム制作 × 音) の下に出す道具:
//
//   ┌ 立体音響の試し聞き ─────────────────────────────────────────── × ┐
//   │  ╭─────────╮ ┃  音 [ 足音.wav                         ]             │
//   │  │    ●    │ ┃  [▶] [■]  [ 立体音響 | 左右だけ ]                     │
//   │  │   (頭)  │ ┃  右前 45° ・ 上 10° ・ 3.0 m                            │
//   │  ╰─────────╯ ┃  ヘッドホン: はい ・ 掛けている: はい                   │
//   │  上から見た円  上下                                                     │
//
//   円     部品 w::DirectionPad (前 = 上)。点をドラッグ: 方位と距離 (縁が kPadMaxDistance)・ダブルクリック: 前へ
//   上下   縦のつまみ (w::VFader): 仰角 -90..90 度 (測ってあるのは -40..90)。ダブルクリック: 水平
//   比べる 「立体音響 / 左右だけ」: 試しのエンジンの SetHrtf (いつも / 使わない)
//
// 鳴らすのはエディターの音の試しのエンジン (Preview.h の PreviewEngine。Play のゲームの音とは別の物): 聞く人は原点・前 +Z・
// 上 +Y、音はその向き × 距離の所 (空間の音・立体音響の候補・距離で緩やかに小さく)。比べる切り替えはそのエンジンの設定だけを
// 変え、止めると元に戻す (ゲームの設定・ゲームの音には触らない)。
// ループは「終わったらまた鳴らす」で作る: パネルが描かれている間だけ続く (タブを隠す・閉じると、その回の終わりで止まる)。
// すぐ止まる: ■・Play が始まった・プロジェクトが変わった・この道具が無くなった (Stop・デストラクタ)・アセット パネルで別の音を
// 試した。
// 選んだ音はこの道具の中だけ (ファイルにも Undo にも入れない: スナップショットの選びと同じく、見るための物)。純粋な計算は
// HrtfPad.h。

#include "editor/plugin/Software.h"
#include "ui/Context.h"

#include <memory>

namespace rm::audio {

class HrtfPreview {
public:
    HrtfPreview();
    ~HrtfPreview();  // 鳴っていれば止める
    HrtfPreview(const HrtfPreview&) = delete;
    HrtfPreview& operator=(const HrtfPreview&) = delete;

    // 描くのにちょうどよい高さ (DIP)。
    static constexpr float kHeight = 214.f;
    // `r` に描く。`gamePlaying`: Play 中 (鳴らさない。鳴っていれば止める)。見出しの × を押した: true (呼ぶ側が閉じる)。
    bool Draw(ui::Context& c, const ui::Rect& r, editor::SoftwareHost& host, bool gamePlaying);
    // 止めて、エンジンの立体音響の設定を元に戻す (鳴っていなければ何もしない)。
    void Stop();
    bool Playing() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace rm::audio
