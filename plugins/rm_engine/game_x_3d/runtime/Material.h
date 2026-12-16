#pragma once
// ゲーム制作 × 3D - マテリアル (.rmmat): メッシュの表面の見た目 - 色・色の絵・金属・ラフネス・
// 法線の絵・発光・透明の扱い・絵の繰り返しとずらし。1 つのファイルが 1 つのマテリアル。
// メッシュの部品 (MeshRenderer::materials) が指す: 形 (箱・球 …) は 0 番、モデルは i 番が
// モデル自身の i 番の材質の代わり (空の欄: モデルのまま)。
//
// ファイルはこの型をそのまま JSON にしたもの ({"kind": "rm_engine.material", "format": 1, "color": …}。
// 知らないキーは捨てずに書き戻す: 憲法 6)。エディター (アセットのパネルで選ぶとインスペクターで
// 編集できる: 核の editor::AssetFileType) もゲームも、この型と MaterialLook を通る (描き方は 1 本)。
//
// 色の決まり: 「色」「発光の色」は画面で選んだ色 (sRGB) として持ち、描くときに線形の光に直す
// (space3d::ScreenToLinear。OBJ の .mtl の色と同じ扱い: 選んだ色が光の当たった所でそのまま見える)。
// 発光は さらに「発光の強さ」を掛ける (1 を越えてよい)。アルファは直さない (透け具合そのもの)。
// 光の部品の色は前と同じく線形の光の量のまま (Light.h)。
//
// 純粋 (ファイルと GPU には触らない) - tests/TestMaterial.cpp でテストする。

#include "core/reflect/Data.h"
#include "core/reflect/Reflect.h"
#include "rm_engine/space3d/runtime/Mesh.h"
#include "rm_engine/space3d/runtime/Renderer3D.h"
#include "rm_engine/space3d/runtime/Texture.h"

#include <array>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace rm::game_x_3d {

inline constexpr char kMaterialExtension[] = ".rmmat";
inline constexpr char kMaterialKind[] = "rm_engine.material";

RM_ENUM(Label="透明の扱い")
enum class MaterialAlpha {
    RM_ITEM(Label="不透明") Opaque,
    RM_ITEM(Label="切り抜き") Cutout,
    RM_ITEM(Label="半透明") Blend,
};

// 塗り方 (docs/TOON.md): リアル (金属・ラフネスの PBR) / アニメ塗り (段の影・影の色・逆光のリム・輪郭線)。前のファイル (欄が
// 無い) はリアル。
RM_ENUM(Label="塗り方")
enum class MaterialShading {
    RM_ITEM(Label="リアル") Real,
    RM_ITEM(Label="アニメ塗り") Toon,
};
RM_ENUM(Label="影の色の決め方")
enum class MaterialShadeColor {
    RM_ITEM(Label="自分で選ぶ") Pick,
    RM_ITEM(Label="自動") Auto,
};
RM_ENUM(Label="輪郭線")
enum class MaterialOutline {
    RM_ITEM(Label="なし") None,
    RM_ITEM(Label="画面で同じ太さ") Screen,
    RM_ITEM(Label="世界で同じ太さ") World,
};

// アニメ塗りの欄 (塗り方が「アニメ塗り」のときだけ出す)。欄の名前と意味は VRM の MToon に寄せてある (space3d/runtime/Toon.h)。
// 色は画面の色 (描くときに線形の光に直す)。
RM_STRUCT(Label="アニメ塗り")
struct MaterialToon {
    RM_PROPERTY(Edit, Label="影の色の決め方", Tooltip="自分で選ぶ: 下の「影の色」(色の絵に掛けます) / 自動: 明るい色を暗くし、少し彩度を上げ、色みの方へ寄せた色 (色の絵の色ごとに影の色が変わります)")
    MaterialShadeColor shadeMode = MaterialShadeColor::Pick;
    RM_PROPERTY(Edit, Label="影の色", Tooltip="光の当たらない側の色。色と色の絵に掛けます。影はこの色より暗くなりません (暗さの下限)", Min=0, Max=1, ShowIf="shadeMode=Pick")
    Color shadeColor{0.75f, 0.75f, 0.85f, 1};
    RM_PROPERTY(Edit, Label="影の暗さ", Tooltip="0: 明るい色のまま / 1: 黒。影はこの暗さより暗くなりません", Min=0, Max=1, Step=0.01, ShowIf="shadeMode=Auto")
    float shadeDarkness = 0.35f;
    RM_PROPERTY(Edit, Label="影の色み", Tooltip="影の色をこの色みの方へ寄せます (灰色: 色みを変えない)", Min=0, Max=1, ShowIf="shadeMode=Auto")
    Color shadeTint{0.8f, 0.75f, 1.f, 1};
    RM_PROPERTY(Edit, Label="影の境目", Tooltip="どこから影にするか (0..1。大きいほど影が広い)", Min=0, Max=1, Step=0.01)
    float edge = 0.5f;
    RM_PROPERTY(Edit, Label="影のぼかし", Tooltip="影の境目のぼかし (0: くっきり)", Min=0, Max=0.5, Step=0.005)
    float feather = 0.05f;
    RM_PROPERTY(Edit, Label="光で明るくしすぎない", Tooltip="オン: 強い光でも色が白く飛ばず、明るい色で止まります (アニメ塗りらしい)。オフ: 光の強さのとおりに明るくなります")
    bool capLight = true;
    RM_PROPERTY(Edit, Label="すき間の影 (AO)", Tooltip="仕上げの「すき間の影」をどれだけ掛けるか。0: 掛けない (影の色より暗くならない)", Min=0, Max=1, Step=0.01)
    float ao = 0.f;
    RM_PROPERTY(Edit, Label="リムの色", Tooltip="縁の光の色 (光の色と強さが掛かります)", Min=0, Max=1)
    Color rimColor{1, 1, 1, 1};
    RM_PROPERTY(Edit, Label="リムの強さ (ふだん)", Tooltip="光が目の側から当たるときの縁の光の強さ (0: 出さない)", Min=0, Max=8, Step=0.01)
    float rimUsual = 0.2f;
    RM_PROPERTY(Edit, Label="リムの強さ (逆光)", Tooltip="光が物の向こうにある (逆光) ときの縁の光の強さ。1 を超えるとブルームでにじみます", Min=0, Max=8, Step=0.01)
    float rimBack = 1.5f;
    RM_PROPERTY(Edit, Label="リムの鋭さ", Tooltip="大きいほど縁だけに細く出ます", Min=0.1, Max=20, Step=0.1)
    float rimPower = 3.f;
    RM_PROPERTY(Edit, Label="リムの広さ", Tooltip="足すと内側まで広がります", Min=-1, Max=1, Step=0.01)
    float rimLift = 0.f;
    RM_PROPERTY(Edit, Label="リムのぼかし", Tooltip="0: くっきり / 1: なめらか", Min=0, Max=1, Step=0.01)
    float rimSoft = 0.3f;
    RM_PROPERTY(Edit, Label="影の側にもリム", Tooltip="オン: 光の当たらない側の縁にも出します (逆光では影の側が縁になります)")
    bool rimInShadow = true;
    RM_PROPERTY(Edit, Label="輪郭線", Tooltip="裏返しの殻で線を描きます。画面で同じ太さ: 遠くでも細くなりすぎない / 世界で同じ太さ: 遠いほど細い")
    MaterialOutline outline = MaterialOutline::Screen;
    RM_PROPERTY(Edit, Label="線の太さ (画面の %)", Tooltip="画面の高さに対する線の太さ (%)。0.3 で 1080 ピクセルの画面に約 3 ピクセル", Min=0, Max=5, Step=0.01, ShowIf="outline=Screen")
    float outlineScreen = 0.3f;
    RM_PROPERTY(Edit, Label="線の太さ (cm)", Tooltip="物の表面から外へ太らせる長さ (cm)", Min=0, Max=100, Step=0.01, ShowIf="outline=World")
    float outlineWorld = 0.5f;
    RM_PROPERTY(Edit, Label="線の色", Min=0, Max=1, ShowIf="outline=Screen|World")
    Color outlineColor{0.15f, 0.12f, 0.15f, 1};
    RM_PROPERTY(Edit, Label="線を光で暗くする", Tooltip="0: 線の色のまま / 1: 光の当たり方で線も暗くなる (暗い所で線だけ浮かない)", Min=0, Max=1, Step=0.01, ShowIf="outline=Screen|World")
    float outlineLight = 1.f;
};

// 材質のシェーダー (.rmshader: space3d/runtime/MaterialShader.h) の欄 1 つの値。欄は名前で引く (シェーダーの欄を
// 並べ替えても値が付いてくる。シェーダーに無い名前の値は捨てずに残す)。インスペクターには、シェーダーの宣言から
// 作った欄として出る (game_x_3d/editor/MaterialEditor.cpp)。
RM_STRUCT()
struct MaterialShaderValue {
    RM_PROPERTY() std::string name;  // シェーダーの param の名前
    // 数の欄の値 (r g b a に x y z w。color は画面の色のまま - 描くときに線形の光に直す)。
    RM_PROPERTY() Color value{0, 0, 0, 0};
    RM_PROPERTY() AssetRef image;  // 絵の欄 (texture / texture_data) の画像
};

RM_STRUCT(Label="マテリアル")
struct Material {
    RM_PROPERTY() std::string kind = kMaterialKind;  // ファイルの種類 (インスペクターには出ない)
    RM_PROPERTY() int format = 1;
    RM_PROPERTY(Edit, Label="色", Tooltip="表面の色。画面で選んだ色のとおりに見えます。色の絵があれば、絵に掛けます。アルファは「半透明」のときの透け具合", Min=0, Max=1)
    Color color{1, 1, 1, 1};
    RM_PROPERTY(Edit, Label="色の絵", Tooltip="表面に貼る画像 (テクスチャ)。アセットのパネルからドラッグするか、クリックして選びます", AssetKind="image,.rmrt")
    AssetRef colorImage;
    RM_PROPERTY(Edit, Label="金属", Tooltip="0: 金属ではない (プラスチック・木・石) / 1: 金属 (周りを映し、色がつやの色になる)", Min=0, Max=1, Step=0.01)
    float metallic = 0.f;
    RM_PROPERTY(Edit, Label="ラフネス", Tooltip="表面のざらざら。0: 鏡のようにつるつる / 1: つやがない", Min=0, Max=1, Step=0.01)
    float roughness = 0.8f;
    RM_PROPERTY(Edit, Label="金属・ラフネスの絵", Tooltip="青のチャンネルが金属、緑のチャンネルがラフネス (glTF と同じ)。上の 2 つの数に掛けます", AssetKind="image")
    AssetRef metalRoughImage;
    RM_PROPERTY(Edit, Label="法線の絵", Tooltip="表面の細かいでこぼこ (ノーマルマップ。OpenGL の向き: 緑が上)", AssetKind="image")
    AssetRef normalImage;
    RM_PROPERTY(Edit, Label="法線の強さ", Tooltip="法線の絵のでこぼこをどれだけ強く見せるか (0: なし)", Min=0, Max=4, Step=0.01)
    float normalScale = 1.f;
    RM_PROPERTY(Edit, Label="発光の色", Tooltip="自分で光る色 (光が当たらなくても見える)。黒: 光らない", Min=0, Max=1)
    Color emission{0, 0, 0, 1};
    RM_PROPERTY(Edit, Label="発光の強さ", Tooltip="発光の色に掛ける数 (1 より大きくするとより明るく光る)", Min=0, Max=100, Step=0.1)
    float emissionStrength = 1.f;
    RM_PROPERTY(Edit, Label="発光の絵", Tooltip="光る所と色の画像。発光の色に掛けます", AssetKind="image,.rmrt")
    AssetRef emissionImage;
    RM_PROPERTY(Edit, Label="透明の扱い", Tooltip="不透明: 絵のアルファを使わない / 切り抜き: アルファがしきい値より小さい所は穴 (葉っぱ・金網) / 半透明: アルファで透ける (ガラス・水)")
    MaterialAlpha alpha = MaterialAlpha::Opaque;
    RM_PROPERTY(Edit, Label="切り抜きのしきい値", Tooltip="色のアルファ (色 x 色の絵) がこれより小さい所を描きません", Min=0, Max=1, Step=0.01, ShowIf="alpha=Cutout")
    float alphaCutoff = 0.5f;
    RM_PROPERTY(Edit, Label="絵の繰り返し", Tooltip="絵を横 (X)・縦 (Y) に何回並べるか。10 x 10 の平面なら 10, 10 で 1 m ごとに 1 枚", Min=-1000, Max=1000, Step=0.1)
    Vec2 tiling{1, 1};
    RM_PROPERTY(Edit, Label="絵のずらし", Tooltip="絵をどれだけずらすか (1 で絵 1 枚分)", Min=-1000, Max=1000, Step=0.01)
    Vec2 offset{0, 0};
    RM_PROPERTY(Edit, Label="塗り方", Tooltip="リアル: 金属・ラフネスで光を当てる / アニメ塗り: 段の影と影の色 (暗くなりすぎない)・逆光のリム・輪郭線。アニメ塗りでは仕上げのトーンマップを「ニュートラル」にするのを勧めます (ACES は色が変わる)")
    MaterialShading shading = MaterialShading::Real;
    RM_PROPERTY(Edit, Label="アニメ塗り", ShowIf="shading=Toon")
    MaterialToon toon;
    RM_PROPERTY(Edit, Label="シェーダー", Tooltip="自分で書いたシェーダー (.rmshader)。選ぶと、表面をそのシェーダーで塗り、シェーダーの欄がこの下に出ます。空: エンジンの塗り", AssetKind=".rmshader")
    AssetRef shader;
    RM_PROPERTY() std::vector<MaterialShaderValue> shaderValues;  // シェーダーの欄の値 (インスペクターはシェーダーから作る)
};

// シェーダーの欄 `name` の、このマテリアルの値。null: まだ決めていない (シェーダーに書いた初期値)。
const MaterialShaderValue* ShaderValueOf(const Material& m, std::string_view name);
// 欄 `name` の値を書く場所 (無ければ足す)。
MaterialShaderValue& ShaderValueFor(Material& m, std::string_view name);

// .rmmat の中身 -> マテリアル。マテリアルのファイルでなければ nullopt と *error (日本語)。
// この版の知らないキーは `unknowns` に (WriteMaterial が書き戻す)。
std::optional<Material> ReadMaterial(std::string_view bytes, std::string* error, reflect::Unknowns* unknowns = nullptr);
std::string WriteMaterial(const Material& m, const reflect::Unknowns* unknowns = nullptr);

// マテリアルの 1 枚の絵: どの画像を、どのスロット (space3d::SlotKind: 0 色、1 金属 / ラフネス、
// 2 法線、3 発光) に、どう読むか (色の絵か・何に使うか)。
struct MaterialPicture {
    AssetRef image;
    bool srgb = true;
    space3d::TextureUse use = space3d::TextureUse::Color;
};
std::array<MaterialPicture, space3d::kPictureSlots> MaterialPictures(const Material& m);

// マテリアルを描く形にする唯一の道 (エディターのシーンビュー・サムネイル・ゲーム): 数 (色は線形へ、
// 発光は強さを掛けて、透明の扱い、絵の繰り返し) と、スロットごとに `picture` が返す絵 (null: なし。
// `picture` が空: 絵なし)。エディターはテクスチャのキャッシュから、ゲームは焼いた DDS から絵を渡す。
using MaterialPictureSource = std::function<space3d::TextureRef(const MaterialPicture& picture, size_t slot)>;
// アニメ塗りの欄 -> 描く形 (色は線形へ、線の太さは割合 / メートルへ。塗り方がリアル: on でない)。MaterialLook が使う。
space3d::ToonLook ToonLookOf(const Material& m);
space3d::DrawMaterial MaterialLook(const Material& m, const MaterialPictureSource& picture = {});

// メッシュの部品が描く材質。`slots`: MeshRenderer::materials の順に、読めたマテリアル (null: 空の欄、
// 見つからない、読めない)。
//   形 (`shape`): 0 番の欄だけ。無ければ空 (= 白 x 描く色: これまでの灰色の形)。
//   モデル: モデル自身の材質 `own` の i 番を、欄 i があればそれに替える (空の欄はモデルのまま)。
//           モデルに材質が無くても 0 番の欄は使える (UseSlotZeroForBareModel)。own より多い欄は使わない。
// 何も替えないときは `own` をそのまま返す (`store` は使わない)。替えるときは `store` に作り、それを返す。
std::span<const space3d::DrawMaterial> MeshMaterials(bool shape, std::span<const space3d::DrawMaterial> own,
                                                     std::span<const space3d::DrawMaterial* const> slots,
                                                     std::vector<space3d::DrawMaterial>& store);

// 材質の無いモデル (OBJ だけ、など): その部品が 0 番の材質を使うようにする (0 番は無いので白のまま
// 描かれ、メッシュの 0 番のマテリアルを入れるとそれで塗る)。GPU に置く前に呼ぶ。
void UseSlotZeroForBareModel(space3d::MeshData& mesh);

// 書き出したゲームの .rmmat: 元のファイルに、焼いた絵 (スロットの順に 4 つ。path が空: なし) を
// "baked" として足したもの (game_x_3d/editor/ExportBake.cpp が作る)。
RM_STRUCT()
struct BakedMaterialPicture {
    RM_PROPERTY() std::string path;  // ゲームの中のパス ("Baked/<id>/0.dds")
    RM_PROPERTY() int sampling = 0;  // space3d::PackSampling (画像の取り込みの設定の読み方)
    RM_PROPERTY() std::string live;  // 映す絵 (.rmrt のアセット id): 焼かず、ゲームがカメラの今の絵を貼る (path は空)
    // シェーダーの絵の欄の名前 (スロットの 4 つの後ろに、シェーダーの絵の欄の分が続く。空: スロットの絵)。
    RM_PROPERTY() std::string name;
};
RM_STRUCT()
struct BakedMaterialPictures {
    RM_PROPERTY() std::vector<BakedMaterialPicture> baked;
};
// `bytes` (.rmmat の中身) に "baked" を足す / 読む (無い・読めない: 空)。
std::string WriteBakedMaterial(std::string_view bytes, const std::vector<BakedMaterialPicture>& pictures);
std::vector<BakedMaterialPicture> ReadBakedPictures(std::string_view bytes);

}  // namespace rm::game_x_3d
