#pragma once
// 3D 空間: マテリアルのシェーダー (.rmshader。docs/ROADMAP.md の 23)。物の表面の見た目を、ユーザーが HLSL の関数 1 つで
// 決める。光・影・骨・霧・仕上げ (トーンマップ) はエンジンのまま - 関数は「光を当てる前の面」を変えるだけ:
//
//   param color tint = (1, 0.5, 0, 1);   // 色合い         インスペクターの欄 (core/shader/ShaderParams.h。
//   param float speed = 1 [0, 10];       // 速さ           パーティクルの .rmfx と同じ書き方)
//   param texture pattern;               // 模様           絵 (texture: 色の絵 / texture_data: 数の絵)
//   unlit;                                                 書くと光を当てない (色 + 発光がそのまま出る)
//
//   void Material(MaterialInput i, inout MaterialSurface s) { s.color *= tint.rgb; }
//
// MaterialInput (読むだけ) と MaterialSurface (最初はマテリアルの欄 - 色・絵・金属・ラフネス・法線の絵・発光 - から
// エンジンが作った値。変えてよい) は kMaterialPrelude (MaterialShader.cpp) と NewMaterialShaderCode に書いてある。
// 欄と関数は名前空間 (UserMaterial) に入るので、エンジンの名前 (color, material ...) とぶつからない。
//
// 欄の値 (数) は物ごとの数 (Renderer の things_) の、その材質の数の後ろに float4 1 つずつ。絵は t48 から
// (kMaterialShaderFirstSlot)。秒は cbuffer MaterialFrame (b4)。サンプラーは materialSampler (s3: なめらか・繰り返し) と
// materialPixelSampler (s4: くっきり・繰り返し)。
// 純粋 (テキストだけ)。tests/TestMaterialShader.cpp が読み方を確かめ、組み立てたものをコンパイルする。

#include "core/shader/ShaderParams.h"

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace rm::space3d {

inline constexpr char kMaterialShaderExtension[] = ".rmshader";
inline constexpr uint32_t kMaterialShaderValues = 16;      // 数の欄の数の上限 (float4 1 つずつ)
inline constexpr uint32_t kMaterialShaderTextures = 8;     // 絵の欄の数の上限
inline constexpr uint32_t kMaterialShaderFirstSlot = 48;   // 絵の欄の最初の t の番号 (地形の t12..t47 の後)

enum class MaterialShaderProblemKind {
    BadLine,          // 読めない param / unlit の行
    UnknownType,      // detail: 型
    BadName,          // detail: 名前
    SameName,         // detail: 名前 (同じ名前の欄が 2 つ)
    BadValue,         // detail: 書かれていたもの
    NoFunction,       // void Material(...) が無い
    TooManyValues,    // 数の欄が kMaterialShaderValues より多い
    TooManyTextures,  // 絵の欄が kMaterialShaderTextures より多い
};
struct MaterialShaderProblem {
    int line = 0;  // 0: ファイル全体
    MaterialShaderProblemKind kind = MaterialShaderProblemKind::BadLine;
    std::string detail;
};
std::string Message(const MaterialShaderProblem& p);  // 日本語 (コンソール用)

struct MaterialShaderSource {
    std::vector<shader::Param> params;  // 欄 (書いた順。数の欄と絵の欄が混ざる)
    bool unlit = false;                 // 光を当てない
    bool usesTime = false;              // コードが i.time を読む (エディターは描き続ける)
    std::string code;                   // 残った HLSL (エンジンの行は空にしてある: コンパイラーの行番号がファイルのまま)
    std::vector<MaterialShaderProblem> problems;
};

MaterialShaderSource ParseMaterialShader(std::string_view text);

// レンダラーのシェーダーに差し込むマテリアルの部分 (RendererShaders.h の RendererShaderText の `material`): 欄の宣言、
// ユーザーのコード (`#line 1 "<fileName>"` 付き: コンパイラーのメッセージがそのファイルと行を示す)、MeshPS が呼ぶ
// MaterialHook。問題のある元 (problems が空でない) は組み立てない (空を返す)。
std::string AssembleMaterial(const MaterialShaderSource& source, std::string_view fileName);

// 数の欄の、物ごとの数の並び (float4 1 つずつ、書いた順。絵の欄は入らない)。`valueOf`: 欄の今の値 (null を返す: 初期値)。
// color は画面の色として持ち、ここで線形の光に直す (アルファはそのまま)。
using MaterialValueOf = std::function<const std::array<float, 4>*(std::string_view name)>;
std::vector<std::array<float, 4>> PackMaterialValues(const MaterialShaderSource& source, const MaterialValueOf& valueOf = {});

// 新しい .rmshader の中身: 出発点になる短いシェーダー。コメントに、使えるものを書いてある。
std::string_view NewMaterialShaderCode();

}  // namespace rm::space3d
