#pragma once
// シェーダーの欄の宣言 (param 行): エンジンが読む HLSL の独自の 1 行。パーティクルのモジュール (.rmfx) と
// マテリアルのシェーダー (.rmshader) が同じ書き方で、同じこのコードで読む (憲法 2)。
//
//   param float  strength = 1.0 [0, 10];   // 強さ        型、名前、初期値、あれば [最小, 最大]、// の後ろがラベル
//   param float3 direction = (1, 0, 0);    // 向き
//   param color  tint = (1, 0.5, 0, 1);    // 色          (色として見せる float4)
//   param texture pattern;                 // 模様        色の絵 (sRGB。読めるのはマテリアルだけ)
//   param texture_data mask;               // 型の絵      数の絵 (線形のまま。読めるのはマテリアルだけ)
//
// 型: float float2 float3 float4 color int bool (+ texture texture_data)。値は "1, 2, 3" / "(1, 2, 3)" /
// "float3(1, 2, 3)" / "{1, 2, 3}"、1 つだけ書くと全部にその値。どのソフトの言葉も知らない。
// 純粋 - tests/TestParticles.cpp と tests/TestMaterialShader.cpp でテストする。

#include <array>
#include <string>
#include <string_view>

namespace rm::shader {

enum class ParamType { Float, Float2, Float3, Float4, Color, Int, Bool, Texture, DataTexture };

// この型の param が数値いくつ分か (1〜4。絵: 0)。
int Components(ParamType type);
bool IsTexture(ParamType type);
// HLSL での型 ("float3"、color は "float4"。絵: "Texture2D")。
const char* HlslType(ParamType type);
// float4 1 つ (`float4Expression`) からその型の値を取り出す HLSL ("P[3].xy"、int は丸める、bool は 0 でない)。
std::string LoadFrom(ParamType type, std::string_view float4Expression);

struct Param {
    std::string name;
    ParamType type = ParamType::Float;
    std::array<float, 4> value{};  // 初期値 (color は書いていなければ白)
    std::string label;             // // の後ろ; 空: 名前
    bool hasRange = false;
    float min = 0, max = 0;
    int line = 0;  // 1 始まり
};

// param 行の何が間違っているか。
enum class ParamProblem {
    None,
    BadLine,      // 読めない (; が無い・形が違う)
    UnknownType,  // detail: 型
    BadName,      // detail: 名前 (a-z A-Z 0-9 _ 以外、または数字で始まる)
    BadValue,     // detail: 書かれていたもの
};

// `param` の後ろ (`rest`: " float strength = 1.0 [0, 10];  // 強さ") を `out` に読む。`textures`: 絵の型も受け付けるか。
// 名前が他の欄と同じかは呼ぶ側が調べる。
ParamProblem ReadParam(std::string_view rest, Param& out, bool textures, std::string* detail);

// --- 独自の行を読むのに使う小さな道具 ---
std::string_view Trim(std::string_view s);
// 行が `word` + 空白で始まるか ("param float x;" は "param" で始まる)。
bool StartsWithWord(std::string_view line, std::string_view word);
bool IsName(std::string_view s);
// コメント (行末までの // と /* ... */) を除いたコード: 本当に書いてあるもの (関数があるかを調べるのに)。
std::string WithoutComments(std::string_view code);

}  // namespace rm::shader
