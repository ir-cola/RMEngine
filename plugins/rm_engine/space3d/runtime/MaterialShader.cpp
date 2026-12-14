// マテリアルのシェーダー (.rmshader): MaterialShader.h を見ること。

#include "rm_engine/space3d/runtime/MaterialShader.h"

#include "rm_engine/space3d/runtime/Mesh.h"
#include "rm_engine/space3d/runtime/Renderer3D.h"
#include "rm_engine/space3d/runtime/SkyShader.h"

#include <format>
#include <regex>

namespace rm::space3d {

namespace {

// どのマテリアルのシェーダーでも使えるもの (欄とユーザーのコードの前に置く)。名前空間の外: エンジンの名前と
// 同じく、ユーザーのコードからそのまま見える。
constexpr char kMaterialPrelude[] = R"(
// --- マテリアルのシェーダー (MaterialShader.h) ---
cbuffer MaterialFrame : register(b4) {
    float4 materialFrame;  // x: 秒 (RenderFrame::time)
};
SamplerState materialSampler : register(s3);       // なめらか・繰り返し
SamplerState materialPixelSampler : register(s4);  // くっきり (ドット絵)・繰り返し
struct MaterialInput {
    float2 uv;              // 絵の uv (マテリアルの「絵の繰り返し」「絵のずらし」の後)
    float2 meshUv;          // メッシュの uv そのまま
    float3 position;        // ワールドでの場所
    float3 normal;          // 面の向き (ワールド。目の側。法線の絵で曲げる前)
    float3 toEye;           // 面から目への向き (長さ 1)
    float3 objectPosition;  // 物に付いた場所 (物の空間 x 大きさ。物が動いても回っても変わらない)
    float time;             // 秒
    float2 pixel;           // 画面のピクセル (左上が 0)
};
struct MaterialSurface {
    float3 color;     // 色 (線形の光)
    float alpha;      // 透け具合 (半透明: このとおり透ける / 切り抜き: しきい値より小さいと穴 / 不透明: 使わない)
    float metallic;   // 金属 0..1
    float roughness;  // ラフネス 0..1
    float3 normal;    // 面の向き (ワールド。法線の絵で曲げた後。長さはエンジンが 1 に直す)
    float3 emission;  // 自分で光る色 (線形の光。1 より大きくてよい)
};
)";

// MeshPS が呼ぶ所 (RendererShaders.cpp の kNoMaterial と同じ形)。欄の値を読み、ユーザーの関数を呼び、結果を戻す。
constexpr char kMaterialHookFirst[] = R"(
void MaterialHook(MeshOut i, float2 meshUv, float3 shape, float3 toEye, inout float4 base, inout float metal, inout float rough,
                  inout float3 n, inout float3 glow) {
)";
constexpr char kMaterialHookLast[] = R"(
    MaterialInput mi;
    mi.uv = i.uv;
    mi.meshUv = meshUv;
    mi.position = i.wpos;
    mi.normal = shape;
    mi.toEye = toEye;
    mi.objectPosition = i.ppos;
    mi.time = materialFrame.x;
    mi.pixel = i.pos.xy;
    MaterialSurface s;
    s.color = base.rgb;
    s.alpha = base.a;
    s.metallic = metal;
    s.roughness = rough;
    s.normal = n;
    s.emission = glow;
    UserMaterial::Material(mi, s);
    base.rgb = s.color;
    metal = saturate(s.metallic);
    rough = saturate(s.roughness);
    glow = s.emission;
    float len = length(s.normal);
    if (len > 1e-6) n = s.normal / len;
    if (paint.y > 0.5 && paint.y < 1.5) clip(s.alpha - paint.z);  // 切り抜き: シェーダーの透け具合でも穴にする
    if (paint.y > 1.5) base.a = s.alpha;                           // 半透明: シェーダーの透け具合で透ける
}
)";

constexpr char kNewMaterialShader[] = R"(// マテリアルのシェーダー (.rmshader): 物の表面の見た目を決める HLSL の関数 1 つ。
// マテリアルの「シェーダー」の欄でこのファイルを選ぶと、その物がこれで描かれます。保存するとすぐ変わり、
// 間違いはコンソールに出ます (直るまでは、シェーダーなしの見た目で描きます)。光・影・霧・仕上げはエンジンが行います。
//
// 欄 (インスペクターに出て、マテリアルごとに値を変えられる):
//   param 型 名前 = 初期値 [最小, 最大];   // ラベル
//   型: float float2 float3 float4 color int bool / texture (色の絵) texture_data (数の絵: マスク・ノイズ)
//   絵は 名前.Sample(materialSampler, i.uv) で読みます (くっきり: materialPixelSampler)。絵が無いと 0。
// unlit; と書くと光を当てません (色 + 発光がそのまま出る: 光る看板・ホログラム)。
//
// MaterialInput i (読むだけ):
//   i.uv  絵の uv (マテリアルの繰り返し・ずらしの後)    i.meshUv  メッシュの uv そのまま
//   i.position  ワールドの場所    i.normal  面の向き (法線の絵の前)    i.toEye  目への向き
//   i.objectPosition  物に付いた場所 (物が動いてもずれない)    i.time  秒    i.pixel  画面のピクセル
// MaterialSurface s (最初はマテリアルの欄から作った値。変えてよい):
//   s.color  色 (線形の光)    s.alpha  透け具合    s.metallic  金属    s.roughness  ラフネス
//   s.normal  面の向き (ワールド)    s.emission  自分で光る色 (線形の光)
// 使える関数: ToLinear(画面の色) -> 光 / ToScreen(光) -> 画面の色。

param color stripe = (1, 0.8, 0.2, 1);   // しまの色
param float count = 8 [1, 64];           // しまの数
param float speed = 0.5 [-5, 5];         // 流れる速さ

void Material(MaterialInput i, inout MaterialSurface s)
{
    float t = frac(i.uv.y * count + i.time * speed);
    s.color = lerp(s.color, stripe.rgb, step(0.5, t));
}
)";

}  // namespace

std::string Message(const MaterialShaderProblem& e) {
    std::string where = e.line > 0 ? std::format("{} 行目: ", e.line) : std::string();
    switch (e.kind) {
        case MaterialShaderProblemKind::BadLine: return where + "この行を読めません (param 型 名前 = 値; / unlit;)";
        case MaterialShaderProblemKind::UnknownType: return where + std::format("「{}」という型はありません", e.detail);
        case MaterialShaderProblemKind::BadName: return where + std::format("「{}」は名前に使えません (英字・数字・_ で、数字から始めない)", e.detail);
        case MaterialShaderProblemKind::SameName: return where + std::format("「{}」が 2 つあります", e.detail);
        case MaterialShaderProblemKind::BadValue: return where + std::format("値「{}」を読めません", e.detail);
        case MaterialShaderProblemKind::NoFunction: return where + "void Material(MaterialInput i, inout MaterialSurface s) がありません";
        case MaterialShaderProblemKind::TooManyValues: return where + std::format("数の欄は {} 個までです", kMaterialShaderValues);
        case MaterialShaderProblemKind::TooManyTextures: return where + std::format("絵の欄は {} 個までです", kMaterialShaderTextures);
    }
    return where;
}

MaterialShaderSource ParseMaterialShader(std::string_view text) {
    using shader::ParamProblem;
    MaterialShaderSource m;
    int lineNo = 0;
    auto problem = [&](MaterialShaderProblemKind kind, std::string detail = {}) { m.problems.push_back({lineNo, kind, std::move(detail)}); };
    uint32_t values = 0, textures = 0;
    size_t at = 0;
    while (at <= text.size()) {
        const size_t end = text.find('\n', at);
        const std::string_view raw = text.substr(at, end == std::string_view::npos ? std::string_view::npos : end - at);
        ++lineNo;
        std::string_view line = shader::Trim(raw);
        if (const size_t slash = line.find("//"); slash != std::string_view::npos && !shader::StartsWithWord(line, "param")) {
            line = shader::Trim(line.substr(0, slash));  // ("unlit;  // 光なし")
        }
        bool ours = true;
        if (line == "unlit;" || line == "unlit") {
            m.unlit = true;
        } else if (shader::StartsWithWord(line, "unlit")) {
            problem(MaterialShaderProblemKind::BadLine);
        } else if (shader::StartsWithWord(line, "param")) {
            shader::Param p;
            p.line = lineNo;
            std::string detail;
            switch (shader::ReadParam(line.substr(5), p, true, &detail)) {
                case ParamProblem::None: {
                    bool taken = false;
                    for (const shader::Param& q : m.params) taken = taken || q.name == p.name;
                    const bool texture = shader::IsTexture(p.type);
                    if (taken) {
                        problem(MaterialShaderProblemKind::SameName, p.name);
                    } else if (texture && textures >= kMaterialShaderTextures) {
                        problem(MaterialShaderProblemKind::TooManyTextures);
                    } else if (!texture && values >= kMaterialShaderValues) {
                        problem(MaterialShaderProblemKind::TooManyValues);
                    } else {
                        (texture ? textures : values) += 1;
                        m.params.push_back(std::move(p));
                    }
                    break;
                }
                case ParamProblem::BadLine: problem(MaterialShaderProblemKind::BadLine); break;
                case ParamProblem::UnknownType: problem(MaterialShaderProblemKind::UnknownType, detail); break;
                case ParamProblem::BadName: problem(MaterialShaderProblemKind::BadName, detail); break;
                case ParamProblem::BadValue: problem(MaterialShaderProblemKind::BadValue, detail); break;
            }
        } else {
            ours = false;
        }
        if (!ours) m.code.append(raw);
        if (end == std::string_view::npos) break;
        m.code.push_back('\n');
        at = end + 1;
    }
    static const std::regex kMaterial(R"(\bvoid\s+Material\s*\()"), kTime(R"(\.\s*time\b)");
    const std::string written = shader::WithoutComments(m.code);
    m.usesTime = std::regex_search(written, kTime);
    if (!std::regex_search(written, kMaterial)) {
        lineNo = 0;
        problem(MaterialShaderProblemKind::NoFunction);
    }
    return m;
}

std::string AssembleMaterial(const MaterialShaderSource& source, std::string_view fileName) {
    if (!source.problems.empty()) return {};
    std::string out = kMaterialPrelude;
    out += std::format("static const bool kMaterialUnlit = {};\n", source.unlit ? "true" : "false");
    out += "namespace UserMaterial {\n";
    std::string load;
    uint32_t value = 0, texture = 0;
    for (const shader::Param& p : source.params) {
        if (shader::IsTexture(p.type)) {
            out += std::format("Texture2D {} : register(t{});\n", p.name, kMaterialShaderFirstSlot + texture++);
        } else {
            out += std::format("static {} {};\n", shader::HlslType(p.type), p.name);
            load += std::format("    UserMaterial::{} = {};\n", p.name, shader::LoadFrom(p.type, std::format("things.Load(at + {})", value++)));
        }
    }
    out += HlslLineOne(fileName);
    out += source.code;
    out += "\n}\n";
    out += HlslLineOne("rm_material");
    out += kMaterialHookFirst;
    out += std::format("    const uint at = i.draw.y + {};  // (材質の数の後ろ: Renderer3D.h の kMaterialFloat4s)\n", kMaterialFloat4s);
    out += load;
    out += kMaterialHookLast;
    return out;
}

std::vector<std::array<float, 4>> PackMaterialValues(const MaterialShaderSource& source, const MaterialValueOf& valueOf) {
    std::vector<std::array<float, 4>> out;
    for (const shader::Param& p : source.params) {
        if (shader::IsTexture(p.type)) continue;
        const std::array<float, 4>* given = valueOf ? valueOf(p.name) : nullptr;
        std::array<float, 4> v = given ? *given : p.value;
        if (p.type == shader::ParamType::Color) {
            for (size_t k = 0; k < 3; ++k) v[k] = ScreenToLinear(v[k]);
        }
        out.push_back(v);
    }
    return out;
}

std::string_view NewMaterialShaderCode() { return kNewMaterialShader; }

}  // namespace rm::space3d
