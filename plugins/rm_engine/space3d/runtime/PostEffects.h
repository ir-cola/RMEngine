#pragma once
// 3D 空間 - 絵の仕上げ (ポストエフェクト。docs/POST_EFFECTS.md 5 章): レンダラーが場面を描いた HDR の絵
// (R16G16B16A16_FLOAT。線形の光。MSAA のこともある) から、8 ビットの描き先 (同じサンプル数) を作る。
//
//   自動露出   HDR を 1 サンプルにした絵の log の明るさを 128 x 128 に描き、ミップマップで平均し、前の
//              フレームの EV (1 x 1 の絵。このオブジェクトが覚える) から近づける (PostMath.h の AdaptEv)
//   ブルーム   1 サンプルの HDR を 1/2, 1/4 ... と縮め (最初の段で露出を掛けてしきい値: PostMath.h の BloomPart。13 か所を
//              読む縮め方)、戻りながら 3 x 3 のテントで広げて「広がり」の割合で混ぜる (BloomLevels 段。R11G11B10_FLOAT)
//   仕上げ     各サンプルに露出を掛け、ブルームを足し、色の調整 (PostMath.h の Grade) をしてトーンマップし (ToneMap)、
//              ビネット (VignetteAmount) と色の表 (LUT。3D の絵 R32G32B32A32_FLOAT。画面の色で引く) を掛け、平均して
//              sRGB で書く (サンプルごとに丸めるので、明るい物のふちがギザギザにならない)
//   被写界深度 (使うとき) 場面の深度から、ピントからどれだけ外れているか (PostMath.h の DofAmount) を出し、半分の大きさの
//              HDR を、外れた点だけを集める円のぼかし (24 か所) でぼかす。仕上げで、外れた点ほどぼかした色に置き換える
//   動きのブレ (使うとき) 各点の深度から世界の場所を戻し、前のフレームのカメラで映した場所との差 (画面の動き) に沿って
//              1 サンプルの HDR を 8 か所読んで平均する (カメラの動きだけ。物ごとの動きは見ない)
//   速度の絵   (TAA・動きのブレのとき。Velocity.h) BeginVelocity が、場面の深度からカメラの動きを絵全体に書く (R16G16_FLOAT。
//              場面と同じサンプル数)。そのあとレンダラーが動いた物を上に描く。Run がそれを読む
//   FXAA       (使うとき) 仕上げを 1 サンプルの 8 ビットの絵に書き、その明るさのふちを探してなめらかにしてから描き先へ
//              (FXAA 3.11 の形。ふちに沿って最大 12 歩探す)
//
// Renderer が 1 つずつ持つ (自動露出の慣れはレンダラーごと)。シェーダーはデバイスとサンプル数ごとに 1 回
// コンパイルし、そのデバイスの全部で共有する。

#include "rm_engine/space3d/runtime/PostMath.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <d3d11.h>
#include <wrl/client.h>

#include <memory>
#include <string>

namespace rm::space3d {

// 仕上げのシェーダーの HLSL 全体 (`samples`: HDR の絵のサンプル数。1 か 2 以上)。テストがコンパイルを確かめる。
// 入口: FullVS (vs_4_0)、FinishPS・LumPS・AdaptPS・BloomDownPS・BloomUpPS・FxaaPS・DofDownPS・DofBlurPS (ps_4_0)。
// (動きのブレは FinishPS の中)
std::string PostShaderText(unsigned samples);

class PostEffects {
public:
    struct Input {
        ID3D11Texture2D* hdr = nullptr;            // 場面の絵 (R16G16B16A16_FLOAT)
        ID3D11ShaderResourceView* hdrView = nullptr;  // ... を読む口 (samples > 1: Texture2DMS)
        unsigned samples = 1;
        uint32_t width = 0, height = 0;
        ID3D11RenderTargetView* target = nullptr;  // 8 ビットの描き先 (B8G8R8A8。同じサンプル数・大きさ)
        const PostSettings* settings = nullptr;    // null: 仕上げなし (露出 0・切る)
        float dt = 0;                              // 前のフレームからの秒 (0 以下: 自動露出はすぐ合わせる)
        ID3D11ShaderResourceView* depthView = nullptr;  // 場面の深度 (同じサンプル数。null: 被写界深度は使えない)
        Mat4 projection;                                 // 目 -> クリップ (場面を描いたもの。TAA のときは揺らしたもの。深度から距離を戻す)
        Mat4 view;                                       // ワールド -> 目 (動きのブレ: 前のフレームと比べる)
        Mat4 cleanProjection;                            // 目 -> クリップの揺らしなし (速度。TAA でなければ projection と同じ)
        ID3D11ShaderResourceView* velocityView = nullptr;  // (BeginVelocity が入れる。呼ぶ側は入れない)
    };
    // 仕上げて `target` に書く。できない (シェーダーや絵が作れない) とき false と *error (`target` はそのまま)。
    // 終わったとき、描き先・ビューポート・シェーダー・ブレンド・ラスタライザーは変わっている (呼ぶ側が戻す)。
    bool Run(ID3D11Device* device, ID3D11DeviceContext* ctx, const Input& in, std::string* error);
    // 速度の絵 (Velocity.h): 用意して、場面の深度 (in.depthView) からカメラの動きを絵全体に書き、動いた物を上に描くための
    // 描き先 (場面と同じサンプル数・大きさ) を返す。この後の Run が読む。できない (深度を読めない・絵を作れない): null と *error。
    // 終わったとき、描き先・ビューポート・シェーダーは変わっている (呼ぶ側が戻す)。
    ID3D11RenderTargetView* BeginVelocity(ID3D11Device* device, ID3D11DeviceContext* ctx, const Input& in, std::string* error);
    // 前のフレームのカメラ (ワールド -> クリップ。揺らしなし)。無い (最初のフレーム・Forget の後): null。
    const Mat4* PreviousViewProj() const { return hasPrevious_ ? &previousViewProj_ : nullptr; }
    // 自動露出の慣れと、前のフレームのカメラを忘れる (次は、すぐ合わせる・ブレない)。
    void Forget() {
        history_ = false;
        hasPrevious_ = false;
    }

    struct Programs;

private:
    template <class T>
    using Ptr = Microsoft::WRL::ComPtr<T>;
    bool Ensure(ID3D11Device* device, const Input& in, std::string* error);

    std::shared_ptr<Programs> programs_;
    unsigned programsSamples_ = 0;  // programs_ を作ったサンプル数 (MSAA を切り替えると変わる)
    ID3D11Device* device_ = nullptr;
    uint32_t width_ = 0, height_ = 0;
    // 1 サンプルにした HDR (MSAA のとき。自動露出が読む)。
    Ptr<ID3D11Texture2D> resolved_;
    Ptr<ID3D11ShaderResourceView> resolvedView_;
    // log の明るさ (R16_FLOAT、ミップマップ付き) と、EV (R32_FLOAT 1 x 1 を 2 枚: 前と今)。
    Ptr<ID3D11Texture2D> lum_;
    Ptr<ID3D11RenderTargetView> lumTarget_;
    Ptr<ID3D11ShaderResourceView> lumView_;
    Ptr<ID3D11Texture2D> ev_[2];
    Ptr<ID3D11RenderTargetView> evTarget_[2];
    Ptr<ID3D11ShaderResourceView> evView_[2];
    int evNow_ = 0;
    // ブルームの段 (1/2 から。R11G11B10_FLOAT)。bloomWidth_ / bloomHeight_: 作ったときの絵の大きさ。
    Ptr<ID3D11Texture2D> bloom_[kBloomLevels];
    Ptr<ID3D11RenderTargetView> bloomTarget_[kBloomLevels];
    Ptr<ID3D11ShaderResourceView> bloomView_[kBloomLevels];
    uint32_t bloomLevels_ = 0, bloomWidth_ = 0, bloomHeight_ = 0;
    // FXAA の前の仕上げ (1 サンプル、R8G8B8A8_UNORM。sRGB の値)。
    Ptr<ID3D11Texture2D> ldr_;
    Ptr<ID3D11RenderTargetView> ldrTarget_;
    Ptr<ID3D11ShaderResourceView> ldrView_;
    uint32_t ldrWidth_ = 0, ldrHeight_ = 0;
    // 色の表 (今 GPU にあるもの: lut_ の中身)。
    std::shared_ptr<const CubeLut> lut_;
    Ptr<ID3D11ShaderResourceView> lutView_;
    // 被写界深度 (半分の大きさ、R16G16B16A16_FLOAT。0: 縮めた色と a にぼけの割合、1: ぼかした色)。
    Ptr<ID3D11Texture2D> dof_[2];
    Ptr<ID3D11RenderTargetView> dofTarget_[2];
    Ptr<ID3D11ShaderResourceView> dofView_[2];
    uint32_t dofWidth_ = 0, dofHeight_ = 0;  // 作ったときの絵の大きさ
    bool history_ = false;  // ev_[evNow_] に前のフレームの EV がある
    // 速度の絵 (R16G16_FLOAT。場面と同じサンプル数)。velocityNow_: このフレームの分を書いた (Run が読む)。
    Ptr<ID3D11Texture2D> velocity_;
    Ptr<ID3D11RenderTargetView> velocityTarget_;
    Ptr<ID3D11ShaderResourceView> velocityView_;
    uint32_t velocityWidth_ = 0, velocityHeight_ = 0;
    unsigned velocitySamples_ = 0;
    // TAA の絵 (1 サンプルの HDR を 2 枚。今のフレームは taaNow_ に書き、次のフレームはそれを前の絵として読む)。
    Microsoft::WRL::ComPtr<ID3D11Texture2D> taa_[2];
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> taaTarget_[2];
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> taaView_[2];
    uint32_t taaWidth_ = 0, taaHeight_ = 0;
    int taaNow_ = 0;
    bool taaHistory_ = false;  // taaView_[taaNow_] に前のフレームの絵がある
    // 物ごとの動きのブレの四角 (Motion.h の kMotionTile 四方ごとの一番長い動き / そのまわり 3 x 3 の一番長い動き)。
    Microsoft::WRL::ComPtr<ID3D11Texture2D> motionTiles_[2];
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> motionTilesTarget_[2];
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> motionTilesView_[2];
    uint32_t motionTilesWidth_ = 0, motionTilesHeight_ = 0;
    bool velocityNow_ = false;
    // 前のフレームのカメラ (ワールド -> クリップ。揺らしなし。速度の絵・動きのブレ)。Run の最後に今のものにする。
    Mat4 previousViewProj_;
    bool hasPrevious_ = false;
};

}  // namespace rm::space3d
