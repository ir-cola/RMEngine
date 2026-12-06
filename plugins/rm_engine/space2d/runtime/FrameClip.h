#pragma once
// 2D 空間 - コマのクリップ (docs/ANIMATION.md 7-4・TILEMAP.md 4-4): 画像を格子に切ったセル (Atlas.h) の番号の並びを、
// 決まった速さで順に見せる。キャラクターのコマ送り (部品「スプライトのアニメーター」) と、タイルマップの「動くタイル」が
// 同じ型を使う (型は 1 か所: 憲法 1)。ゲームを知らない。コマの番号の計算は Atlas.h の AnimationStep (2 つ作らない)。
// 純粋。tests/TestFrameClip.cpp でテストする。
//
// アセット .rmframes「コマのクリップ集」は、画像とその切り方と、名前の付いたクリップの並び。中身は FrameClipSet を
// そのまま JSON にしたもの (知らないキーは残す)。

#include "base/Ref.h"
#include "core/reflect/Data.h"
#include "core/reflect/Reflect.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rm::space2d {

inline constexpr char kFrameClipsExtension[] = ".rmframes";
inline constexpr char kFrameClipsKind[] = "rm_engine.frame_clips";

RM_STRUCT(Label="コマのイベント")
struct FrameEvent {
    RM_PROPERTY(Edit, Label="何コマ目", Tooltip="並びの何番目に着いたら出すか (0 が始め)", Min=0, Max=100000) int step = 0;
    RM_PROPERTY(Edit, Label="名前", Tooltip="スクリプトの OnEvent に届く名前 (足音なら Footstep など)") std::string name = "Event";
    RM_PROPERTY(Edit, Label="数値", Tooltip="名前と一緒に届く数") float number = 0;
    RM_PROPERTY(Edit, Label="文字", Tooltip="名前と一緒に届く文字") std::string text;
};

RM_STRUCT(Label="コマのクリップ")
struct FrameClip {
    RM_PROPERTY(Edit, Label="名前", Tooltip="状態とルール (.rmanim) やスクリプトが指す名前 (idle・walk …)") std::string name;
    // セルの番号の並び (空: 画像の全部のセルを 0 から順に)。編集は .rmframes の画面の帯 (格子で選ぶ)。
    RM_PROPERTY() std::vector<int> frames;
    RM_PROPERTY(Edit, Label="1 秒のコマ数", Tooltip="速さ。0 で止まる", Min=0, Max=240) float framesPerSecond = 8.f;
    RM_PROPERTY(Edit, Label="繰り返す", Tooltip="外すと、最後のコマで止まる (状態の ended が真になる)") bool loop = true;
    RM_PROPERTY(Edit, Label="イベント", Tooltip="そのコマに着いたら、エンティティのスクリプトの OnEvent に届く") std::vector<FrameEvent> events;
};

RM_STRUCT(Label="コマのクリップ集")
struct FrameClipSet {
    RM_PROPERTY() std::string kind = kFrameClipsKind;
    RM_PROPERTY() int format = 1;
    RM_PROPERTY(Edit, Label="画像", Tooltip="コマを切り出す画像 (スプライトシート)。再生するとスプライトの画像はこれになります", AssetKind="image") AssetRef image;
    RM_PROPERTY(Edit, Label="横のコマ数", Tooltip="画像を同じ大きさのコマに切るとき: 横に並ぶコマの数", Min=1, Max=1024) int columns = 1;
    RM_PROPERTY(Edit, Label="縦のコマ数", Tooltip="画像を同じ大きさのコマに切るとき: 縦に並ぶコマの数", Min=1, Max=1024) int rows = 1;
    RM_PROPERTY() std::vector<FrameClip> clips;  // (編集は .rmframes の画面の一覧)
};

// ファイルの中身を読む。読めない・種類が違う: nullopt (`error` に理由)。
std::optional<FrameClipSet> ReadFrameClips(std::string_view bytes, std::string* error = nullptr, reflect::Unknowns* unknowns = nullptr);
std::string WriteFrameClips(const FrameClipSet& set, const reflect::Unknowns* unknowns = nullptr);

// 画像のセルの数 (1 以上)。
int CellCount(const FrameClipSet& set);
// 名前のクリップの番号 (空の名前: 最初。同じ名前が 2 つあれば最初。無い: -1)。
int FindFrameClip(const FrameClipSet& set, std::string_view name);
// 並びのコマの数 (frames が空: cellCount)。
int StepCount(const FrameClip& clip, int cellCount);
// 1 回の長さ (秒)。速さが 0 以下: 0。
float ClipSeconds(const FrameClip& clip, int cellCount);
// クリップの中の時刻 (秒。ループは長さで回し、ループでなければ [0, 長さ] に収める)。
double ClipTimeIn(const FrameClip& clip, int cellCount, double time, bool loop);
// その時刻に見せるコマの、並びの中の位置とセルの番号。
int StepAt(const FrameClip& clip, int cellCount, double time, bool loop);
int CellAt(const FrameClip& clip, int cellCount, double time, bool loop);

// 再生が `prev` から `now` (秒。回していない積み上げの時刻: ループは何周でも) へ進んで、着いたコマのイベントを順に `out` へ。
// `includeStart`: `prev` のコマのイベントも (流し始め)。逆再生 (now < prev) は、下がって入ったコマ。ループでなければ
// 1 回だけ。多すぎる (大きな dt) ときは kMaxFrameEventsPerStep まで。
inline constexpr size_t kMaxFrameEventsPerStep = 64;
void PassedFrameEvents(const FrameClip& clip, int cellCount, double prev, double now, bool includeStart, bool loop,
                       std::vector<const FrameEvent*>& out);

}  // namespace rm::space2d
