#pragma once
// 映す絵 (docs/SPLIT_SCREEN.md): カメラの「映し方」の「映す絵」が描き込む絵のアセット (.rmrt。Unity の Render Texture)。
// ファイルは大きさだけ ({"kind": "rm_engine.render_picture", "format": 1, "width": 512, "height": 512})。UI の画像・
// マテリアルの絵の欄がこのアセットを画像として選ぶと、そのカメラの今の絵が出る。
//
// GPU の絵 (PictureTargets) はゲーム 1 つ (エディターのゲーム・書き出したゲーム) に 1 組: 描き手 (3D・2D) が描き込み、
// ゲーム UI とマテリアルが読む。どれも ScreenDrawFrame / GameDrawFrame / SceneViewHost の `pictures` で同じものを見る。

#include "base/Ref.h"
#include "core/reflect/Data.h"
#include "core/reflect/Reflect.h"
#include "platform/Gfx.h"

#include <d2d1_1.h>
#include <d3d11.h>
#include <wrl/client.h>

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace rm::game_production {

inline constexpr char kRenderPictureKind[] = "rm_engine.render_picture";
inline constexpr char kRenderPictureExtension[] = ".rmrt";

RM_STRUCT(Label="映す絵")
struct RenderPicture {
    RM_PROPERTY() std::string kind = kRenderPictureKind;  // ファイルの種類 (インスペクターには出ない)
    RM_PROPERTY() int format = 1;
    RM_PROPERTY(Edit, Label="幅", Tooltip="絵の幅 (ピクセル)。大きいほどくっきりしますが、描くのが重くなります", Min=16, Max=4096) int width = 512;
    RM_PROPERTY(Edit, Label="高さ", Tooltip="絵の高さ (ピクセル)", Min=16, Max=4096) int height = 512;
};

// 読む (読めない・映す絵でない: nullopt と *error に日本語)。大きさは 16〜4096 に切り詰める。
std::optional<RenderPicture> ReadRenderPicture(std::string_view bytes, std::string* error, reflect::Unknowns* unknowns = nullptr);
std::string WriteRenderPicture(const RenderPicture& picture, const reflect::Unknowns* unknowns = nullptr);
// 拡張子が映す絵のもの (".rmrt"。大文字小文字は問わない)。
bool IsRenderPictureFile(std::string_view fileName);

// ゲームの映す絵の GPU の絵 (アセット id ごとに 1 枚)。UI のスレッドだけで使う。
class PictureTargets {
public:
    struct Target {
        uint32_t width = 0, height = 0;
        // B8G8R8A8_UNORM (色は sRGB のまま: Direct2D と同じ)。描き先 (RT) にも、読む絵 (SRV) にもなる。
        Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
        // その Direct2D の形 (UI の画像が描く。2D の描き手はこれを描き先にする)。
        Microsoft::WRL::ComPtr<ID2D1Bitmap1> bitmap;
        uint64_t written = 0;  // 最後に描き込んだフレーム (Frame。0: まだ - 黒)
    };
    using AssetBytes = std::function<std::optional<std::string>(const AssetRef&)>;

    // ゲームの 1 フレームの始め (どの描き手よりも先に): フレームを数え、GPU が作り直されていたら全部捨てる。
    // `rereadSeconds` > 0: 大きさをその秒ごとに読み直す (エディター: 映す絵のインスペクターでの変更)。
    void BeginFrame(platform::Gfx& gfx, double now = 0, double rereadSeconds = -1);
    uint64_t Frame() const { return frame_; }
    // 映す絵のアセット `guid` の絵 (無ければ作る。大きさが変わったら作り直す)。null: そのアセットが読めない・作れない
    // (1 度だけ知らせる)。描き込んだら `written = Frame()` にすること。
    Target* Get(const std::string& guid, const AssetBytes& asset, platform::Gfx& gfx, ID2D1DeviceContext* dc);
    // 今ある絵 (null: 無い - まだ誰も描いていない)。
    Target* Find(std::string_view guid);
    // 映す絵の大きさ (読めない: nullopt)。絵を作らない。
    std::optional<RenderPicture> SizeOf(const std::string& guid, const AssetBytes& asset);
    // Direct2D でこの絵に描く: `dc` と同じデバイスの別の描き場 (描いている途中の `dc` の切り抜きや変換に
    // 関わらない) をこの絵に向けて BeginDraw したもの (96 DPI: 1 DIP = 1 ピクセル。null: 作れない)。
    // 描き終えたら EndDrawing (EndDraw して `written = Frame()`)。
    ID2D1DeviceContext* BeginDrawing(Target& target, ID2D1DeviceContext* dc);
    void EndDrawing(Target& target);

private:
    struct Entry {
        Target target;
        std::optional<RenderPicture> size;
        double readAt = -1e9;
        bool told = false;
    };
    std::unordered_map<std::string, Entry> map_;
    Microsoft::WRL::ComPtr<ID2D1DeviceContext> aside_;  // BeginDrawing の描き場
    Microsoft::WRL::ComPtr<ID2D1Device> asideDevice_;   // (それを作ったデバイス)
    uint64_t generation_ = 0;
    uint64_t frame_ = 0;
    double now_ = 0, reread_ = -1;
};

}  // namespace rm::game_production
