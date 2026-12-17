# スクリプトから (rm::Tween)

`#include "RMTween.h"` で使えます。3D の物にも 2D の物にも同じ呼び方です。

```cpp
#include "RMTween.h"

rm::Tween::MoveTo(door, {0, 3, 0}, 1.0f);                              // そこへ 1 秒 (曲線を書かないと「ゆっくり終わる」)
rm::Tween::MoveBy(coin, {0, 0.3f, 0}, 0.8f, rm::Tween::Ease::InOut,
                  {.loop = rm::Tween::Loop::PingPong});                // 今から +0.3 m を往復し続ける
rm::Tween::RotateBy(fan, {0, 360, 0}, 2.0f, rm::Tween::Ease::Linear,
                    {.loop = rm::Tween::Loop::Repeat});                // 回り続ける
rm::Tween::ScaleTo(pop, 1.2f, 0.2f, rm::Tween::Ease::Back, {.delay = 0.5f});
rm::Tween::FadeTo(ghost, 0.f, 1.0f);                                   // 透明度だけ
rm::Tween::ColorTo(lamp, {1, 0.3f, 0.3f, 1}, 0.5f);
rm::Tween::Stop(door);                                                 // その物の全部を、その場で止める
bool moving = rm::Tween::Playing(door);
rm::Tween::Play(platform);                                             // 部品「動き (Tween)」を始める
```

- MoveTo / MoveBy、RotateTo / RotateBy、ScaleTo / ScaleBy、ColorTo、FadeTo: 最後の `{...}` は `.delay` (待つ秒)・`.loop` (`Once` / `Repeat` / `PingPong`)・`.count` (回数。0 はずっと)・`.id` (TweenDone の number)
- 曲線: `Linear`・`In`・`Out`・`InOut`・`Bounce`・`Back`
- 動かせないとき (物が無い・その物に Transform もスプライトも無い・物理のキャラクターの位置と回転) は何もせず false を返し、コンソールに 1 回知らせます

## 終わったとき (TweenDone)

終わると、その物のスクリプトの OnEvent に届きます。止めたとき・ずっと繰り返すものは届きません。

```cpp
void Door::OnEvent(rm::Entity self, const rm::Event& e) {
    if (e.Is(rm::Tween::kDone) && e.text == "move" && e.number == 1) {
        // .id = 1 で頼んだ移動が終わった
    }
}
```

`e.text` は何が終わったか (`"move"`・`"rotate"`・`"scale"`・`"color"`)、`e.number` は頼んだときの `.id` です。
