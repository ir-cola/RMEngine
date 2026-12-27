#pragma once
// 3D 空間 - 描画: Direct3D 11 で 3D の線・光を受ける箱・モデルを、専用の絵 (テクスチャ) に描く。
// 最大 8 個の光 (Lighting.h) と、向きのある光 1 つの影で照らす。エディターはこの絵をパネル
// (シーンビュー) に出し、書き出したゲームも同じやり方で自分のウィンドウに描く。ゲームもエディターも
// 知らない。(空間とその描画は 1 つのプラグイン: どちらか片方だけを使うことはない - 2026-11-05 に決めた。)
//
//   space3d::Renderer r;   r.Init(device, &error);
//   auto robot = r.Upload(meshData, &error);          // 1 回だけ: 形は GPU に残る
//   space3d::RenderFrame f{width, height, view, projection, clearColor, lines, boxes};
//   f.meshes = draws;   f.shadows = true;             // MeshDraw{robot.get(), world, color, ..., materials}
//   ID3D11Texture2D* picture = r.Render(context, f);
//
// 色 (物理ベース。金属 / 粗さは glTF と同じ): 光は線形の光で計算し、各ピクセルの最後に画面の数値
// (sRGB) へ直す。面は、色 (描く色 x 部品の材質の色 x その絵)、金属度と粗さ (x 金属 / 粗さの絵)、
// 法線 (法線マップで曲げる。接線は位置と UV の画面上の変化から作る - 頂点に接線は持たない)、
// 発光 (足す) を持つ。光 1 つごとに、拡散の部分 (Lambert。金属にはない) とハイライト
// (GGX / Smith / Schlick) を出す。空はその両方を少しずつ出す。モデルの部品 (MeshPart) は、
// それぞれの材質 (DrawMaterial: 数値と GPU 上の絵 - UploadTexture) で 1 つずつ描く。色と発光の絵は
// sRGB (GPU が読むときに線形の光へ直す)。金属 / 粗さと法線の絵は数値として読む。選んだものは
// 縁の光 (MeshDraw::highlight) で示し、材質の色は変えない。
// 描く物に渡す色 (MeshDraw::color・Box::color・highlight・線・床の影) は UI と同じく画面の色。
// 材質の色は線形の光 (Mesh.h)。
//
// シェーダーは Renderer3D.cpp に HLSL で書き、レンダラーの起動時にコンパイルする (D3DCompile。
// Windows 10 / 11 なら必ずある)。GPU が対応していれば 4x マルチサンプリングで描く。
//
// 描き先 (docs/POST_EFFECTS.md 5 章): 場面 (空・モデル・プラグインの絵) は HDR の絵 (R16G16B16A16_FLOAT) に
// 線形の光のまま描く (1 より明るくてよい)。そのあと仕上げ (PostEffects.h: 露出とトーンマップ - RenderFrame::post) が
// 8 ビットの絵にし、その上に線 (グリッド・ギズモ・デバッグ線) を画面の色のまま描く。プラグインが描くもの
// (ExtraDraw) も HDR の絵に、線形の光で描くこと。
//
// 速度の絵 (TAA・動きのブレのとき。Velocity.h・Motion.h): 透ける物とプラグインの絵の後に、仕上げがカメラの動きを絵全体に書き、
// 前のフレームから動いた物 (MeshDraw::motionId / Box::motionId で前の置き場所と骨を覚えている物。番号はレンダラーごとに覚える)
// と揺れる草の束をもう 1 度描いて上書きする。TAA のときは、場面 (空・物・プラグインの絵) を射影を少しずらして描き
// (Motion.h の TaaJitter)、線・overlays・デバッグ線はずらさない。
//
// 影: シャドウマップ - 影を落とすものを、まず光から見た深度の絵に描く (Lighting.h: 太陽の 1 枚は
// 影を落とすものに合わせるか、視点に沿ったカスケードにする。スポットは 1 枚、点光源は 6 枚)。
// 各ピクセルは、その絵を見て、自分と光の間に何かあるかを調べる。3 x 3 か所を、GPU の比較フィルター
// (PCF: ふちがやわらかい) で見る。
// 床 (y = 0) は見えない面で、落ちてきた影だけを映す。
//
// CPU のコスト (tools/bench3d): 同じメッシュ・部品・絵の描画は 1 回のインスタンス描画にまとめる
// (DrawOrder.h が並べ替える: シェーダー、絵、メッシュの順)。シャドウマップは、それぞれ自分の視界
// (光の、カスケードの: Frustum) で調べ、中身が変わったときだけ描き直す。動くもの
// (Box / MeshDraw::moving) があるマップは、動かないものの層を残しておき、動くものだけを描く前に
// それを敷き戻す。
//
// 骨のあるモデル (GPU スキニング。docs/ANIMATION.md 3-4): MeshData::skin があるメッシュは、Upload が
// 2 本目の頂点バッファ (スロット 2: 頂点ごとの骨 4 本 R16G16B16A16_UINT + ウェイト R16G16B16A16_UNORM、
// 16 バイト) も作る (GpuMesh::skinned)。描く側はスキンの行列 (骨の行列 x 逆バインド行列。モデルの空間)
// を MeshDraw::bones に渡す - 計算するのは呼ぶ側 (animation3d)。フレームの全部の骨の行列は 1 つの
// Buffer<float4> bones (t10。things と同じ作り) に 1 回書き、描画ごとのデータ DRAW (スロット 1。uint4)
// の z がその描画の最初の行を指す。だから同じメッシュを違う姿勢で描いても 1 回のインスタンス描画に
// まとまる。頂点シェーダーは SkinnedMeshVS / SkinnedShadowVS (ピクセルシェーダーは同じ)。式は
// Skinning.h (CPU の同じもの)。
//   - bones が空: 休みの姿勢 (骨はあるがアニメーターが無いモデルも、そのまま出る)。骨の数と違う数:
//     休みの姿勢で描き、Stats::wrongBoneCounts に数える (落ちない)。
//   - 見えるかの判定: 骨ごとの箱 (GpuMesh::boneBoxes) を今のスキンの行列で動かした和 (SkinnedBounds)。
//   - 影の地図の使い回し: MeshDraw::poseVersion を見る (MeshDraw のコメント)。
//   - 向きの地図の形 (MapShape) は骨の行列を持たない: 骨のあるメッシュでも休みの姿勢で入る。
//   - 1 回の描画の骨は kMaxBones (Skeleton.h) 本まで (Upload が確かめる)。1 フレームの合計に上限は
//     無い (メモリーだけ)。Stats::skinnedDraws / bonesUploaded に数える。

#include "base/Math.h"
#include "platform/Image.h"
#include "rm_engine/space3d/runtime/AmbientOcclusion.h"
#include "rm_engine/space3d/runtime/DrawOrder.h"
#include "rm_engine/space3d/runtime/Impostor.h"
#include "rm_engine/space3d/runtime/Lighting.h"
#include "rm_engine/space3d/runtime/MaterialShader.h"
#include "rm_engine/space3d/runtime/Mesh.h"
#include "rm_engine/space3d/runtime/MeshLod.h"
#include "rm_engine/space3d/runtime/Motion.h"
#include "rm_engine/space3d/runtime/PostEffects.h"
#include "rm_engine/space3d/runtime/Primitives.h"
#include "rm_engine/space3d/runtime/Reflections.h"
#include "rm_engine/space3d/runtime/Skeleton.h"
#include "rm_engine/space3d/runtime/Skinning.h"
#include "rm_engine/space3d/runtime/SkyShader.h"
#include "rm_engine/space3d/runtime/TexturePixels.h"
#include "rm_engine/space3d/runtime/TextureSampling.h"
#include "rm_engine/space3d/runtime/Toon.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <d3d11.h>
#include <wrl/client.h>

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace rm::space3d {

struct LineVertex {
    Vec3 position;
    Color color;  // アルファで混ぜる (薄れていくグリッド)
};

// 原点中心の単位立方体 (-0.5 .. 0.5) を `world` で置き、1 方向から光を当てる。
struct Box {
    Mat4 world;
    Color color;
    bool castShadow = true;
    // 最近動いた (ドラッグした・Play で動いた): 動かないものの残した層の上に、シャドウマップへ描く。
    // ただのヒント - 付けなくても動くものは正しく描かれる。その物が入るマップが、全部描き直される
    // だけ。
    bool moving = false;
    // 動きを覚える番号 (速度の絵: 前のフレームと同じ物に同じ番号。0 でない)。0: 覚えない (動かない物として扱う)。
    uint64_t motionId = 0;
};

// モデルの形が GPU にあるもの (Renderer::Upload)。描く側が持っておく。持っている間だけ生きる
// (フレームの合間にレンダラーは要らない)。
class GpuMesh {
public:
    uint64_t serial = 0;              // 2 つのメッシュで同じになることはない (シャドウマップの中身はこれで見分ける)
    Vec3 min{0, 0, 0}, max{0, 0, 0};  // モデル自身の空間での範囲
    uint32_t indexCount = 0;
    std::vector<MeshPart> parts;      // 材質ごとに 1 つずつ描く (最低 1 つ)
    std::vector<Vec3> partCenters;    // 各部品の範囲の真ん中 (透ける部品はこれで並べる)
    // 骨のあるメッシュ (MeshData::skin): 骨で動く (2 本目の頂点バッファがある)。MeshDraw::bones は
    // boneCount 個。boneBoxes: 骨ごとの、その骨が動かす頂点の箱 (Skinning.h。見えるかの判定)。
    // min / max はバインドしたときの形の範囲。
    bool skinned = false;
    uint32_t boneCount = 0;
    std::vector<BoneBox> boneBoxes;
    // ブレンドシェイプ (MeshData::morphs): 形の数と、形ごとの一番大きな差の長さ (見えるかの判定を広げる)。
    uint32_t morphCount = 0;
    std::vector<float> morphReach;
    uint32_t vertexCount = 0;
    // 自動の LOD (MeshData::lods。docs/LOD.md): 段 1.. ごと。インデックスは段 0 の後ろに続く (頂点は同じ: 骨・形の変形はそのまま)。
    // parts は段 0 の parts と同じ数・同じ並び・同じ材質 (減らして無くなった部品は indexCount 0)。
    struct Lod {
        uint32_t firstIndex = 0, indexCount = 0;  // その段の三角形全部 (影の地図は 1 回で描く)
        std::vector<MeshPart> parts;
        float screenSize = 0;  // 画面での大きさがこれより小さいとこの段 (MeshLod::screenSize)
    };
    std::vector<Lod> lods;
    float lodCull = 0;  // 画面での大きさがこれより小さいと描かない (0: 消さない)
    // 段 `lod` の部品 (段 0・無い段: parts)。
    const std::vector<MeshPart>& PartsOf(int lod) const {
        return lod <= 0 || lods.empty() ? parts : lods[static_cast<size_t>(std::min<int>(lod, static_cast<int>(lods.size())) - 1)].parts;
    }
    // 段 `lod` の三角形全部の範囲 (最初のインデックス, 数)。
    std::pair<uint32_t, uint32_t> RangeOf(int lod) const {
        if (lod <= 0 || lods.empty()) return {0, indexCount};
        const Lod& l = lods[static_cast<size_t>(std::min<int>(lod, static_cast<int>(lods.size())) - 1)];
        return {l.firstIndex, l.indexCount};
    }

private:
    friend class Renderer;
    Microsoft::WRL::ComPtr<ID3D11Buffer> vertices, indices;
    Microsoft::WRL::ComPtr<ID3D11Buffer> skin;  // スロット 2 (skinned のときだけ): SkinVertex (16 バイト / 頂点)
    // スロット 3: アニメ塗りの輪郭線の法線 (Toon.h の OutlineNormals: float 3 / 頂点)。角で頂点が分かれたメッシュだけ (無い: 頂点の法線)。
    Microsoft::WRL::ComPtr<ID3D11Buffer> outline;
    // ブレンドシェイプとスキニング: 頂点 (vertices)・骨のウェイト (skin) を Compute Shader が読む口・形の差・形ごとの範囲。
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> vertexView, skinView, morphView;
    Microsoft::WRL::ComPtr<ID3D11Buffer> morphDeltas;
    struct MorphRange {
        uint32_t first = 0, count = 0, offset = 0;
    };
    std::vector<MorphRange> morphRanges;
};

// GPU 上の絵 (Renderer::UploadTexture)。
class GpuTexture {
public:
    uint32_t width = 0, height = 0;  // 絵の大きさ (一番大きいレベル。GPU にあるかどうかは問わない)
    bool srgb = false;  // 色として読む (sRGB -> 線形) か、数値として読む
    TextureSampling sampling;  // フィルタ・端の扱い・ストリーミング: 画像の取り込みの設定
    uint32_t levels = 0;       // ミップマップの数 (1: なし)
    mutable size_t bytes = 0;  // 今 GPU にある量。ミップマップ込み (遠くでストリーミングされている間は減る)
    TextureFormat format = TextureFormat::Rgba8;  // 保存の形式 (BC: 圧縮)
    uint64_t madeBy = 0;  // 作った Renderer::Id (別のもの - 作り直した GPU - では使えない)
    // ストリーミング: 今 GPU にある最初のレベル (0: 全部)。
    uint32_t TopLevel() const { return stream_ ? stream_->top : 0; }

private:
    friend class Renderer;
    mutable Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view;
    // ミップマップ・ストリーミング (レンダラーのもの。描画スレッドで動く): 全レベルをここに持ち、
    // GPU には一番上 .. 最後のレベルを置く。`want`: 最近の描画が求めた一番細かいレベル。時刻は `wantAt`。
    struct Stream {
        std::shared_ptr<const TexturePixels> pixels;
        uint32_t top = 0;
        uint32_t want = 0;
        double wantAt = -1e9;
    };
    mutable std::unique_ptr<Stream> stream_;
};

// モデルの材質 1 つの塗り方 (GPU 上の MeshMaterial。絵が null なら数値だけ)。
// 絵は共有される: 材質は、描かれている間は自分の絵を生かしておく。その間にキャッシュが
// ファイルを読み直して古い絵を手放しても同じ。
using TextureRef = std::shared_ptr<const GpuTexture>;
// 材質のシェーダー (.rmshader: MaterialShader.h) が GPU にあるもの (Renderer::MakeMaterial)。Renderer3D.cpp。
struct MaterialProgram;
// 材質のシェーダーで描くための物 (DrawMaterial::shader)。program が null: エンジンの塗り (今までどおり)。
// 草の束 (BundleDraw) と地形の層 (TerrainLook) の材質では使わない (いつもエンジンの塗り)。
struct MaterialShaderDraw {
    std::shared_ptr<const MaterialProgram> program;
    std::vector<std::array<float, 4>> values;                  // 数の欄 (PackMaterialValues。kMaterialShaderValues まで)
    std::array<TextureRef, kMaterialShaderTextures> textures;  // 絵の欄 (書いた順。null: 無い - 0 として読む)
};

struct DrawMaterial {
    Color color{1, 1, 1, 1};  // 線形の光
    TextureRef texture;       // 色 (sRGB)
    AlphaMode alpha = AlphaMode::Opaque;
    float alphaCutoff = 0.5f;  // Mask: これより小さいと描かない
    float metallic = 0.f, roughness = 0.8f;
    TextureRef metalRough;  // 青: 金属、緑: 粗さ
    TextureRef normal;      // 接線空間
    float normalScale = 1.f;
    Color emissive{0, 0, 0, 1};  // 線形の光。1 より大きくてもよい
    TextureRef emission;         // sRGB
    // 絵を貼る UV の変え方 (全部の絵に同じ): 絵の uv = 頂点の uv x uvScale + uvOffset
    // (ゲーム制作 × 3D のマテリアルの「絵の繰り返し」「絵のずらし」。モデルの材質は 1 / 0 のまま)。
    Vec2 uvScale{1, 1};
    Vec2 uvOffset{0, 0};
    MaterialShaderDraw shader;  // 材質のシェーダー (無い: エンジンの塗り)
    ToonLook toon;              // 塗り方がアニメ塗り (toon.on) のときの数 (Toon.h。草の束・地形の層では使わない)
};
// 1 つの材質がフレームの数値 (Renderer の things_) で使う float4 の数 (AddMaterial とシェーダーの LoadLook / LoadToon):
// 面の数 (kSurfaceFloat4s: 色・絵の印・金属 / ラフネス・発光・絵の繰り返し) とアニメ塗りの数 (kToonFloat4s)。
// 材質のシェーダーのある材質は、その後ろに数の欄 (MaterialShaderDraw::values) が続く。地形の層は面の数だけ。
inline constexpr uint32_t kSurfaceFloat4s = 5;
inline constexpr uint32_t kMaterialFloat4s = kSurfaceFloat4s + kToonFloat4s;

// 地形の絵 (Renderer::MakeTerrainMaps。docs/TERRAIN.md 5-4・段階 10 とその残り「区画ごとの絵」): 点ごとの 16 ビットの高さ
// (R16_UNORM。0 が高さの下、65535 が上)・穴 (R8。穴のある地形だけ)・塗り分けの重み (RGBA 8 ビット 2 枚: 1 枚目の rgba が
// 層 0..3、2 枚目が 4..7 の重み。0..255。合計 255)。地形全体の粗い絵 (stride 点おき。stride 1 = 全部の点) と、区画の絵
// (区画 1 つ = kTerrainPagePoints 四方の点をテクスチャの配列の 1 枚に。カメラの近くの区画だけ) と、区画の表 (区画ごとに
// 配列の番号 + 1。0: 無い) を持つ (分け方は terrain の TerrainMaps.h)。シェーダーは区画の絵があればそれを、無ければ粗い絵を
// 線形に読む。メッシュの UV (0..1) の端と端が地形の端の点 (UV 0 = 点 0、UV 1 = 点の数 - 1: 頂点の点と同じ所)。書き直すときは
// Write* と SetPage に渡し、次の Render が UpdateSubresource でその分だけ GPU に送る。UI のスレッドだけで使う。
inline constexpr uint32_t kTerrainPagePoints = 65;  // 区画の絵の 1 辺 (区画の 64 マス + 1: 東と北のとなりの端の点も)
struct TerrainMapsSize {
    uint32_t width = 0, height = 0;  // 地形の点の数
    uint32_t stride = 1;             // 粗い絵の点の間 (地形の点の数 - 1 を割り切ること)
    uint32_t pages = 0;              // 区画の絵の数 (0: 使わない)
    bool holes = false;              // 穴の絵を持つ
};
class GpuTerrainMaps {
public:
    static constexpr uint32_t kNoPage = 0xFFFFFFFFu;
    TerrainMapsSize size;
    uint32_t coarseWidth = 0, coarseHeight = 0;  // 粗い絵の点の数
    uint32_t chunksX = 0, chunksZ = 0;           // 区画の表の大きさ (地形の区画の数)
    uint64_t madeBy = 0;  // 作った Renderer::Id
    uint64_t madeOn = 0;  // 作った GPU (Renderer::GpuId: 同じデバイスの描き手ならどれでも描ける)
    // 粗い絵の四角 (粗い点 x, y から w x h) を書き直す: heights は w x h 個、holes は w x h バイト (穴の絵が無い: 空)、first /
    // second は w x h x 4 バイト (行ごと)。絵の外にはみ出す・数が合わない四角は捨てる。
    void WriteCoarse(uint32_t x, uint32_t y, uint32_t w, uint32_t h, std::vector<uint16_t> heights, std::vector<uint8_t> holes,
                     std::vector<uint8_t> first, std::vector<uint8_t> second);
    // 区画の絵 `page` (0..pages - 1) の中身 (kTerrainPagePoints 四方。並びは WriteCoarse と同じ)。
    void WritePage(uint32_t page, std::vector<uint16_t> heights, std::vector<uint8_t> holes, std::vector<uint8_t> first, std::vector<uint8_t> second);
    // 区画 (cx, cz) が使う区画の絵 (kNoPage: 無い = 粗い絵を読む)。
    void SetPage(uint32_t cx, uint32_t cz, uint32_t page);
    uint32_t PageOf(uint32_t cx, uint32_t cz) const;
    // まだ GPU に送っていない書き直し (粗い絵の四角・区画の絵。区画の表は数えない)。
    size_t Pending() const { return pending_.size(); }
    // GPU に置いたバイトの数 (粗い絵・区画の絵・区画の表)。
    size_t Bytes() const;

private:
    friend class Renderer;
    // 0: 高さ・1: 穴・2: 重み 1 枚目・3: 重み 2 枚目。粗い絵は Texture2D、区画の絵は Texture2DArray。
    Microsoft::WRL::ComPtr<ID3D11Texture2D> textures_[4], pageTextures_[4], table_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> views_[4], pageViews_[4], tableView_;
    std::vector<uint16_t> tableData_;  // 区画ごとに 区画の絵の番号 + 1 (0: 無い)
    bool tableDirty_ = false;
    struct Box {
        uint32_t x = 0, y = 0, width = 0, height = 0;
        uint32_t page = kNoPage;  // 区画の絵の書き直し (その番号)。kNoPage: 粗い絵の四角
        std::vector<uint16_t> heights;
        std::vector<uint8_t> holes, first, second;
    };
    std::vector<Box> pending_;
};

// 塗り分けの見た目 (MeshDraw::terrain。地形の区画): 重みの絵と、層ごとの材質 (色・金属 / ラフネス・法線・発光の絵と数) と
// 繰り返しの大きさ。ピクセルシェーダー (TerrainPS) は、重みが 0 でない層だけ、その層の絵をワールドの (x, -z) ÷ 繰り返しの
// 大きさ (x 材質の uvScale + uvOffset) で読み、色・金属・ラフネス・法線・発光を重みで混ぜてから、モデルと同じ Surface()
// (天候の濡れ) と Shade() で光を当てる。層の材質のアルファとサンプラーは使わない (いつも不透明・繰り返し・滑らか)。
// `triplanar` の bit の立った層は、急な面 (崖) で横 (X・Z の向き) からも絵を貼り、面の向きで混ぜる (縦に伸びない。
// その層だけ 3 回読む。ほぼ平らな所は上からの 1 回だけ)。
inline constexpr uint32_t kTerrainLayers = 8;
struct TerrainLook {
    std::shared_ptr<GpuTerrainMaps> maps;  // 地形の絵 (重みを読む。null: どこも層 0)
    std::array<DrawMaterial, kTerrainLayers> layers;
    std::array<float, kTerrainLayers> tile{4, 4, 4, 4, 4, 4, 4, 4};  // m (絵 1 枚が地面の何 m 四方)
    uint32_t count = 1;  // 使う層の数 (1..8。これより後の層の重みは 0 として読む)
    uint32_t triplanar = 0;  // 崖で横からも貼る層 (bit k = 層 k)
};
// 草の束 (RenderFrame::bundles。地形の草: docs/TERRAIN.md 5-4) の置き場所 1 つ。束の空間 (BundleDraw::world の前) の場所
// と、Y の回りの向き (ラジアン。上から見て時計回り: x' = cos x + sin z、z' = -sin x + cos z) と大きさと、色の掛け算 (画面の
// 色の rgb。1 本ずつの色のばらつき: 物の色と一緒に材質の色に掛ける。遠い木の板も同じ)。
struct BundlePlace {
    float x = 0, y = 0, z = 0, yaw = 0;
    float scale = 1, r = 1, g = 1, b = 1;
};
// GPU に置いたままの置き場所の列 (Renderer::UploadPlaces。1 回だけ置き、描くときは数だけ言う)。
class GpuPlaces {
public:
    uint32_t count = 0;
    uint64_t madeBy = 0;  // 作った Renderer::Id
    uint64_t madeOn = 0;  // 作った GPU (Renderer::GpuId: 同じデバイスの描き手ならどれでも描ける)

private:
    friend class Renderer;
    Microsoft::WRL::ComPtr<ID3D11Buffer> buffer_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view_;
};
// 草の束 1 つ: 同じメッシュを、置き場所の列の先頭から `count` 本、1 回のインスタンス描画で描く。不透明のパスで、
// 光の当て方はモデルと同じ (MeshPS)。材質のアルファが「ブレンド」でもマスク (切り抜き) として描く。影は落とさない・
// 影の地図と向きの地図には入らない (草)。選べない (縁の光なし)。
struct BundleDraw {
    const GpuMesh* mesh = nullptr;
    const GpuPlaces* places = nullptr;
    uint32_t count = 0;                       // 先頭から何本 (places->count まで)
    Mat4 world;                               // 束の空間 -> ワールド
    Color color{1, 1, 1, 1};                  // 全材質に掛ける
    std::span<const DrawMaterial> materials;  // MeshPart::material で引く
    Vec3 min, max;                            // 束の空間で、全部の草が入る箱 (カメラに映らない束は描かない)
    // 風で揺らす (地形の草の揺れ): 曲げる向き × 強さ (束の空間の x z。0: 揺らさない)・揺れの速さ (1 秒の回数)・メッシュの高さ
    // (メッシュの単位。頂点の高さ ÷ これ の 2 乗で曲げる: 根元は動かない)・時間 (秒)。頂点は高さ × 強さまで動く。
    Vec2 sway{0, 0};
    float swaySpeed = 0, swayTop = 1, time = 0;
    // 遠い木の絵 (Impostor.h): 0 でないとき、`mesh` は BoardQuad、材質 0 の絵は BakeImpostor の絵で、置き場所ごとにカメラへ
    // 向けた板を描く (この数の方向から撮った絵の、一番近い向きの四角)。`board` はモデルの板の大きさ (置き場所の大きさを掛ける)。
    uint32_t boardDirections = 0;
    BoardShape board;
};

// CDLOD の節 1 つ (PatchDraw::nodes。terrain の Cdlod.h が選ぶ): 角の点 (x, z)・格子の 1 マスの点の数・格子のマスの数
// (kPatchQuads か その半分)・頂点を 1 つ粗い格子へ寄せる距離 (m。ワールド)。float4 2 つ。
inline constexpr uint32_t kPatchQuads = 32;
struct PatchNode {
    float x = 0, z = 0, step = 1, quads = kPatchQuads;
    float morphStart = 0, morphEnd = 0, pad0 = 0, pad1 = 0;
};
// 地形を CDLOD で描く (RenderFrame::patches)。同じ 32 x 32 マスの格子を節ごとに 1 つ (インスタンス描画) 描き、頂点シェーダー
// (PatchVS) が地形の絵の高さを読んで持ち上げ、目までの距離で 1 つ粗い格子へ寄せる。向きは点 1 つの間の差から (粗い節でも
// 細かい陰影。格子の 1 マスが粗い絵の点の間より粗い節は、粗い絵だけを読み、向きもその間の差から)。ピクセルシェーダー
// (PatchPS) は穴の三角形を捨て (TerrainData.h と同じ決まり: 穴の点を角に持つ三角形。区画の絵の無い所は粗い絵の三角形で)、
// TerrainPS で塗り分ける。影は落とさない (近くの影は呼ぶ側が影だけのメッシュで: MeshDraw::picture)。
struct PatchDraw {
    const GpuTerrainMaps* maps = nullptr;  // 高さと穴 (見た目の重みは look->maps)
    const TerrainLook* look = nullptr;
    Mat4 world;                  // 地形の空間 (角が原点の m) -> ワールド (場所だけ)
    float cell = 1, low = 0, high = 1;  // マスの大きさ (m) と高さの範囲 (m)
    std::span<const PatchNode> nodes;   // 32 マスの節を先に、16 マスの節を後に
    Vec3 min, max;                      // 地形の空間で全部の節が入る箱
};

// TerrainLook がフレームの数値で使う float4 の数: 見出し (層の数)・繰り返しの大きさ 2 つ・層ごとの材質の面の数 (kSurfaceFloat4s)。
inline constexpr uint32_t kTerrainFloat4s = 3 + kTerrainLayers * kSurfaceFloat4s;
// TerrainPS が結ぶ絵の番号: 重み 2 枚 (t12, t13)・層ごとの色 (t14..)・金属 / ラフネス (t22..)・法線 (t30..)・発光 (t38..)。
inline constexpr uint32_t kTerrainFirstSlot = 12;
inline constexpr uint32_t kTerrainSlots = 2 + kTerrainLayers * 4;
// 地形の区画の絵の番号 (GpuTerrainMaps): 重み 2 枚の配列 (t48, t49)・区画の表 (t50)・高さの配列 (t51)・穴の配列 (t52)。
inline constexpr uint32_t kTerrainPageSlot = 48;
// 描画ごとのデータ (DRAW。スロット 1) の uint の数: 物、材質、骨の行列の最初の行、空き。
inline constexpr uint32_t kDrawUints = 4;
// DRAW.z の「骨の行列が無い」(休みの姿勢。シェーダーの kNoBones と同じ)。
inline constexpr uint32_t kNoBones = 0xFFFFFFFFu;

struct MeshDraw {
    const GpuMesh* mesh = nullptr;
    Mat4 world;
    Color color{1, 1, 1, 1};  // 全材質に掛ける (白: モデルのまま)
    bool castShadow = true;
    std::span<const DrawMaterial> materials;  // MeshPart::material で引く。ここに無い部品は白
    Color highlight{0, 0, 0, 0};              // 縁の光 (選択中): その色。アルファ = 強さ
    bool moving = false;                      // Box::moving と同じ
    // 骨のあるメッシュ (GpuMesh::skinned) のスキンの行列 (骨の行列 x 逆バインド行列。モデルの空間)。
    // mesh->boneCount 個。空: 休みの姿勢。違う数: 休みの姿勢 (Stats::wrongBoneCounts)。Render の
    // 間だけ読む (コピーする)。骨の無いメッシュでは使わない。
    std::span<const BoneMatrix> bones;
    // ブレンドシェイプの重み (MeshData::morphs の並び。docs/ANIMATION.md 7-2-2)。空・全部 0: 形を動かさない。重みのある
    // 形は Compute Shader が頂点に足してから描く (スキニングの前)。Render の間だけ読む。重みが変わる間は `moving` を立てる。
    std::span<const float> morphWeights;
    // 姿勢の版 (影の地図の使い回し)。bones があるときだけ意味がある:
    //   0 (既定): 姿勢は毎フレーム変わるかもしれない - `moving` として扱い、その影は毎フレーム描く。
    //   0 以外: 同じメッシュで同じ番号なら同じ bones (呼ぶ側の約束)。番号はその描画の置き場所と一緒に
    //   影の地図の指紋に入る: 止まった姿勢 (一時停止) は描き直さない。番号は NextPoseVersion() から
    //   取る (プログラム全体で 2 度出ない)。姿勢を変えたら新しい番号にする。このときは `moving` も
    //   呼ぶ側が決める (再生中は true にすると、動かないものの層が使い回される)。
    uint64_t poseVersion = 0;
    // 塗り分けの見た目 (地形)。null: ふつうの材質 (materials)。あるとき: どの部品もこれで描く (materials は使わない。
    // いつも不透明)。Render の間だけ読む。地形の絵の書き直し (GpuTerrainMaps::Write*) は、その Render で GPU に送る。
    const TerrainLook* terrain = nullptr;
    // false: 絵には描かず、影だけを落とす (CDLOD で描く地形の、近くの影: docs/TERRAIN.md 段階 10)。
    bool picture = true;
    // 動きを覚える番号 (Box::motionId と同じ。前のフレームの置き場所と骨の行列から、速度の絵に物の動きを書く)。
    // 自動の LOD の段を混ぜる (網目で 0.2 秒) のもこの番号ごと (0: 混ぜずにすぐ変える)。
    uint64_t motionId = 0;
    // 自動の LOD (docs/LOD.md 2-d): -1 = 画面の大きさで選ぶ (RenderFrame::lodBias)・0.. = その段に固定 (メッシュの部品の「段を固定」。
    // 近くでしか見ない主人公は 0)。段の無いメッシュでは使わない。
    int lod = -1;
};
// MeshDraw::poseVersion の新しい番号 (0 は出ない。どのスレッドからでもよい)。
uint64_t NextPoseVersion();

// 向きの地図 (RenderFrame::mapShapes) の形: 描かれず、その地図にだけ見える (天候: 雨や雪が
// 当たるコライダー - 箱・球・円柱 (ShapeOf)・モデル)。
struct MapShape {
    const GpuMesh* mesh = nullptr;
    Mat4 world;
    bool moving = false;  // Box::moving と同じ
};

// プラグインが全部の面に加える手 (RenderFrame::surface。RendererShaders.h): Surface(...) を
// 定義する HLSL (デバイスとテキストごとに 1 回コンパイルする) と、その数値 (cbuffer SurfaceData。
// 最大 kSurfaceData 個の float4)、読む絵 (surfaceMap: t10。null: 無い。プラグインが持ち、
// このフレームの間は消さない - 天候: 場所ごとの濡れと積雪の地図)。
struct SurfaceTouch {
    std::string code;
    std::vector<float> data;
    ID3D11ShaderResourceView* texture = nullptr;
};

// プラグインが自分で絵に描くもの (パーティクル): 透ける部品の後、デバッグの線の前に、自分の
// シェーダーと状態で描く。絵のレンダーターゲットと深度バッファは結んである (MSAA。深度テストは
// オンで、深度は書かないこと)。変えたものは、終わった後で元に戻される。
// 絵は HDR (R16G16B16A16_FLOAT): 色は線形の光で書く (画面の色なら ToLinear してから。1 より明るくてよい)。
struct ExtraDrawContext {
    ID3D11DeviceContext* ctx = nullptr;
    const Mat4& view;
    const Mat4& projection;
    Vec3 eye;
    uint32_t width = 0, height = 0;
    // シェーダーが読む絵の深度 (0 手前 .. 1 奥)。描いた後は、次の Render まで今回のフレームの深度が
    // 残る (パーティクルのコンピュートシェーダーが読む: 衝突)。GPU が読めないときは null。
    // samples > 1 のときはマルチサンプルのもの (Texture2DMS)。
    ID3D11ShaderResourceView* depth = nullptr;
    uint32_t samples = 1;
    // フレームの向きの地図 (RendererShaders.h の kDirectionMapHlsl: b6 と t8 に結び、終わったら外す)。
    // テクスチャが null: 無い (cbuffer を結んだとき、MapPast は何も邪魔していないと答える)。
    ID3D11Buffer* directionMapsCb = nullptr;
    ID3D11ShaderResourceView* directionMaps = nullptr;
    // 地図ごとの中身の印 (行列と形。RenderFrame::mapDirections の順): 同じ印のあいだ、その地図は同じ中身。地図から計算した
    // 物を取っておける (天候の積もった雪の層)。空: 地図が無い。
    std::span<const uint64_t> directionMapStamps = {};
};
using ExtraDraw = std::function<void(const ExtraDrawContext&)>;

// 空のシェーダーが GPU にあるもの (Renderer::MakeSky)。Renderer3D.cpp。
struct SkyProgram;

// 一番奥に描く空 (SkyShader.h): 他の何よりも先に絵全体へ描く。クリア色の代わりになる (その
// アルファは絵に残る)。
struct SkyDraw {
    std::shared_ptr<const SkyProgram> program;
    std::array<TextureRef, kSkyTextures> textures;  // sky0 .. sky5 (null: 無い - 黒として読む)
    SkyConstants constants{};  // invViewProj とカメラの場所 (info.yzw) はレンダラーのもの (描くときに入れる)
    // 雲の地図 (skyClouds、t6): cloudCells x cloudCells のマスごとに 4 つの数 (r: 雲の量, g: 降る量, b: 雨雲の近さ, a: 雨雲の濃さ。行が v)。
    // レンダラーが描くたびに R32G32B32A32_FLOAT の絵にして送る。空 (または数が合わない): 何も結ばない。
    std::vector<float> clouds;
    uint32_t cloudCells = 0;
};

struct RenderFrame {
    uint32_t width = 0, height = 0;  // ピクセル
    Mat4 view, projection;
    Color clear{0, 0, 0, 1};
    std::span<const LineVertex> lines;  // 2 つで 1 組: 0-1, 2-3, ...
    // 一番最後に、全部の上に描く組: 手前に何もない所は指定の色で、何かある所は薄く (Play 中の
    // ゲームの rm::Debug の線)。GPU へのコピーは 1 回、描画は 2 回。
    std::span<const LineVertex> debugLines;
    std::span<const Box> boxes;
    std::span<const MeshDraw> meshes;
    std::span<const BundleDraw> bundles;  // 草の束 (不透明のモデルの後に描く。影は落とさない)
    std::span<const PatchDraw> patches;   // CDLOD の地形 (不透明のモデルの後・草の前。影は落とさない)
    // 光 (Lighting.h: 最大 kMaxLights)。無いとき: 白い向きのある光が `lightDirection` の向きに
    // 進む (上から、少し手前から)。
    std::span<const Light> lights;
    Vec3 lightDirection{-0.45f, -1.f, 0.3f};  // (左手系: 前の右手系の向きを Z で写したもの)
    Ambient ambient;       // どの面も受ける光 (環境光)
    bool shadows = false;  // 光の影 (どの光に影があるかは Lighting.h が決める)
    Color shadowColor{0, 0, 0, 0.4f};  // 床の影 (アルファ: 濃さ)
    std::span<const ExtraDraw> extras;  // この順 (ExtraDraw)
    // 仕上げ (露出とトーンマップ) の後に、画面の色のまま描くもの (3D の世界の UI: 色が仕上げで変わらない)。グリッドなどの
    // 線の後・デバッグ線の前。描き先は 8 ビットの絵 (同じサンプル数) で、深度は場面のもの (テストはしてよい。書かないこと)。
    // ExtraDrawContext::depth は null (深度バッファを描き先に結んでいる)。変えたものは、終わった後で元に戻される。
    std::span<const ExtraDraw> overlays;
    // モデルにかかる霧 (天候の土砂降り / 吹雪): rgb がその色 (線形)、a が濃さ (1 m あたり。
    // 距離を使って exp(-a x 距離) だけ残る。0: 無し)。RendererShaderText から作ったシェーダーでは
    // Fogged(colour, wpos) として使える。
    Color fog{0, 0, 0, 0};
    // プラグインが固体として描くもの (天候の、地面に積もった雪): モデルの直後に、深度テストをして
    // 深度も書く (透けるもの、後ろや前のものはその後になる)。ピクセルシェーダーには、モデルの
    // ライティングが結んだままになっている - b0 .. b2 (フレーム・光・影)、t0 / t5 と s0 (シャドウマップ)、
    // b5 (プラグインの面の数値)、b6 / t8 (向きの地図)。だから RendererShaderText から作った
    // シェーダーは Shade(...) で、モデルとまったく同じに光を当てられる。これらは結んだままにすること。
    // 他に変えたものは、終わった後で元に戻される。ここでは ExtraDrawContext::depth は null。
    std::span<const ExtraDraw> solids;
    const SkyDraw* sky = nullptr;       // null (またはプログラム無し): クリア色だけが奥にある
    // 向きの地図 (RendererShaders.h): `mapShapes` (描かない) の深度を、この向きそれぞれから見たもの
    // (最大 kDirectionMaps。地図 k は k 番目) - `surface` と `extras` が読む。
    std::span<const Vec3> mapDirections;
    std::span<const MapShape> mapShapes;
    // mapMovingOnly[k] が 0 でないとき、地図 k は動く形だけを見る (天候: 雪の中を歩くものの下側。
    // 下から見る)。mapDirections より短くてよい: 残りは全部を見る。
    std::span<const uint8_t> mapMovingOnly;
    // 向きの地図の「まわりが開いている割合」(RendererShaders.h の MapReach): 各テクセルの形の上 (と、まわりで一番奥の形の上) から
    // 見て、まわり `radius` (ワールド) の円で、`soft` より手前に形が無い所の割合。`bake` のとき、`maps` (ビット k: 地図 k) の
    // うち描き直したタイルだけ焼く (Compute Shader が使えないとき: 焼かない - MapReach が -1 と答える)。
    struct MapReachSettings {
        float radius = 0, soft = 0;
        bool bake = false;
        uint32_t maps = 0;
    } mapReach;
    // 向きの地図の覚え (RendererShaders.h の MapKeptAt): 地面の各所に、降る物がこれまでどれだけ届いたか (0 .. 1)。`on` の間
    // (`maps`: ビット k = 地図 k)、覆う物が動いても急に変わらない: どいた所は 0 から増え、かぶさった所は残って減る。
    // `epoch` が変わったら忘れる (新しい Play)。Compute Shader 5.0 が要る (無い: kMapReachDefine が付かない)。
    struct MapMemorySettings {
        bool on = false;
        uint32_t maps = 0, epoch = 0;
        float dt = 0;  // このフレームのゲームの秒
        struct Rate {
            float rise = 0, fall = 0;  // 1 秒に、届いている所で増える量・覆われた所で減る量
            float swell = 0;           // 1 秒に、掛ける相手 (全体の量) が増える割合: その分だけ引く (掛けた結果が覆われた所で増えない)
        };
        std::span<const Rate> rates;  // 地図ごと (mapDirections の順)
    } mapMemory;
    const SurfaceTouch* surface = nullptr;  // プラグインが全部の面に加える手 (null: 無し)
    // 絵の仕上げ (PostEffects.h): 露出とトーンマップ。null: 仕上げなし (露出 0・1 より明るい所は切る)。
    // Render の間だけ読む。
    const PostSettings* post = nullptr;
    float dt = 0;  // 前のフレームからの秒 (自動露出が慣れる。0: すぐ合わせる - サムネイル)
    float time = 0;  // 秒 (材質のシェーダーの MaterialInput::time。始まりはどこでもよい)
    // 反射プローブ (Reflections.h: docs/REFLECTIONS.md 6 章)。レンダラーが番号ごとに撮った絵を覚える (無くなった番号の絵は捨てる)。
    std::span<const ProbeDraw> probes;
    // 仕上げをせず、HDR の場面の絵 (R16G16B16A16_FLOAT・1 サンプル) を返す (線・overlays・デバッグ線・速度の絵も無し)。
    // プローブを撮る中のレンダラーが使う。
    bool hdrOnly = false;
    // 自動の LOD (docs/LOD.md 2-d) の全体の細かさ: 画面の大きさに掛けてから段を選ぶ (1: そのまま・2: 細かい段を 2 倍遠くまで・
    // 0.5: 粗い段を 2 倍近くから)。ゲームの設定の「画質」か、遊ぶ人の設定 (options.json) から。
    float lodBias = 1;
    // LOD の段を色で見る (シーンビューの帯): 段 1 = 緑・段 2 = 黄・段 3 = 赤 (色に掛ける)。段 0 はそのまま。
    bool lodColors = false;
};

class Renderer {
public:
    static constexpr uint32_t kShadowMapSize = 2048;

    bool Init(ID3D11Device* device, std::string* error);
    bool Ready() const { return shared_ != nullptr; }
    // Init のたびに違う (どのレンダラーでも): GpuTexture が madeBy として覚えるもの。
    uint64_t Id() const { return id_; }
    // 同じデバイスの描き手どうしで同じ (デバイスごとの Shared の番号)。地形の高さ・塗り分け・草の置き場所 (madeOn) は、
    // 同じ GPU の描き手ならどれでも描ける (画面分けの 2P の絵・カメラのプレビュー: 作った描き手と別のもの)。
    uint64_t GpuId() const { return gpu_; }
    // 形は GPU に 1 回だけ送る。できないときは null (と *error に日本語)。
    std::shared_ptr<const GpuMesh> Upload(const MeshData& mesh, std::string* error);
    // 絵 (PixelOrder::Rgba) をミップマップ付きで GPU に 1 回だけ送る。できないときは null (と *error)。
    // srgb: 色の絵 (線形の光として読む)。false: 数値 (金属 / 粗さ、法線)。
    // sampling: その画像の取り込みの設定 (TextureSampling.h: くっきり / 滑らか、ラップ、ストリーミング)。
    std::shared_ptr<const GpuTexture> UploadTexture(const platform::Image& rgba, bool srgb, std::string* error, const TextureSampling& sampling = {});
    // ミップマップを作り終えたものでの同じ処理 (速い方: GPU へのコピーだけ)。ストリーミング: 今は
    // 小さいレベルだけを送り、Render が絵が近づくにつれて細かいレベルを足す (遠ざかると手放す)。
    std::shared_ptr<const GpuTexture> UploadTexture(const TexturePixels& pixels, std::string* error, const TextureSampling& sampling = {});
    // 焼いたプローブ (ReadProbeFile) を GPU のキューブマップに (ProbeDraw::baked)。できないときは null と *error。
    std::shared_ptr<const GpuTexture> UploadProbe(const ProbeFile& probe, std::string* error);
    // 撮り終えたプローブ (ProbeDraw::id) のぼかした絵を読む (焼いてファイルに保存)。まだ: nullopt と *error。
    std::optional<ProbeFile> ReadProbe(ID3D11DeviceContext* ctx, uint64_t id, std::string* error) { return reflections_.ReadProbe(ctx, id, error); }
    // 地形の絵 (GpuTerrainMaps) を作る: 粗い絵の中身 (粗い点の数ぶん。heights は 1 点 1 つ、holes は 1 点 1 バイト、first /
    // second は 1 点 4 バイト。行ごと。holes / first / second は空なら全部 0)。区画の絵は空 (区画の表は全部「無い」)。
    // できないときは null と *error。
    std::shared_ptr<GpuTerrainMaps> MakeTerrainMaps(const TerrainMapsSize& size, std::span<const uint16_t> heights, std::span<const uint8_t> holes,
                                                    std::span<const uint8_t> first, std::span<const uint8_t> second, std::string* error);
    // 草の束の置き場所の列を GPU に 1 回だけ置く (BundleDraw::places)。空・できない: null (と *error)。
    std::shared_ptr<const GpuPlaces> UploadPlaces(std::span<const BundlePlace> places, std::string* error);
    // 遠い木の絵 (Impostor.h): `mesh` (材質 `materials`) を真横の `directions` 方向から撮り、横に並べた 1 枚 (1 方向 `cell`
    // ピクセル四方・ミップマップ付き・sRGB・端で止める) を GPU に作る。別のレンダラーで撮るので、このレンダラーの絵は変えない。
    // UI のスレッドで (即時のコンテキストを使う)。できない: null と *error。
    std::shared_ptr<const GpuTexture> BakeImpostor(const GpuMesh& mesh, std::span<const DrawMaterial> materials, int directions, uint32_t cell,
                                                   std::string* error);
    // 映す絵 (カメラの絵: docs/SPLIT_SCREEN.md) をマテリアルの色の絵として読むもの: width x height の sRGB の絵 (ミップマップ
    // なし・端で止める・滑らか)。中身は毎フレーム CopyLive で写す (それまでは黒)。できない: null と *error。
    std::shared_ptr<const GpuTexture> MakeLivePicture(uint32_t width, uint32_t height, std::string* error);
    // `from` (B8G8R8A8_UNORM の絵。`live` と同じ大きさ) を `live` (MakeLivePicture の絵) に写す。大きさが違えば何もしない。
    static void CopyLive(ID3D11DeviceContext* ctx, const GpuTexture& live, ID3D11Texture2D* from);
    // 空の HLSL 全体 (AssembleSky) から空のシェーダーを作る: デバイスとテキストごとに 1 回
    // コンパイルし、同じテキストなら同じプログラム (使われている間は、そのデバイスの全レンダラーが
    // 共有する)。作れないときは null と *error (コンパイラのメッセージ: 空のコードのファイルと行)。
    std::shared_ptr<const SkyProgram> MakeSky(const std::string& hlsl, std::string* error);
    // 材質のシェーダーの部分 (MaterialShader.h の AssembleMaterial) から材質のシェーダーを作る: デバイスとテキストごとに
    // 1 回コンパイルし (MeshPS。プラグインの面の塗りが変わると、その組で初めて描くときにもう 1 回)、同じテキストなら同じ
    // プログラム。作れないときは null と *error (コンパイラのメッセージ: .rmshader のファイルと行)。
    std::shared_ptr<const MaterialProgram> MakeMaterial(const std::string& hlsl, std::string* error);
    // 単純な形 (Primitives.h: 箱、球、円柱 ...)。Init が GPU に置く。Init の前は null。
    const GpuMesh* ShapeOf(Shape shape) const;
    // ... アーチは欄 `arch` の形 (初めての欄の形はそのとき GPU に置き、デバイスごとに覚えておく)。ほかの形は上と同じ。
    const GpuMesh* ShapeOf(Shape shape, ArchParams arch);
    // この GPU が BC7 (フィーチャーレベル 11.0) を読めるか。読めないと、アルファ付きの色は BC3 で持つ。
    bool SupportsBC7() const;
    // フレームを描いて、できた絵を返す (B8G8R8A8。Direct2D で使える)。失敗したら null。
    // 絵は次の Render まで残る (大きさはフレームに合わせる)。
    ID3D11Texture2D* Render(ID3D11DeviceContext* ctx, const RenderFrame& f);

    // 最後の Render が箱とモデルをどうしたか。カリングは常にオン: カメラに全く映らない物
    // (View.h の BoxInView で、ワールドでの範囲を調べる) は描かない - が、影は落とす
    // (絵の中に落ちるかもしれない)。
    struct Stats {
        size_t things = 0;     // 渡された箱とモデル
        size_t drawn = 0;      // ... のうち絵に描いたもの (残りはカリングされた)
        size_t mapsDrawn = 0;  // 描いたシャドウマップ
        size_t mapsKept = 0;   // ... と描き直さなかったもの: すでに同じ中身だった (何も動かなかった)
        size_t reachBaked = 0;  // 割合を焼いた向きの地図のタイル (RenderFrame::mapReach)
        size_t memoryStepped = 0;  // 覚えを進めた向きの地図のタイル (RenderFrame::mapMemory)
        size_t layersDrawn = 0;  // 描き直した、残しておいた層 (動かないもの。動くものの下)
        size_t drawCalls = 0;    // GPU に出した描画の数 (インスタンス描画: 同じメッシュ・部品・絵が続くごとに 1 つ)
        size_t triangles = 0;    // ... とその三角形の数 (絵のパス)
        size_t textures = 0;     // 使っている別々の絵
        size_t textureBytes = 0; // ... 今 GPU にある量
        size_t streamed = 0;     // ... のうちストリーミングされているもの (ミップマップ・ストリーミング)
        size_t streamedCut = 0;  // ... と、今は一番細かいレベルを持たないもの (遠い)
        size_t skinnedDraws = 0;     // 渡されたモデルのうち骨のあるメッシュのもの (休みの姿勢も)
        size_t bonesUploaded = 0;    // GPU に書いた骨の行列 (フレームの合計)
        size_t wrongBoneCounts = 0;  // MeshDraw::bones の数がメッシュの骨の数と違った (休みの姿勢で描いた)
        size_t morphedDraws = 0;     // ブレンドシェイプを Compute Shader で足した描画
        size_t computeSkinned = 0;   // 骨の行列を Compute Shader で掛けた描画 (段階 7)
        size_t deformDispatches = 0; // 頂点を動かす Compute Shader を回した数 (メッシュごとに 1 回。約 419 万頂点ごとに 1 回増える)
        size_t terrainDraws = 0;     // 塗り分けの見た目 (MeshDraw::terrain) で描いた描画 (絵のパス)
        size_t terrainBoxes = 0;     // GPU に書き直した地形の粗い絵の四角 (GpuTerrainMaps::WriteCoarse)
        size_t terrainPages = 0;     // GPU に書いた地形の区画の絵 (GpuTerrainMaps::WritePage)
        size_t bundles = 0;          // 描いた草の束 (カメラに映らない束は数えない)
        size_t bundlePlants = 0;     // ... の草の数
        size_t patches = 0;          // CDLOD で描いた地形 (PatchDraw)
        size_t patchNodes = 0;       // ... の節の数
        bool ao = false;             // AO (すき間の影) を作った (仕上げで入れていて、描く不透明な物か地形があった)
        bool velocity = false;       // 速度の絵を作った (TAA か動きのブレか速度の絵を見る)
        size_t velocityDraws = 0;    // ... に物のパスで描いた描画 (前のフレームから動いた物・揺れる草の束)
        int reflectionFaces = 0;     // 映り込みの環境マップに描いた面 (空: 変わったときだけ、1 フレームに 1 面。docs/REFLECTIONS.md)
        int reflectionFilters = 0;   // ... の 6 面がそろって、粗さの段をぼかした数
        int probeFaces = 0;          // 反射プローブの撮った面 (このフレーム)
        int probeFilters = 0;        // ... の 6 面がそろって、ぼかした数
        int probesDrawn = 0;         // 絵が読んだ反射プローブ (kMaxProbesDrawn まで)
        size_t outlineDraws = 0;     // アニメ塗りの輪郭線 (裏返しの殻) の描画 (Toon.h)
        // 自動の LOD (docs/LOD.md 2-e): 絵に描いたモデルの段ごとの数 (段 0..3。段の無いモデルは段 0)・混ぜている物・小さくて消した物。
        std::array<size_t, kMaxLods + 1> lodDrawn{};
        size_t lodFading = 0;
        size_t lodHidden = 0;
    };
    // デバイスごと (そのデバイスの全レンダラーで共有: シーンビュー、カメラのプレビュー、
    // サムネイル): シェーダーと状態、立方体と床、定数バッファ、シャドウマップと各マップが今
    // 持っている中身。Renderer3D.cpp。
    struct Shared;
    const Stats& LastStats() const { return stats_; }
    // Compute Shader でブレンドシェイプを混ぜられる (機能レベル 11 以上)。できないときは形を動かさずに描く。
    bool CanMorph() const { return morphCs_ != nullptr; }
    // 骨のあるメッシュの頂点を、1 フレームに 1 回 Compute Shader で動かしてから描く (段階 7: 影の地図を何回描いても
    // スキニングは 1 回)。false か Compute Shader が使えない: 頂点シェーダーで (描くたびに)。既定は true。
    void SetComputeSkinning(bool on) { computeSkinning_ = on; }
    bool ComputeSkinning() const { return computeSkinning_ && morphCs_ != nullptr; }
    // 直前の Render の、RenderFrame::meshes ごとの画面の上の高さの割合 (カメラに映らなかった: 0)。遠い物の姿勢を
    // 間引くのに使う (docs/ANIMATION.md 7-3: 口 mesh_pose の MeshPoser::Seen)。
    std::span<const float> MeshScreenSizes() const { return screenSizes_; }

private:
    struct Item {
        const GpuMesh* mesh;
        const Mat4* world;
        Color color;
        bool castShadow;
        std::span<const DrawMaterial> materials;
        Color highlight;
        bool seen = true;  // カメラに映る範囲の中 (視錐台カリング)。どちらでもシャドウマップには描く
        Bounds bounds;     // ワールドでの範囲
        uint32_t thing = 0;          // things_ のどこにその数値があるか (float4 単位)
        uint32_t firstMaterial = 0;  // 地形だけ: 塗り分けの見た目の数値 (AddTerrain)。ほかの物の材質は firstLook
        bool moving = false;         // Box / MeshDraw::moving
        uint64_t hash = 0;           // そのメッシュと置き場所 (シャドウマップが覚えるもの)
        bool mapOnly = false;        // MapShape: 向きの地図にだけある
        uint32_t bones = kNoBones;   // 骨の行列 (bones_) の最初の行 (float4 単位)。kNoBones: 休みの姿勢
        std::span<const BoneMatrix> skin;  // ... そのスキンの行列 (見えるかの判定)
        uint64_t pose = 0;           // 姿勢の版 (hash に入る。0: 休みの姿勢)
        int draw = -1;               // RenderFrame::meshes の何番目か (箱・地図の形: -1)
        uint32_t deform = kNoBones;  // 動かした頂点 (deformed_) の最初の頂点 (DRAW.w)。kNoBones: メッシュの頂点のまま
        uint32_t csBones = kNoBones; // ... Compute Shader で骨を掛けたとき、その骨の行列の行 (置き場所が作れないときに戻す)
        float reach = 0;             // 形の差で広がる長さ (見えるかの判定)
        const TerrainLook* terrain = nullptr;  // MeshDraw::terrain (あるとき firstMaterial はその見た目の数値: AddTerrain)
        bool picture = true;                   // MeshDraw::picture (false: 影だけ)
        uint32_t firstLook = 0;                // 部品ごとの材質の数値の場所 (partLooks_ の何番目から。塗り分けでない物)
        uint64_t motionId = 0;                 // Box / MeshDraw::motionId
        uint32_t posedRow = kNoBones;          // 今の骨の行列 (skin) の bones_ の行 (Compute Shader で掛ける物も。速度の絵)
        int lod = 0;                           // 自動の LOD: 絵に描く段 (GpuMesh::PartsOf)
        int shadowLod = 0;                     // ... 影の地図に描く段 (1 つ粗い: ShadowLod)
        float dither = 0;                      // ... 段を混ぜる網目の値 (DitherValue。0: 網目なし)
    };
    // 描画 1 つ: メッシュの三角形のいくつかと、物の数値と材質 (`slot`: draws_ での場所。
    // シェーダーがインスタンスのデータとして読む)。
    struct Cmd {
        const GpuMesh* mesh;
        uint32_t firstIndex, indexCount;
        uint32_t slot;
        const DrawMaterial* material;  // その絵 (null: 無し - シャドウマップ、床)
        uint32_t instances = 1;        // スロット slot .. slot + instances - 1: 1 回のインスタンス描画
        const TerrainLook* terrain = nullptr;  // 塗り分けの見た目 (TerrainPS で描く。material は使わない)
    };

    bool Resize(uint32_t width, uint32_t height);
    bool LineCapacity(size_t vertices);
    // フレームの数値が GPU にあるもの (必要なら大きくする)。
    bool UploadFrame(ID3D11DeviceContext* ctx);
    // `dither`: 自動の LOD の段を混ぜる網目の値 (MeshLod.h の DitherValue。normalWorld の 1 列目の w に入る)。
    uint32_t AddThing(const Mat4& world, Color color, Color highlight, float dither = 0);
    // `shader`: 材質のシェーダーの数の欄も後ろに書く (メッシュの部品だけ。地形の層・草の束は書かない: 決まった間隔で読む)。
    uint32_t AddMaterial(const DrawMaterial& m, bool shader = false);
    // 塗り分けの見た目の数値 (kTerrainFloat4s: 見出し・繰り返しの大きさ・層ごとの材質)。同じ見た目はフレームに 1 回。
    uint32_t AddTerrain(const TerrainLook& look);
    uint32_t AddDraw(uint32_t thing, uint32_t material, uint32_t bones = kNoBones, uint32_t deform = kNoBones);
    // 速度の絵の物のパスの「前の置き場所」の記録 (Velocity.h の kBeforeFloat4s)。場所を返す (float4 単位)。
    uint32_t AddBefore(const Mat4& world, uint32_t beforeBones, uint32_t nowBones, uint32_t material);
    // cmds_ に描画を足す - 直前の描画の次のインスタンスなら (同じメッシュ・部品・絵で、次の
    // スロット)、それに足す。mergeFloor_ より前の描画とはまとめない。
    void Emit(const GpuMesh* mesh, uint32_t firstIndex, uint32_t indexCount, uint32_t slot, const DrawMaterial* material, const TerrainLook* terrain = nullptr);
    // 別々の絵の組ごとの番号 (0: 無し)。DrawKey::material 用。
    uint32_t PictureSet(const DrawMaterial* material);
    // ミップマップ・ストリーミング: ストリーミングされる各絵が、このフレームで見えるもの
    // (画面での大きさ) のために要るレベルを、GPU に置く・(しばらくして) 手放す - 何かを描く前に行う。
    void Stream(const RenderFrame& f, const Vec3& eye);

    template <class T>
    using Ptr = Microsoft::WRL::ComPtr<T>;
    std::shared_ptr<Shared> shared_;
    struct OwnMaps;  // このレンダラーだけの向きの地図 (Renderer3D.cpp)
    std::shared_ptr<OwnMaps> ownMaps_;
    Ptr<ID3D11Device> device_;
    uint64_t id_ = 0;
    uint64_t gpu_ = 0;  // GpuId
    Ptr<ID3D11Buffer> lineVb_;
    size_t lineCapacity_ = 0;
    // 全部の物と材質の数値と、全部の描画 (物、材質) を、1 フレームに 1 回書く。
    std::vector<std::array<float, 4>> things_;
    std::vector<uint32_t> draws_;  // kDrawUints 個で 1 組 (物、材質、骨の行列、空き)
    std::vector<BoneMatrix> bones_;  // フレームの全部のスキンの行列 (Item::bones が指す)
    Ptr<ID3D11Buffer> thingsBuffer_, drawsBuffer_, bonesBuffer_;
    Ptr<ID3D11ShaderResourceView> thingsView_, bonesView_;
    size_t thingsCapacity_ = 0, drawsCapacity_ = 0, bonesCapacity_ = 0;
    std::vector<Item> items_;
    std::unordered_map<const GpuTexture*, uint32_t> streamSeen_;  // Stream: 各絵がこのフレームで見られている一番細かいレベル
    std::vector<Cmd> cmds_;
    size_t mergeFloor_ = 0;
    std::vector<DrawKey> keys_;
    std::vector<uint32_t> order_, casterOrder_, mapOrder_, mapMovingOrder_, still_, moving_;
    std::vector<std::pair<uint32_t, uint32_t>> refs_;  // 各キーの (item, part)
    std::vector<uint32_t> partLooks_;  // 部品ごとの材質の数値の場所 (Item::firstLook から。材質のシェーダーの数の欄で間隔が変わる)
    struct PictureSetHash {
        template <size_t N>
        size_t operator()(const std::array<const void*, N>& a) const noexcept {
            size_t h = 0;
            for (const void* p : a) h = h * 1000003u ^ std::hash<const void*>()(p);
            return h;
        }
    };
    // このフレームの分 (絵 4 つ、サンプラーの種類、材質のシェーダーの組 - shaderSets_ の番号)
    std::unordered_map<std::array<const void*, 6>, uint32_t, PictureSetHash> pictureSets_;
    // このフレームの、材質のシェーダーとその絵の欄の組 -> 番号 (1 から)
    std::unordered_map<std::array<const void*, 1 + kMaterialShaderTextures>, uint32_t, PictureSetHash> shaderSets_;
    std::vector<std::pair<size_t, const MeshPart*>> seeThrough_;  // 最後に、奥から手前の順に描く (item, part)
    std::vector<Vec3> centers_;
    std::unordered_map<const TerrainLook*, uint32_t> terrainLooks_;  // このフレームの塗り分けの見た目 -> その数値の場所
    struct BundleCmd {
        const BundleDraw* draw;
        uint32_t thing, firstMaterial;  // フレームの数値の場所 (物・部品ごとの材質の最初)
    };
    std::vector<BundleCmd> bundleCmds_;  // このフレームに描く草の束 (カメラに映るもの)
    Ptr<ID3D11Buffer> bundleCb_;          // 草の束ごとの数 (b7: 物と材質の場所)
    // CDLOD の地形 (RenderFrame::patches): 描く物ごとの物と見た目の場所・節の列の最初と数。節はフレームの全部を 1 つの列
    // (patchNodes_: Buffer<float4>) に入れる。格子 (patchGrid_: 33 x 33 頂点。部品 0 = 32 x 32 マス、部品 1 = 16 x 16 マス)。
    struct PatchCmd {
        const PatchDraw* draw;
        uint32_t thing, look;
        uint32_t first, full, half;  // patchNodes_ の最初の節 (float4 2 つで 1 つ)・32 マスの節の数・16 マスの節の数
    };
    std::vector<PatchCmd> patchCmds_;
    std::vector<PatchNode> patchNodeList_;
    std::shared_ptr<const GpuMesh> patchGrid_;
    Ptr<ID3D11Buffer> patchCb_, patchNodes_;  // 節ごとの数 (b8) と節の列
    Ptr<ID3D11ShaderResourceView> patchNodesView_;
    size_t patchNodesCapacity_ = 0;
    Stats stats_;

    UINT samples_ = 1;
    bool msaa_ = true;  // MSAA を使う (RenderFrame::post の msaa。null: 使う)。使えない GPU では samples_ は 1 のまま
    uint32_t width_ = 0, height_ = 0;
    Ptr<ID3D11Texture2D> picture_;      // 返す絵 (リゾルブ済み)
    Ptr<ID3D11Texture2D> multisample_;  // samples_ > 1 のとき、これに描く
    Ptr<ID3D11RenderTargetView> rtv_;
    Ptr<ID3D11Texture2D> depthTex_;
    Ptr<ID3D11DepthStencilView> dsv_;
    Ptr<ID3D11ShaderResourceView> depthSrv_;  // シェーダー用の深度 (ExtraDrawContext::depth)。null: 無し
    // 場面を描く HDR の絵 (R16G16B16A16_FLOAT、samples_)。仕上げ (post_) がそこから rtv_ (8 ビット) を作る。
    Ptr<ID3D11Texture2D> hdr_;
    Ptr<ID3D11RenderTargetView> hdrRtv_;
    Ptr<ID3D11ShaderResourceView> hdrSrv_;
    PostEffects post_;
    bool postWarned_ = false;  // 仕上げができないことを 1 回だけ知らせた
    AmbientOcclusion ao_;      // 仕上げの AO (すき間の影)
    bool aoWarned_ = false;
    // 速度の絵 (Motion.h): 物の前の置き場所と骨・草の束の前の時間 (GpuPlaces ごと)・TAA の揺らしの番号。
    MotionMemory motion_;
    // 自動の LOD の段の切り替え (motionId ごと。そのフレームに来なかった物は忘れる)。
    struct LodSeen {
        LodFade fade;
        uint64_t frame = 0;
    };
    std::unordered_map<uint64_t, LodSeen> lodFades_;
    uint64_t lodFrame_ = 0;
    std::unordered_map<const GpuPlaces*, float> bundleTimes_, bundleTimesNow_;
    uint32_t jitterFrame_ = 0;
    bool velocityWarned_ = false;
    // 空の雲の地図 (SkyDraw::clouds) を送る絵 (R32G32B32A32_FLOAT。一辺 cloudSize_。大きさが変わったら作り直す)。
    Ptr<ID3D11Texture2D> cloudTex_;
    Ptr<ID3D11ShaderResourceView> cloudSrv_;
    uint32_t cloudSize_ = 0;
    std::vector<float> cloudSent_;  // 最後に cloudTex_ へ送った中身 (同じなら送らない: docs/FIX_LIST.md 1-b の 8)
    // 雲の地図を cloudTex_ に送る (送れない・無い: null)。
    ID3D11ShaderResourceView* UploadClouds(ID3D11DeviceContext* ctx, const SkyDraw& sky);
    // 映り込み (Reflections.h): 空の環境マップと反射プローブの絵。
    Reflections reflections_;
    // 反射プローブを撮る中のレンダラー (同じデバイス: 形・絵・影の地図を共有。初めて撮るときに作る) と、「その場で一度」が
    // 撮る動かない物。
    std::unique_ptr<Renderer> probeCamera_;
    bool probesFailed_ = false;
    std::vector<Box> probeBoxes_;
    std::vector<MeshDraw> probeMeshes_;
    void UpdateProbes(ID3D11DeviceContext* ctx, const RenderFrame& f, uint64_t skyPrint);
    bool CaptureProbeFace(ID3D11DeviceContext* ctx, const RenderFrame& f, const ProbeDraw& p, ProbeState& state, int face, bool staticOnly);
    // ブレンドシェイプとスキニングの Compute Shader (段階 6・7): 形の重みの表・フレームの仕事の表 (描画ごとに 1 つ: 形の表の
    // 範囲・骨の行列の行・置き場所の最初の頂点)・動かした頂点の置き場所 (フレームの全部の描画の分。頂点 1 つに float4 2 つ:
    // (位置, 法線 x) (法線 y z, 0, 0))。どれも大きくなるときだけ作り直す。描くときは、まとめ描き (インスタンス) のまま
    // 頂点シェーダーが DRAW.w の番号 + 頂点の番号で読む。
    Ptr<ID3D11ComputeShader> morphCs_;
    bool computeSkinning_ = true;
    // 向きの地図の「まわりが開いている割合」を焼く Compute Shader (RenderFrame::mapReach) とその数 (b0)。絵は OwnMaps。
    Ptr<ID3D11ComputeShader> reachCs_;
    Ptr<ID3D11Buffer> reachCb_;
    // 向きの地図の覚えを進める Compute Shader (RenderFrame::mapMemory) とその数 (b0)。絵は OwnMaps。
    Ptr<ID3D11ComputeShader> memoryCs_;
    Ptr<ID3D11Buffer> memoryCb_;
    // 覚えの絵を用意し、地図を描いた後に進める (できない: false - 覚えなし)。
    bool StepMapMemory(ID3D11DeviceContext* ctx, const RenderFrame& f, uint32_t mapCount, const float (*viewProj)[16], const int32_t (*keys)[2]);
    Ptr<ID3D11Buffer> morphActive_, morphCb_, deformJobs_, deformed_;
    Ptr<ID3D11ShaderResourceView> morphActiveView_, deformJobsView_, deformedView_;
    Ptr<ID3D11UnorderedAccessView> deformedUav_;
    size_t morphActiveCapacity_ = 0, deformJobsCapacity_ = 0, deformedCapacity_ = 0;  // (float4 の数)
    struct DeformJob {
        const GpuMesh* mesh;
        uint32_t activeFirst, activeCount;  // deformActive_ のどこからいくつ
        uint32_t bones;                     // bones_ の行 (kNoBones: 骨は掛けない)
        uint32_t out;                       // 置き場所の最初の頂点
    };
    std::vector<DeformJob> deformList_;
    std::vector<std::array<uint32_t, 4>> deformActive_;  // 形ごと: 最初の頂点・数・差の場所・重み (asuint)
    uint32_t deformedVertices_ = 0;
    std::vector<float> screenSizes_;
    bool ReserveDeform();                    // 置き場所と表を用意する (できない: false)
    void Deform(ID3D11DeviceContext* ctx);  // deformList_ を GPU で (メッシュごとに 1 回の Dispatch)
};

}  // namespace rm::space3d

