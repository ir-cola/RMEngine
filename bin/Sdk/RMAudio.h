#pragma once
// RM Engine - スクリプトの音 (ゲーム制作 × 音)。音はアセット: インスペクターで選ぶ
// rm::SoundRef のフィールド (アセットパネルから .wav / .ogg をドラッグする)。
//
//   RM_PROPERTY(Edit, Label="ジャンプの音") rm::SoundRef jump;
//   ...
//   if (rm::Input::Pressed("Jump")) rm::Audio::Play(jump);
//   rm::Audio::PlayMusic(stageBgm, 2.0f);              // 前の音楽からクロスフェード (2 秒)
//   rm::AudioSource(self).Stop();                      // エンティティの 音源 (部品)
//   rm::Audio::SetSnapshot("水中", 0.5f);              // ミキサーのスナップショットへ 0.5 秒で切り替え
//
// ゲームが止まる (エディターの ■) と、すべて止まる。プラグイン (か音のデバイス) がなければ、
// 何もしない。

#include "RM.h"
#include "RMAudioAbi.h"

namespace rm {

namespace Audio {
namespace detail {
inline const RmAudioApi* Table() {
    static const RmAudioApi* api = Part<RmAudioApi>(RM_PART_AUDIO, RM_PART_AUDIO_VERSION);  // エンジンのもの、ずっと
    return api;
}
inline const RmAudioApi2* Table2() {
    static const RmAudioApi2* api = Part<RmAudioApi2>(RM_PART_AUDIO, RM_PART_AUDIO_VERSION2);
    return api;
}
inline const RmAudioApi3* Table3() {
    static const RmAudioApi3* api = Part<RmAudioApi3>(RM_PART_AUDIO, RM_PART_AUDIO_VERSION3);
    return api;
}
inline const RmAudioApi4* Table4() {
    static const RmAudioApi4* api = Part<RmAudioApi4>(RM_PART_AUDIO, RM_PART_AUDIO_VERSION4);
    return api;
}
}  // namespace detail

enum class Bus { Master = 0, Music = 1, Effects = 2 };
using Voice = uint64_t;  // 鳴っている 1 つの音 (0: なし)

// 効果音を 1 回 - どこでも同じに聞こえる。
inline Voice Play(const SoundRef& sound, float volume = 1, float pitch = 1) {
    const RmAudioApi* t = detail::Table();
    return t ? t->play(Api()->ctx, sound.guid, volume, pitch, nullptr) : 0;
}
// 効果音を 1 回 - `position` から聞こえる (ゲームのカメラから遠いほど小さい。左右も)。
inline Voice PlayAt(const SoundRef& sound, Vec3 position, float volume = 1, float pitch = 1) {
    const RmAudioApi* t = detail::Table();
    const float p[3] = {position.x, position.y, position.z};
    return t ? t->play(Api()->ctx, sound.guid, volume, pitch, p) : 0;
}
inline void Stop(Voice voice, float fadeSeconds = 0) {
    if (const RmAudioApi* t = detail::Table()) t->stop(Api()->ctx, voice, fadeSeconds);
}
inline bool IsPlaying(Voice voice) {
    const RmAudioApi* t = detail::Table();
    return t && t->playing(Api()->ctx, voice) != 0;
}
// ゲームの音楽 (BGM、ループ): 前の音楽が `fadeSeconds` 秒かけてフェードアウトし、
// これがフェードインする。同じ音がもう音楽として鳴っていれば、そのまま続く。
inline void PlayMusic(const SoundRef& sound, float fadeSeconds = 1, float volume = 1) {
    if (const RmAudioApi* t = detail::Table()) t->playMusic(Api()->ctx, sound.guid, volume, fadeSeconds);
}
inline void StopMusic(float fadeSeconds = 1) {
    if (const RmAudioApi* t = detail::Table()) t->stopMusic(Api()->ctx, fadeSeconds);
}
// 全体 / BGM / 効果音 (始めはゲーム設定の 音量: オプション画面が変える)。
inline void SetVolume(Bus bus, float volume) {
    if (const RmAudioApi* t = detail::Table()) t->setVolume(Api()->ctx, static_cast<int>(bus), volume);
}
inline float Volume(Bus bus) {
    const RmAudioApi* t = detail::Table();
    return t ? t->volume(Api()->ctx, static_cast<int>(bus)) : 0.f;
}

// --- ミキサー (ゲームの設定の「ミキサー」。バスは id か名前で指す: "music" / "BGM" …) ---
// 変更はこの Play / ゲームの間だけ (ミキサーのファイルには書かない)。無いバス・効果: false / 0。
//   rm::Audio::SetBusVolume("music", -12);                 // フェーダーを -12 dB に
//   if (rm::Audio::BusLevel("voice") > 0.1f) ...           // 声のバスが鳴っている
//   rm::Audio::SetEffectEnabled("effects", 0, false);      // 効果音のバスの 1 番目の効果を飛ばす
inline bool SetBusVolume(std::string_view bus, float db) {
    const std::string b(bus);
    const RmAudioApi2* t = detail::Table2();
    return t && t->setBusVolume(Api()->ctx, b.c_str(), db) != 0;
}
inline float BusVolume(std::string_view bus) {
    const std::string b(bus);
    const RmAudioApi2* t = detail::Table2();
    return t ? t->busVolume(Api()->ctx, b.c_str()) : 0.f;
}
// 今の大きさ (ピーク。0..1、1 = 割れる手前)。音が止むと少しずつ下がる。
inline float BusLevel(std::string_view bus) {
    const std::string b(bus);
    const RmAudioApi2* t = detail::Table2();
    return t ? t->busLevel(Api()->ctx, b.c_str()) : 0.f;
}
// バスの `n` 番目 (0 から) の効果を使う / 飛ばす。
inline bool SetEffectEnabled(std::string_view bus, int n, bool on) {
    const std::string b(bus);
    const RmAudioApi2* t = detail::Table2();
    return t && t->setEffectEnabled(Api()->ctx, b.c_str(), n, on ? 1 : 0) != 0;
}
// バスの `n` 番目の効果の欄 `name` (ミキサーのパネルの欄の、保存する名前) を `value` に (範囲に収める)。
inline bool SetEffectValue(std::string_view bus, int n, std::string_view name, float value) {
    const std::string b(bus), v(name);
    const RmAudioApi2* t = detail::Table2();
    return t && t->setEffectValue(Api()->ctx, b.c_str(), n, v.c_str(), value) != 0;
}

// --- スナップショット (ミキサーのパネルで作った「通常」「水中」「ポーズ」…。id か名前で指す) ---
// 覚えた値 (バスの音量・消音・効果) へフェードで移る。音の環境 (部品) が掛ける物とも重なる。無いスナップショット: false。
//   rm::Audio::SetSnapshot("ポーズ");                      // 切り替え (秒数: そのスナップショットの「切り替えの秒数」)
//   rm::Audio::SetSnapshot("");                           // 元のミキサーへ戻す
//   rm::Audio::BlendSnapshot("緊張", danger, 0.3f);         // 切り替えの上に、重み (0..1) で重ねる (0 で抜ける)
//   if (rm::Audio::SnapshotWeight("水中") > 0.5f) ...      // 今どれだけ掛かっているか
// フェードは実際の秒数で進む (rm::SetTimeScale(0) で止めたポーズ画面でも、ポーズのスナップショットはフェードする)。
inline bool SetSnapshot(std::string_view name, float fadeSeconds = -1) {
    const std::string n(name);
    const RmAudioApi3* t = detail::Table3();
    return t && t->setSnapshot(Api()->ctx, n.c_str(), fadeSeconds) != 0;
}
inline bool BlendSnapshot(std::string_view name, float weight, float fadeSeconds = -1) {
    const std::string n(name);
    const RmAudioApi3* t = detail::Table3();
    return t && t->blendSnapshot(Api()->ctx, n.c_str(), weight, fadeSeconds) != 0;
}
inline float SnapshotWeight(std::string_view name) {
    const std::string n(name);
    const RmAudioApi3* t = detail::Table3();
    return t ? t->snapshotWeight(Api()->ctx, n.c_str()) : 0.f;
}

// --- 立体音響 (HRTF: ヘッドホンで、左右だけでなく上下・前後からも聞こえる) ---
// 始めはゲームの設定の「立体音響」。遊ぶ人の設定画面から変える (ゲームの設定より強い。ゲームが止まると戻る)。
//   rm::Audio::SetHrtf(rm::Audio::Hrtf::Off);              // 使わない
//   if (rm::Audio::HrtfActive()) ... "ヘッドホンで聞いています"
enum class Hrtf { Auto = 0, On = 1, Off = 2 };  // 自動 (出す先がヘッドホンのとき)・いつも・使わない
inline void SetHrtf(Hrtf mode) {
    if (const RmAudioApi4* t = detail::Table4()) t->setHrtf(Api()->ctx, static_cast<int>(mode));
}
// 今の掛け方 (SetHrtf で決めた物、無ければゲームの設定の物)。
inline Hrtf HrtfSetting() {
    const RmAudioApi4* t = detail::Table4();
    return t ? static_cast<Hrtf>(t->hrtfSetting(Api()->ctx)) : Hrtf::Auto;
}
// 今掛かっているか (自動: 出す先がヘッドホンのときだけ。いつも: 出す先が 2 チャンネルなら)。
inline bool HrtfActive() {
    const RmAudioApi4* t = detail::Table4();
    return t && t->hrtfActive(Api()->ctx) != 0;
}
}  // namespace Audio

// エンティティの 音源 (部品。Entity::Add / Get / Remove<rm::AudioSource>() でも)。
class AudioSource {
public:
    static constexpr const char* kComponentType = "rm::game_x_audio::AudioSource";
    explicit AudioSource(Entity entity) : entity_(entity) {}

    bool Valid() const {
        const RmAudioApi* t = Audio::detail::Table();
        return t && t->sourceSet(Api()->ctx, entity_.id, -1, 0) != 0;
    }
    void Play() const { Op(0); }    // 始めから
    void Stop() const { Op(1); }    // (フェードつき)
    void Pause() const { Op(2); }
    void Resume() const { Op(3); }
    bool IsPlaying() const {
        const RmAudioApi* t = Audio::detail::Table();
        return t && t->sourcePlaying(Api()->ctx, entity_.id) != 0;
    }
    void SetVolume(float volume) const { Set(0, volume); }
    void SetPitch(float pitch) const { Set(1, pitch); }

private:
    void Op(int op) const {
        if (const RmAudioApi* t = Audio::detail::Table()) t->source(Api()->ctx, entity_.id, op);
    }
    void Set(int what, float value) const {
        if (const RmAudioApi* t = Audio::detail::Table()) t->sourceSet(Api()->ctx, entity_.id, what, value);
    }
    Entity entity_;
};

}  // namespace rm
