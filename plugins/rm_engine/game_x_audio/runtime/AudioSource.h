#pragma once
// ゲーム制作 × 音 - 音源: ゲームが動く間、音を鳴らすエンティティ。3D のゲームでも 2D の
// ゲームでも同じ (場所は空間の PlaceInfo から: game_production/runtime/PlayServices.h)。
//
//   始めから鳴らす   動き始めるとき (Play、切り替えたシーン、エンティティをオンにした / 生成した)
//   鳴らす先 BGM     ゲームの音楽: 始めると前の音楽がフェードアウトする (フェード秒のクロス
//                   フェード)。音楽は 1 度に 1 つ。rm::Audio::PlayMusic でも同じ
//   距離で小さくする  エンティティから聞こえる: ゲームのカメラから遠いほど小さい (左右は
//                   X3DAudio)。オフ: どこでも同じ
// エンティティがなくなる (削除、オフ、別のシーンへ切り替え) と止まり、■ でも止まる。
// 値は毎フレーム読む: 動いている間にインスペクター (かスクリプト) で変えると、すぐその音になる。

#include "core/reflect/Reflect.h"
#include "rm_engine/audio/runtime/Spatial.h"

#include <string>
#include <vector>

namespace rm::game_x_audio {

RM_ENUM(Label="鳴らす先")
enum class AudioBus {
    RM_ITEM(Label="効果音") Effects,
    RM_ITEM(Label="BGM (1 つずつ。切り替えるとクロスフェード)") Music,
};

RM_STRUCT(Label="音源")
struct AudioSource {
    RM_PROPERTY(Edit, Label="音", Tooltip="鳴らす音のアセット (WAV / OGG を勧めます。MP3 なども鳴りますが、Media Foundation の無い PC では鳴りません)", AssetKind="audio") AssetRef sound;
    RM_PROPERTY(Edit, Label="音量", Min=0, Max=4, Step=0.01, Tooltip="1 がそのまま。ゲームの設定の音量と、音の取り込みの音量にさらに掛かります") float volume = 1;
    RM_PROPERTY(Edit, Label="ピッチ", Min=0.05, Max=8, Step=0.01, Tooltip="1 がそのまま。2 で 1 オクターブ高く (速く)、0.5 で低く (遅く)") float pitch = 1;
    RM_PROPERTY(Edit, Label="ループ", Tooltip="終わったら始め (音の取り込みのループの点) へ戻って鳴り続けます") bool loop = false;
    RM_PROPERTY(Edit, Label="始めから鳴らす", Tooltip="Play が始まったとき (シーンが切り替わって来たとき・エンティティが有効になったとき) に鳴らします。外すとスクリプトの rm::AudioSource::Play で鳴らします") bool playOnStart = true;
    RM_PROPERTY(Edit, Label="鳴らす先") AudioBus bus = AudioBus::Effects;
    // ミキサーのバスの id (docs/AUDIO_MIXER.md。インスペクターはミキサーのバスの名前から選ぶ)。空: 鳴らす先が BGM なら
    // "music"、効果音なら "effects"。ミキサーに無い id: 全体へ。
    RM_PROPERTY() std::string mixerBus;
    RM_PROPERTY(Edit, Label="ピッチのゆらぎ (半音)", Min=0, Max=12, Step=0.1, Tooltip="鳴らすたびにピッチをこの幅 (半音) でばらつかせます (足音・打撃音のくり返しを自然に)。0: いつも同じ") float pitchRandom = 0;
    RM_PROPERTY(Edit, Label="フェード (秒)", Min=0, Max=30, Step=0.1, Tooltip="鳴り始めと止めるときに、この秒数をかけて大きく・小さくします。BGM では前の BGM とのクロスフェードの長さ") float fade = 0;
    RM_PROPERTY(Edit, Label="距離で小さくする", Tooltip="エンティティの位置から聞こえ、ゲームのカメラから離れるほど小さく、左右にも分かれて聞こえます") bool spatial = false;
    RM_PROPERTY(Edit, Label="そのままの大きさの距離", Min=0, Step=0.1, Tooltip="カメラからこの距離までは小さくなりません") float minDistance = 1;
    RM_PROPERTY(Edit, Label="聞こえなくなる距離", Min=0, Step=0.1, Tooltip="カメラからこの距離で音が 0 になります") float maxDistance = 30;
    // --- 段階 ② (docs/AUDIO_MIXER.md 8 章。audio/runtime/Spatial.h) ---
    RM_PROPERTY(Edit, Label="小さくなり方", Tooltip="離れるにつれてどう小さくなるか。現実: 近い所で急に・遠くでゆっくり。自分で描く: 下の曲線", ShowIf="spatial") audio::Rolloff rolloff = audio::Rolloff::Inverse;
    // 自分で描く曲線 (小さくなり方が「自分で描く」。インスペクターの曲線の欄で描く。空: 現実と同じ)。
    RM_PROPERTY() std::vector<audio::CurvePoint> curve;
    RM_PROPERTY(Edit, Label="遠くでこもる", Min=0, Max=1, Step=0.01, Tooltip="遠いほど高い音が消えて、こもって聞こえます (空気が高い音を吸う)。0: こもらない", ShowIf="spatial") float airAbsorption = 0.5f;
    RM_PROPERTY(Edit, Label="ドップラー効果", Tooltip="近づく音は高く、離れる音は低く聞こえます (救急車のサイレン)。音源やカメラが速く動くときに", ShowIf="spatial") bool doppler = false;
    RM_PROPERTY(Edit, Label="ドップラーの強さ", Min=0, Max=10, Step=0.1, Tooltip="1 が現実の強さ。大きいほど、遅い動きでも高さが変わります", ShowIf="spatial&doppler") float dopplerScale = 1;
    RM_PROPERTY(Edit, Label="壁でこもる", Tooltip="カメラとの間にコライダーがあると、小さく・こもって聞こえます (物理の光線。コライダーの「音を通す強さ」で通り具合が変わります)", ShowIf="spatial") bool occlusion = false;
    RM_PROPERTY(Edit, Label="壁の向こうの大きさ", Min=0, Max=1, Step=0.01, Tooltip="間がすっかりふさがれたときの大きさ (1 がそのまま)", ShowIf="spatial&occlusion") float wallVolume = 0.35f;
    // 段階 ③ (docs/AUDIO_MIXER.md 9 章): ヘッドホンで上下・前後からも聞こえる (HRTF)。掛かるのはゲームの設定の「立体音響」が
    // 使うときで、近い (大きく聞こえる) 順に「同時に掛ける数」まで。ほかは左右に振るだけ。
    RM_PROPERTY(Edit, Label="立体音響", Tooltip="ヘッドホンで、左右だけでなく上下・前後からも聞こえます (HRTF)。ゲームの設定の「立体音響」が使うときだけ。大きく聞こえる順に「同時に掛ける数」まで", ShowIf="spatial") bool hrtf = true;
};

}  // namespace rm::game_x_audio
