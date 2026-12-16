#pragma once
// ゲーム制作 × 3D - マテリアルの「シェーダー」の欄 (.rmshader: space3d/runtime/MaterialShader.h) を描けるようにする:
// ファイルを読み、組み立て、GPU のプログラムにして覚えておく (シェーダーのファイルごとに 1 つ)。エディターの
// シーンビューと書き出したゲームが同じこれを通る (描き方は 1 本)。ファイルの出どころは呼ぶ側が言う (Sources:
// エディターのファイル / ゲームの .rmpak)。
//
//   MaterialShaders shaders;                                       // 絵の持ち主ごとに 1 つ
//   space3d::DrawMaterial d = MaterialLook(material, pictures);
//   if (const auto* s = shaders.Get(renderer, material.shader, sources)) ApplyMaterialShader(d, material, *s, picture);
//
// 間違い (欄の書き方・コンパイラーのメッセージ) はコンソールに 1 度だけ出し、その材質はエンジンの塗りで描く。

#include "base/Ref.h"
#include "rm_engine/game_x_3d/runtime/Material.h"
#include "rm_engine/space3d/runtime/MaterialShader.h"
#include "rm_engine/space3d/runtime/Renderer3D.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace rm::game_x_3d {

// GPU に置いたマテリアルのシェーダー 1 つ。
struct LoadedMaterialShader {
    space3d::MaterialShaderSource source;                       // 読んだもの (欄の並び・光なし・時間を使うか)
    std::shared_ptr<const space3d::MaterialProgram> program;    // null にはならない (作れないものは Get が null を返す)
};

class MaterialShaders {
public:
    struct Sources {
        std::function<std::optional<std::string>(const AssetRef&)> code;  // .rmshader の中身 (無い: nullopt)
        std::function<std::string(const AssetRef&)> name;                 // メッセージ用の名前 (ファイルの名前)
        double readEvery = 0.25;  // 読み直す間隔 (秒。テキストエディターで保存した編集が出る)。< 0: 1 度だけ
        double now = 0;           // 秒 (readEvery 用。始まりはどこでもよい)
    };

    // `ref` のシェーダー。null: 空の欄、見つからない、間違いがある (どれも 1 度だけコンソールに)。
    const LoadedMaterialShader* Get(space3d::Renderer& renderer, const AssetRef& ref, const Sources& sources);
    // 覚えたものを全部捨てる (GPU のデバイスが変わったとき)。
    void Clear();

private:
    struct Entry {
        std::optional<std::string> code;   // 最後に読んだ中身
        std::optional<std::string> built;  // loaded を作った (作ろうとした) 中身
        double readAt = -1e9;
        bool tried = false;
        std::optional<LoadedMaterialShader> loaded;
    };
    std::unordered_map<std::string, Entry> entries_;  // アセットの id ごと
    std::unordered_set<std::string> told_;            // 1 度だけ出したメッセージ
};

// 材質の絵の欄 `index` (シェーダーに書いた絵の欄の何番目か) の画像 `image` を GPU に (null: 無い・読めない - 0 として読む)。
using MaterialShaderPictureSource = std::function<space3d::TextureRef(const shader::Param& param, const AssetRef& image, size_t index)>;

// `d` (MaterialLook が作ったもの) を、シェーダー `s` で描くようにする: 数の欄の値 (マテリアルの値、無ければシェーダーの
// 初期値) と絵の欄。純粋 (`picture` のほかは GPU に触らない)。
void ApplyMaterialShader(space3d::DrawMaterial& d, const Material& m, const LoadedMaterialShader& s, const MaterialShaderPictureSource& picture = {});

}  // namespace rm::game_x_3d
