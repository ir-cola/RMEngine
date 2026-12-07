#pragma once
// 3D 空間 - 絵の仕上げ 段階 4: AO (すき間の影。docs/POST_EFFECTS.md 段階 4)。不透明な物の深度を先に 1 サンプルの
// 深度の絵へ描き (呼ぶ側: BeginDepth の後に深度だけ描く)、そこから半分の大きさで AO を作ってぼかす (Compute)。
// レンダラーのモデルと地形のシェーダーが、その絵を読んで**環境光にだけ**掛ける (光の当たる所は暗くならない)。
//
//   深度        D32 (R32_TYPELESS。書くときは D32_FLOAT、読むときは R32_FLOAT)。場面と同じ大きさ
//   AO          R16G16_FLOAT (半分の大きさ)。r: 遮られていない割合 (1: 遮られない)、g: 目からの距離 (ぼかしが段差を越えない)
//   作り方      各点の向き (深度の隣との差から) のまわりに 12 か所を読み、手前の面がどれだけ覆うか (Alchemy AO の形)。
//               点ごとに回して (Interleaved Gradient Noise)、横と縦に 7 か所ずつ、距離が近いものだけでぼかす
//
// Renderer が 1 つずつ持つ。シェーダーは最初に使うときコンパイルする。

#include "rm_engine/space3d/runtime/Transform.h"

#include <d3d11.h>
#include <wrl/client.h>

#include <string>

namespace rm::space3d {

// AO のシェーダーの HLSL 全体。入口: FullVS (vs_4_0)、AoPS・AoBlurPS (ps_4_0)。テストがコンパイルを確かめる。
std::string AoShaderText();

class AmbientOcclusion {
public:
    // 深度の絵 (width x height) を用意して消し、描き先にする (描く色は無し。ビューポートも)。false: 作れない (*error)。
    bool BeginDepth(ID3D11Device* device, ID3D11DeviceContext* ctx, uint32_t width, uint32_t height, std::string* error);
    struct Input {
        Mat4 projection;      // 目 -> クリップ (RenderFrame::projection)
        float radius = 0.5f;  // 調べる半径 (ワールドの長さ)
        float intensity = 1;  // 強さ (遮られていない割合を この数で累乗)
    };
    // BeginDepth で描いた深度から AO を作る。返す: AO の絵 (半分の大きさ) を読む口。作れない: null (*error)。
    // 終わったとき、描き先・ビューポート・シェーダー (GS は外す)・入力レイアウト・PS の定数バッファー b0・t0..t1・
    // 混ぜ方 (ブレンド: 既定)・深度の比べ方・ラスタライザーは変わっている (呼ぶ側が戻す)。
    ID3D11ShaderResourceView* Compute(ID3D11Device* device, ID3D11DeviceContext* ctx, const Input& in, std::string* error);
    uint32_t AoWidth() const { return aoWidth_; }
    uint32_t AoHeight() const { return aoHeight_; }

private:
    template <class T>
    using Ptr = Microsoft::WRL::ComPtr<T>;
    bool EnsurePrograms(ID3D11Device* device, std::string* error);

    ID3D11Device* device_ = nullptr;
    uint32_t width_ = 0, height_ = 0, aoWidth_ = 0, aoHeight_ = 0;
    Ptr<ID3D11Texture2D> depth_;
    Ptr<ID3D11DepthStencilView> depthTarget_;
    Ptr<ID3D11ShaderResourceView> depthView_;
    Ptr<ID3D11Texture2D> ao_[2];  // 0: 作った AO と、縦にぼかした結果。1: 横にぼかした途中
    Ptr<ID3D11RenderTargetView> aoTarget_[2];
    Ptr<ID3D11ShaderResourceView> aoView_[2];
    Ptr<ID3D11VertexShader> vs_;
    Ptr<ID3D11PixelShader> aoPs_, blurPs_;
    Ptr<ID3D11Buffer> constants_;
    bool failed_ = false;  // シェーダーが作れなかった (このデバイスでは二度と試さない)
};

}  // namespace rm::space3d
