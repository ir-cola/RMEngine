# スクリプトから (rm::Vehicle)

`#include "RMVehicle.h"` で使えます。

```cpp
#include "RMVehicle.h"

rm::Vehicle::SetInput(car, accel, steer);            // アクセル (-1..1。- でバック)・ハンドル (-1..1。+ が右)
rm::Vehicle::SetInput(car, 0, 0, 1.0f);              // ブレーキ (0..1)
rm::Vehicle::SetInput(car, 0, 0, 0, 1.0f);           // ハンドブレーキ (0..1)
rm::Vehicle::SetGear(car, 2);                        // ギアが「手で替える」のとき (1..: 前・-1: バック・0: ニュートラル)
rm::Vehicle::State s = rm::Vehicle::GetState(car);   // s.speed (m/s)・s.rpm (自転車: こぐ速さ)・s.gear・s.wheelsOnGround・s.running・s.kind
rm::Vehicle::SetFlight(plane, 1.0f, pitch, roll, yaw); // 飛行機: 推力 0..1・機首 (+ 上げる)・傾き (+ 右)・向き (+ 右)
                                                       // s.throttle・s.altitude (重心の高さ)。地上のブレーキは SetInput の brake
rm::Entity car2 = rm::Vehicle::NearestFree(pos, 3.5f);   // 近くの空いた乗り物 (中心まで 3.5 m 以内。無い: 無効)
rm::Vehicle::Board(car2, self);                          // 乗る (次のフレームの初めに)。s.driver が乗っている人
rm::Vehicle::Leave(rm::Vehicle::RidingIn(self));         // 降りる
```

- 入力は変えるまで続きます (毎フレーム入れ直してよい)
- 様子は直近の物理の刻みの後の値です
- 部品「乗り物」の無い物・プラグイン 乗り物 が無いときは何もせず、false / 0 を返します
- 同じ物に「乗り物の操作」も付いていると、そちらも毎フレーム入力を入れます。自分のスクリプトで運転するときは、「乗り物の操作」の「入力で動かす」を切ってください
