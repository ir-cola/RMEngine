// マテリアルのシェーダー (.rmshader: space3d/runtime/MaterialShader.h) のテスト: param 行と unlit; の読み方、
// 間違いの見つけ方 (行の番号つき)、欄の数の上限、組み立てたものがレンダラーのシェーダーとしてコンパイルできるか
// (D3DCompile、描くときと同じやり方。見本のシェーダーも)、欄の値の並べ方 (色は線形の光に)、マテリアルの
// 値を名前で引くこと (game_x_3d/runtime/MaterialShaders.h の ApplyMaterialShader) と、その保存。
// パーティクルと同じ param の読み方 (core/shader/ShaderParams.h) も確かめる。

#include "Test.h"

#include "core/shader/ShaderParams.h"
#include "rm_engine/game_x_3d/runtime/Material.h"
#include "rm_engine/game_x_3d/runtime/MaterialShaders.h"
#include "rm_engine/space3d/runtime/MaterialShader.h"
#include "rm_engine/space3d/runtime/RendererShaders.h"
#include "rm_engine/space3d/runtime/Texture.h"

#include <d3dcompiler.h>
#include <wrl/client.h>

#include <cmath>
#include <format>
#include <fstream>
#include <iterator>
#include <string>

using namespace rm;
using space3d::MaterialShaderProblemKind;

namespace {

bool Near(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) < eps; }

bool Compiles(const std::string& hlsl, const char* entry, const char* target, std::string* error = nullptr) {
    Microsoft::WRL::ComPtr<ID3DBlob> code, errors;
    const HRESULT hr = D3DCompile(hlsl.data(), hlsl.size(), "material", nullptr, nullptr, entry, target, D3DCOMPILE_ENABLE_STRICTNESS, 0, &code, &errors);
    if (FAILED(hr) && error && errors) *error = static_cast<const char*>(errors->GetBufferPointer());
    return SUCCEEDED(hr);
}

// `source` を組み立てて、MeshPS としてコンパイルする (面の塗り `surface` も入れて)。
bool MeshCompiles(const std::string& source, std::string* error = nullptr, std::string_view surface = {}) {
    const space3d::MaterialShaderSource s = space3d::ParseMaterialShader(source);
    if (!s.problems.empty()) return false;
    return Compiles(space3d::RendererShaderText(surface, space3d::AssembleMaterial(s, "Test.rmshader")), "MeshPS", "ps_4_0", error);
}

bool HasProblem(const space3d::MaterialShaderSource& s, MaterialShaderProblemKind kind, int line) {
    for (const auto& p : s.problems) {
        if (p.kind == kind && p.line == line) return true;
    }
    return false;
}

constexpr char kFunction[] = "void Material(MaterialInput i, inout MaterialSurface s) { }\n";

}  // namespace

RM_TEST(MaterialShader_ReadsParamsAndUnlit) {
    const std::string text = std::string(
                                 "param color tint = (1, 0.5, 0, 1);  // 色合い\n"
                                 "param float speed = 2 [0, 10];  // 速さ\n"
                                 "param texture pattern;\n"
                                 "param texture_data mask;\n"
                                 "unlit;  // 光なし\n") +
                             "void Material(MaterialInput i, inout MaterialSurface s) { s.color *= tint.rgb * speed; }\n";
    const auto s = space3d::ParseMaterialShader(text);
    CHECK(s.problems.empty());
    CHECK(s.unlit);
    CHECK(!s.usesTime);
    CHECK(s.params.size() == 4);
    CHECK(s.params[0].name == "tint" && s.params[0].type == shader::ParamType::Color && s.params[0].label == "色合い");
    CHECK(Near(s.params[0].value[1], 0.5f));
    CHECK(s.params[1].hasRange && Near(s.params[1].max, 10) && Near(s.params[1].value[0], 2));
    CHECK(s.params[2].type == shader::ParamType::Texture && s.params[3].type == shader::ParamType::DataTexture);
    CHECK(s.params[1].line == 2);
    // エンジンの行は空にしてある (コンパイラーの行番号がファイルのまま): 関数は 6 行目のまま。
    size_t lines = 0;
    for (char c : s.code) lines += c == '\n' ? 1 : 0;
    CHECK(lines == 6);
    CHECK(s.code.find("void Material") != std::string::npos && s.code.find("param") == std::string::npos);
}

RM_TEST(MaterialShader_FindsTimeAndFunction) {
    CHECK(space3d::ParseMaterialShader("void Material(MaterialInput i, inout MaterialSurface s) { s.color *= frac(i.time); }").usesTime);
    // コメントの中の time は数えない。
    CHECK(!space3d::ParseMaterialShader("// i.time を使うと動く\nvoid Material(MaterialInput i, inout MaterialSurface s) { }").usesTime);
    const auto none = space3d::ParseMaterialShader("param float a = 1;\nfloat4 Other() { return 0; }\n");
    CHECK(HasProblem(none, MaterialShaderProblemKind::NoFunction, 0));
    CHECK(space3d::AssembleMaterial(none, "x.rmshader").empty());  // (間違いのあるものは組み立てない)
}

RM_TEST(MaterialShader_ReportsBadLinesWithLineNumbers) {
    const std::string text = std::string("param float a = 1;\n"
                                         "param float a = 2;\n"
                                         "param vector b = 1;\n"
                                         "param float 3c = 1;\n"
                                         "param float d = (1, x);\n"
                                         "unlit please;\n") +
                             kFunction;
    const auto s = space3d::ParseMaterialShader(text);
    CHECK(HasProblem(s, MaterialShaderProblemKind::SameName, 2));
    CHECK(HasProblem(s, MaterialShaderProblemKind::UnknownType, 3));
    CHECK(HasProblem(s, MaterialShaderProblemKind::BadName, 4));
    CHECK(HasProblem(s, MaterialShaderProblemKind::BadValue, 5));
    CHECK(HasProblem(s, MaterialShaderProblemKind::BadLine, 6));
    for (const auto& p : s.problems) CHECK(!space3d::Message(p).empty());
}

RM_TEST(MaterialShader_LimitsFieldCounts) {
    std::string values, textures;
    for (uint32_t k = 0; k <= space3d::kMaterialShaderValues; ++k) values += std::format("param float v{} = 0;\n", k);
    for (uint32_t k = 0; k <= space3d::kMaterialShaderTextures; ++k) textures += std::format("param texture t{};\n", k);
    const auto a = space3d::ParseMaterialShader(values + kFunction);
    CHECK(HasProblem(a, MaterialShaderProblemKind::TooManyValues, static_cast<int>(space3d::kMaterialShaderValues) + 1));
    const auto b = space3d::ParseMaterialShader(textures + kFunction);
    CHECK(HasProblem(b, MaterialShaderProblemKind::TooManyTextures, static_cast<int>(space3d::kMaterialShaderTextures) + 1));
}

RM_TEST(MaterialShader_AssembledShaderCompiles) {
    std::string error;
    // 見本 (「新しいシェーダーを作る」が書くもの)。
    CHECK(MeshCompiles(std::string(space3d::NewMaterialShaderCode()), &error));
    // どの型の欄も、絵の欄 2 つも、光なしも。欄の名前がエンジンの名前 (color, material) と同じでもよい。
    const std::string all = std::string(
                                "param color color = (1, 0, 0, 1);\n"
                                "param float material = 1;\n"
                                "param float2 f2 = (1, 2);\n"
                                "param float3 f3 = (1, 2, 3);\n"
                                "param float4 f4 = (1, 2, 3, 4);\n"
                                "param int count = 3;\n"
                                "param bool on = true;\n"
                                "param texture pattern;\n"
                                "param texture_data mask;\n"
                                "unlit;\n") +
                            "void Material(MaterialInput i, inout MaterialSurface s) {\n"
                            "    float4 p = pattern.Sample(materialSampler, i.uv);\n"
                            "    float m = mask.Sample(materialPixelSampler, i.meshUv).r;\n"
                            "    s.color = color.rgb * material * p.rgb + f3 * f2.x * f4.w * count * (on ? 1 : 0) * m;\n"
                            "    s.alpha = p.a; s.metallic = 0; s.roughness = 1;\n"
                            "    s.normal = i.normal; s.emission = ToLinear(float3(i.objectPosition.x, i.position.y, i.toEye.z)) * frac(i.time + i.pixel.x);\n"
                            "}\n";
    CHECK(MeshCompiles(all, &error));
    // 面の塗り (天候の濡れ) と一緒でも。
    CHECK(MeshCompiles(all, &error, "void Surface(inout float3 albedo, inout float rough, float metal, float3 wpos, float3 n, float3 ppos, float3 pn) { rough *= 0.5; }\n"));
    // コンパイラーのメッセージは .rmshader のファイルと行を指す。
    std::string bad;
    CHECK(!MeshCompiles(std::string("param float a = 1;\n\nvoid Material(MaterialInput i, inout MaterialSurface s) {\n  s.color = nothing;\n}\n"), &bad));
    CHECK(bad.find("Test.rmshader(4") != std::string::npos);
}

RM_TEST(MaterialShader_SampleHologramCompiles) {
    // 見本 (docs/samples/shaders/Hologram.rmshader: tools/check_export.ps1 も書き出したゲームで使う)。
    std::ifstream in(rmtest::RepoRoot() / "docs" / "samples" / "shaders" / "Hologram.rmshader", std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(!text.empty());
    const auto s = space3d::ParseMaterialShader(text);
    CHECK(s.problems.empty() && s.unlit && s.usesTime && s.params.size() == 6);
    std::string error;
    CHECK(MeshCompiles(text, &error));
}

RM_TEST(MaterialShader_PacksValuesWithLinearColors) {
    const auto s = space3d::ParseMaterialShader(std::string("param color c = (0.5, 1, 0, 0.25);\nparam texture t;\nparam float2 f = (3, 4);\n") + kFunction);
    CHECK(s.problems.empty());
    const auto packed = space3d::PackMaterialValues(s);
    CHECK(packed.size() == 2);  // (絵の欄は入らない)
    CHECK(Near(packed[0][0], space3d::ScreenToLinear(0.5f)) && Near(packed[0][1], 1) && Near(packed[0][3], 0.25f));
    CHECK(Near(packed[1][0], 3) && Near(packed[1][1], 4));
    const std::array<float, 4> given{7, 8, 0, 0};
    const auto changed = space3d::PackMaterialValues(s, [&](std::string_view name) { return name == "f" ? &given : nullptr; });
    CHECK(Near(changed[1][0], 7) && Near(changed[1][1], 8));
}

RM_TEST(MaterialShader_MaterialValuesByName) {
    game_x_3d::Material m;
    CHECK(game_x_3d::ShaderValueOf(m, "speed") == nullptr);
    game_x_3d::ShaderValueFor(m, "speed").value = {3, 0, 0, 0};
    game_x_3d::ShaderValueFor(m, "speed").value.r = 4;  // (同じ名前は同じ値)
    game_x_3d::ShaderValueFor(m, "pattern").image = AssetRef{"0123456789abcdef0123456789abcdef"};
    CHECK(m.shaderValues.size() == 2);
    m.shader = AssetRef{"fedcba9876543210fedcba9876543210"};
    // 保存して読み直しても同じ (知らない欄の値 - シェーダーに無い名前 - も残る)。
    game_x_3d::ShaderValueFor(m, "gone").value = {1, 2, 3, 4};
    std::string err;
    const auto back = game_x_3d::ReadMaterial(game_x_3d::WriteMaterial(m), &err);
    CHECK(back.has_value());
    CHECK(back->shader.guid == m.shader.guid);
    CHECK(back->shaderValues.size() == 3);
    CHECK(Near(game_x_3d::ShaderValueOf(*back, "speed")->value.r, 4));
    CHECK(game_x_3d::ShaderValueOf(*back, "pattern")->image.guid == "0123456789abcdef0123456789abcdef");
    CHECK(Near(game_x_3d::ShaderValueOf(*back, "gone")->value.a, 4));
    // シェーダーの無い前のマテリアルも読める (欄は空)。
    const auto old = game_x_3d::ReadMaterial(R"({"kind": "rm_engine.material", "format": 1, "metallic": 0.5})", &err);
    CHECK(old.has_value() && old->shader.Empty() && old->shaderValues.empty());
}

RM_TEST(MaterialShader_ApplyUsesMaterialValuesThenDefaults) {
    game_x_3d::LoadedMaterialShader loaded;
    loaded.source = space3d::ParseMaterialShader(std::string("param float a = 1;\nparam texture t1;\nparam float b = 2;\nparam texture t2;\n") + kFunction);
    CHECK(loaded.source.problems.empty());
    game_x_3d::Material m;
    game_x_3d::ShaderValueFor(m, "b").value = {5, 0, 0, 0};
    game_x_3d::ShaderValueFor(m, "t2").image = AssetRef{"0123456789abcdef0123456789abcdef"};
    space3d::DrawMaterial d;
    size_t asked = 0, askedIndex = 99;
    game_x_3d::ApplyMaterialShader(d, m, loaded, [&](const shader::Param& p, const AssetRef& image, size_t index) -> space3d::TextureRef {
        ++asked;
        askedIndex = index;
        CHECK(p.name == "t2" && image.guid == "0123456789abcdef0123456789abcdef");
        return nullptr;
    });
    CHECK(d.shader.values.size() == 2);
    CHECK(Near(d.shader.values[0][0], 1));  // (値の無い欄: シェーダーの初期値)
    CHECK(Near(d.shader.values[1][0], 5));
    CHECK(asked == 1 && askedIndex == 1);  // (画像の無い絵の欄は尋ねない。番号は絵の欄の中の順)
}

RM_TEST(ShaderParams_SharedReader) {
    shader::Param p;
    std::string detail;
    CHECK(shader::ReadParam(" float3 dir = (0, 1, 0) [-1, 1];  // 向き", p, false, &detail) == shader::ParamProblem::None);
    CHECK(p.type == shader::ParamType::Float3 && p.name == "dir" && Near(p.value[1], 1) && p.hasRange && p.label == "向き");
    // 絵の型は、許したときだけ。
    CHECK(shader::ReadParam(" texture pic;", p, false, &detail) == shader::ParamProblem::UnknownType);
    CHECK(shader::ReadParam(" texture pic;", p, true, &detail) == shader::ParamProblem::None);
    CHECK(shader::IsTexture(p.type));
    CHECK(std::string(shader::HlslType(shader::ParamType::Color)) == "float4");
    CHECK(shader::Components(shader::ParamType::Float2) == 2);
}
