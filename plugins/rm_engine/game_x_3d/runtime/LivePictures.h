#pragma once
// 映す絵 (game_production/runtime/RenderPicture.h: カメラの絵) をマテリアルの色の絵・発光の絵として貼るもの
// (docs/SPLIT_SCREEN.md)。描き手 (書き出したゲーム・シーンビュー) ごとに 1 つ: 映す絵の GPU の絵 (B8G8R8A8_UNORM) を、
// sRGB として読める貼る絵 (Renderer::MakeLivePicture) に毎フレーム写す。

#include "rm_engine/game_production/runtime/RenderPicture.h"
#include "rm_engine/space3d/runtime/Renderer3D.h"

#include <cstdint>
#include <string>
#include <unordered_map>

namespace rm::game_x_3d {

class LivePictures {
public:
    // 映す絵 `guid` を貼る絵 (無ければ作る。大きさは映す絵のアセットから: 変わったら作り直す)。null: 映す絵が読めない・作れない。
    space3d::TextureRef Get(const std::string& guid, space3d::Renderer& renderer, game_production::PictureTargets* targets,
                            const game_production::PictureTargets::AssetBytes& asset);
    // 描き込まれている映す絵を、それぞれの貼る絵に写す (描く前に、毎フレーム)。
    void Refresh(ID3D11DeviceContext* ctx, game_production::PictureTargets* targets);
    // 映す絵 `guid` に今描き込んだ絵 `from` を写す (同じフレームのほかのカメラの絵に出る)。
    void Refresh(ID3D11DeviceContext* ctx, const std::string& guid, ID3D11Texture2D* from);
    // GPU が作り直された: 全部捨てる。
    void Clear() {
        map_.clear();
        failed_.clear();
    }

private:
    std::unordered_map<std::string, space3d::TextureRef> map_;
    std::unordered_map<std::string, uint64_t> failed_;  // 作れなかった大きさ (幅 << 32 | 高さ: 同じ大きさでは作り直さない)
};

}  // namespace rm::game_x_3d
