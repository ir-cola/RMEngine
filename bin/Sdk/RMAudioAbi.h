/* RM Engine - スクリプト API の音の部分 (ゲーム制作 × 音 が提供する)。RmAbi.h と同じ素の C。
 * スクリプトはこれでなく RMAudio.h を include する。変えたら RM_PART_AUDIO_VERSION を上げる。 */
#pragma once

#include <stdint.h>

#define RM_PART_AUDIO "rm_engine.game_x_audio.audio"
#define RM_PART_AUDIO_VERSION 1u

#ifdef __cplusplus
extern "C" {
#endif

/* guid: 音のアセットの id (rm::SoundRef::guid)。声: 鳴っている 1 つの音 (0: なし - その音が
   ない、またはゲームに音がない)。bus: 0 = 全体、1 = BGM、2 = 効果音。 */
typedef struct RmAudioApi {
    /* 効果音を 1 回。position が null: どこでも同じに聞こえる。そうでなければそこから (遠いほど小さい)。 */
    uint64_t (*play)(void* ctx, const char* guid, float volume, float pitch, const float* position);
    void (*stop)(void* ctx, uint64_t voice, float fadeSeconds);
    int (*playing)(void* ctx, uint64_t voice);
    /* ゲームの音楽 (1 度に 1 つ、ループ): 前のものがフェードアウトし、これがフェードインする。
       同じ音がもう音楽として鳴っていれば、そのまま続く。 */
    void (*playMusic)(void* ctx, const char* guid, float volume, float fadeSeconds);
    void (*stopMusic)(void* ctx, float fadeSeconds);
    void (*setVolume)(void* ctx, int bus, float volume);
    float (*volume)(void* ctx, int bus);
    /* エンティティの (最初の) 音源。op: 0 再生 (始めから)、1 停止、2 一時停止、3 再開。0: 持っていない。 */
    int (*source)(void* ctx, uint64_t entity, int op);
    /* what: 0 = 音量、1 = ピッチ。0: 持っていない。 */
    int (*sourceSet)(void* ctx, uint64_t entity, int what, float value);
    int (*sourcePlaying)(void* ctx, uint64_t entity);
} RmAudioApi;

/* 音、版 2: 版 1 のすべて (先頭に同じ並びで) と、ミキサー (docs/AUDIO_MIXER.md)。
 * bus: ミキサーのバスの id か名前 (UTF-8、0 で終わる。id を先に探す)。n: そのバスの何番目の効果か (0 から)。
 * 無いバス・効果・欄: 0 を返す (何もしない)。変更はこの Play / ゲームの間だけ (ファイルには書かない)。 */
#define RM_PART_AUDIO_VERSION2 2u
typedef struct RmAudioApi2 {
    RmAudioApi v1;
    int (*setBusVolume)(void* ctx, const char* bus, float db);  /* フェーダー (dB。-80 で無音、12 まで) */
    float (*busVolume)(void* ctx, const char* bus);             /* 今のフェーダー (dB) */
    float (*busLevel)(void* ctx, const char* bus);              /* 今の大きさ (ピーク、倍率 0..1。1 = 0 dBFS) */
    int (*setEffectEnabled)(void* ctx, const char* bus, int n, int on);
    int (*setEffectValue)(void* ctx, const char* bus, int n, const char* name, float value); /* name: 効果の欄の保存する名前 (EffectParam::name) */
} RmAudioApi2;

/* 音、版 3: 版 2 のすべて (先頭に同じ並びで) と、スナップショット (docs/AUDIO_MIXER.md 8 章)。
 * name: ミキサーのスナップショットの id か名前 (UTF-8、0 で終わる。id を先に探す)。fadeSeconds: 負 = そのスナップショットの
 * 「切り替えの秒数」。無いスナップショット: 0 を返す (何もしない)。 */
#define RM_PART_AUDIO_VERSION3 3u
typedef struct RmAudioApi3 {
    RmAudioApi2 v2;
    /* 切り替え: name へフェードで移る (前のものは同じ秒数で抜ける)。name が空: 何も掛けない状態へ戻す。 */
    int (*setSnapshot)(void* ctx, const char* name, float fadeSeconds);
    /* 重ね: name の重みを fadeSeconds 秒で weight (0..1) へ (0: 抜ける)。切り替えの上に重なる。 */
    int (*blendSnapshot)(void* ctx, const char* name, float weight, float fadeSeconds);
    /* 今掛かっている重み (切り替え・重ね・音の環境のうち一番大きい物。0..1) */
    float (*snapshotWeight)(void* ctx, const char* name);
} RmAudioApi3;

/* 音、版 4: 版 3 のすべて (先頭に同じ並びで) と、立体音響 (HRTF。docs/AUDIO_MIXER.md 9 章)。
 * mode: 0 = 自動 (出す先がヘッドホンのとき)、1 = いつも、2 = 使わない。 */
#define RM_PART_AUDIO_VERSION4 4u
typedef struct RmAudioApi4 {
    RmAudioApi3 v3;
    /* 遊ぶ人の設定: ゲームの設定の「立体音響」より強い。ゲームが止まると戻る。mode が範囲の外: 0 を返す (何もしない)。 */
    int (*setHrtf)(void* ctx, int mode);
    /* 今の掛け方 (setHrtf で決めた物、無ければゲームの設定の物)。 */
    int (*hrtfSetting)(void* ctx);
    /* 今掛かっているか (1: ヘッドホンなどで上下・前後からも聞こえている)。 */
    int (*hrtfActive)(void* ctx);
} RmAudioApi4;

#ifdef __cplusplus
}
#endif
