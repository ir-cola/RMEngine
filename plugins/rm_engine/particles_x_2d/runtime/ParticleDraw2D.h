#pragma once
// パーティクル × 2D - 2D の絵 (ゲーム制作 × 2D の WorldDrawer2D) に出すパーティクル (設計 docs/ANIMATION_PARTICLES.md 3-5)。
//
//   動かす    3D の絵と同じ ParticleRunner (どれを動かすか・スクリプトの頼み・エフェクトの読み直し・当たる形)。
//             Transform 2D の物を平面 z = 0 に置いて動かす (ParticleView2D.h)
//   前後      スプライトと同じ鍵 (Transform 2D の並び順、部品の「並び順 (2D)」、階層の順) で、スプライトの間に
//             入る (2026-12-14 ユーザー)
//   描く      粒は Direct3D で描くので、その場所で Direct2D を区切り (Flush)、透明な絵 (ParticleCanvas2D) に
//             描いて、それを重ねる。重ね方は乗算済みのアルファ: 「足して光らせる」粒はアルファ 0 の光として足され、
//             「普通に重ねる」粒は下のスプライトを覆う

#include "rm_engine/game_x_2d/runtime/World2D.h"
#include "rm_engine/particles/runtime/ParticlePlayer.h"

#include <d2d1_1.h>
#include <d3d11.h>
#include <wrl/client.h>

#include <memory>
#include <span>

namespace rm::particles_x_2d {

std::unique_ptr<game_x_2d::WorldDrawer2D> CreateParticleDraw2D();

// 2D の絵に重ねる、粒の透明な絵 (ビューポートと同じピクセル数)。1 枚を順に使い回す: 描く前に Direct2D を
// Flush して、前に重ねた分を先に描き終えさせる。GPU のデバイスが変わったら作り直す。
class ParticleCanvas2D {
public:
    // `players` を、`camera` から見て `dc` の `viewport` (今の変換での DIP) に描いて重ねる。
    void Paint(ID2D1DeviceContext* dc, platform::Gfx& gfx, const space2d::ScreenRect& viewport, const space2d::Camera2D& camera,
               std::span<particles::EffectPlayer* const> players, const particles::EffectPlayer::ImageLookup& images);

private:
    bool Ready(ID2D1DeviceContext* dc, platform::Gfx& gfx, uint32_t width, uint32_t height, float dpi);
    Microsoft::WRL::ComPtr<ID3D11Texture2D> texture_;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> target_;
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> bitmap_;
    uint32_t width_ = 0, height_ = 0;
    float dpi_ = 0;
    uint64_t generation_ = 0;
    bool failed_ = false;  // 作れなかった (1 度だけ知らせる)
};

}  // namespace rm::particles_x_2d
