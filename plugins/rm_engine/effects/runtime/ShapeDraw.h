#pragma once
// エフェクト - 板と輪を Direct3D 11 で描く (docs/EFFECTS.md 2-5)。形 (三角形) は EffectShapes が作り、ここは
// 頂点を GPU に上げてシェーダー 1 本で描くだけ。絵の無い板の形 (丸・輪の線・光の十字 …) と輪の縁のぼかしはシェーダーで。
// 色は画面の色 (sRGB) を線形の光に直して、3D の HDR の絵に描く (パーティクルと同じ)。
//
// 持ち主 (3D の絵の描き手・タブのプレビュー) が 1 つずつ持つ。GPU の物はデバイスが変わったら作り直す (Draw がデバイスを見る)。

#include "base/Math.h"
#include "base/Ref.h"
#include "rm_engine/effects/runtime/EffectShapes.h"

#include <d3d11.h>
#include <wrl/client.h>

#include <functional>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace rm::effects {

// 描くときのカメラ。
struct ShapeView {
    float viewProj[16];  // 列優先: mul(ViewProj, v) (パーティクルの ViewConstants と同じ)
    Vec3 right, up;      // ワールドでのカメラの右と上
};

class ShapeRenderer {
public:
    ShapeRenderer();
    ~ShapeRenderer();
    ShapeRenderer(const ShapeRenderer&) = delete;
    ShapeRenderer& operator=(const ShapeRenderer&) = delete;

    // 絵 (AssetRef) の GPU の絵 (null: 無い - 絵の無い形で描く)。
    using ImageLookup = std::function<ID3D11ShaderResourceView*(const AssetRef&)>;
    // `shapes` を並びの順に描く。呼ぶ側が絵のレンダーターゲットと深度を結んである (ExtraDraw の中)。
    void Draw(ID3D11DeviceContext* ctx, std::span<const ShapeState> shapes, const ShapeView& view, const ImageLookup& images = {});
    // 前に呼んでからうまくいかなかったこと (シェーダーを作れない: コンソール用の日本語。1 度だけ)。
    std::vector<std::string> TakeProblems();

private:
    struct Gpu;
    std::unique_ptr<Gpu> gpu_;
    std::vector<ShapeVertex> vertices_;
    std::vector<std::string> problems_;
    bool told_ = false;
};

// 板と輪のシェーダー (HLSL。テストがコンパイルを確かめる)。
std::string_view ShapeShaderHlsl();

}  // namespace rm::effects
