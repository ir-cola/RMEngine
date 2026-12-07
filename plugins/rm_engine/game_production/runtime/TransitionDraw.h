#pragma once
// シーンの切り替えの演出を描く 1 本 (docs/SCENE_TRANSITION.md 5 章。憲法 3): エディターのゲームビュー (Play と試し見) と
// 書き出したゲームが、ゲームの UI を描いた後 (一番上) でこれを呼ぶ。何を描くか (幕の濃さ・形・破片) は LookOf と
// TransitionShapes (純粋) が決め、ここは Direct2D にするだけ。
//
//   前の画面: 頼んだフレームに、描き終えた画面から演出の場所を写す (ID2D1Bitmap1::CopyFromBitmap)。
//   削る・割る: その絵のビットマップブラシで多角形を塗る。モザイク: 縮めて (平均) から一番近いピクセルで戻す (Scale エフェクト 2 つ)。
//   絵で切る: 絵の明るさを ColorMatrix で濃さにし、AlphaMask で前の画面に掛ける。

#include "rm_engine/game_production/runtime/GameDraw.h"
#include "rm_engine/game_production/runtime/Transition.h"
#include "rm_engine/game_production/runtime/TransitionShapes.h"

#include <d2d1_1.h>
#include <wrl/client.h>

#include <cstdint>
#include <string>
#include <vector>

namespace rm::game_production {

class TransitionDrawer {
public:
    // 演出を f の場所 (x, y, width, height。ゲームの画面 f.screen を表す) に描く。演出が無ければ何もしない
    // (写した絵も捨てる)。f.asset は絵で切るの絵を読む。
    void Draw(const ScreenDrawFrame& f, const TransitionRun& run);
    // 写した画面・破片・絵を全部捨てる (■ / Play の始め / 試し見の始め)。
    void Reset();

private:
    template <class T>
    using Com = Microsoft::WRL::ComPtr<T>;
    struct Area {
        float x = 0, y = 0, w = 0, h = 0;
    };
    // dc に今描いてあるもののうち、area (DIPs) を into に写す。dipSize: 写した絵の DIP の大きさ。
    bool CopyArea(ID2D1DeviceContext* dc, const Area& area, Com<ID2D1Bitmap1>& into);
    ID2D1SolidColorBrush* Brush(ID2D1DeviceContext* dc, D2D1_COLOR_F color);
    Com<ID2D1BitmapBrush1> PictureBrush(ID2D1DeviceContext* dc, ID2D1Bitmap1* bitmap, const Area& area);
    Com<ID2D1PathGeometry> Shape(ID2D1Factory* factory, const Polygon& poly, const Polygon* hole);
    ID2D1Bitmap* RuleImage(const ScreenDrawFrame& f);
    void DrawMosaic(ID2D1DeviceContext* dc, const Area& area, const D2D1_MATRIX_3X2_F& old, float cell);
    void DrawRule(ID2D1DeviceContext* dc, const ScreenDrawFrame& f, const Area& area, const D2D1_MATRIX_3X2_F& old, float amount, float softness);
    void DrawCrack(ID2D1DeviceContext* dc, const Area& area, const D2D1_MATRIX_3X2_F& old, const TransitionRun& run, float amount);

    uint64_t generation_ = 0;
    ID2D1DeviceContext* owner_ = nullptr;  // (ビットマップはこの dc のデバイスのもの)
    Com<ID2D1SolidColorBrush> brush_;
    Com<ID2D1Bitmap1> snapshot_;  // 前の画面 (snapSerial_ の演出のもの)
    uint64_t snapSerial_ = 0;
    Com<ID2D1Bitmap1> live_;      // 今の画面 (スライドとモザイクがフレームごとに写す)
    // 画面割れ: 演出ごとに作る破片と、その形。
    uint64_t shardSerial_ = 0;
    float shardW_ = 0, shardH_ = 0;
    std::vector<Shard> shards_;
    std::vector<Com<ID2D1PathGeometry>> shardShapes_;
    // 絵で切る: 読んだ絵 (id ごとに 1 回だけ試す)。
    std::string ruleId_;
    bool ruleTried_ = false;
    Com<ID2D1Bitmap> rule_;
    Com<ID2D1Effect> down_, up_, stretch_, luminance_, mask_;
    bool toldCopy_ = false;
};

}  // namespace rm::game_production
