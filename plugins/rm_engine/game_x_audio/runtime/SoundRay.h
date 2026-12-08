#pragma once
// ゲーム制作 × 音 - 壁を調べる口 (docs/AUDIO_MIXER.md 8 章。段階 ②)。ゲーム制作 × 音 は物理を知らない: 寄せられた
// 答え手 (つなぎ 音 × 物理: PhysicsWorld::Raycast と、コライダーの「音を通す強さ」) の最初の物に尋ねる。誰も答えなければ
// (物理が無い)、音源の「壁でこもる」は何もしない。
//
//   static const game_x_audio::SoundRayInfo kRay{&PassAlong};
//   registry.Contribute(game_x_audio::kSoundRayPoint, kRay);

#include "base/Math.h"
#include "rm_engine/game_production/runtime/Scene.h"

namespace rm::game_x_audio {

// RuntimeRegistry の口: 項目は SoundRayInfo (static)。
inline constexpr char kSoundRayPoint[] = "rm_engine.game_x_audio.sound_ray";

struct SoundRayInfo {
    // `from` から `to` までの線分を音が通る割合 (0: ふさがれた .. 1: 何も無い)。途中のコライダーの「音を通す強さ」を
    // 掛け合わせる (トリガーは見ない)。エンティティ `ignore` (音源自身。0: なし) には当たらない。聞く人 `listener` (ゲームの
    // カメラ。0: なし) とその親たち (一人称のカメラを持つプレイヤーの体) も見ない。物理がまだ無い: 1。
    float (*pass)(game_production::Scene& scene, Vec3 from, Vec3 to, int ignore, int listener) = nullptr;
};

}  // namespace rm::game_x_audio
