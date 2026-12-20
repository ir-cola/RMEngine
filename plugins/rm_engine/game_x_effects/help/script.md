# スクリプトから (rm::Effects)

```cpp
#include "RMEffects.h"

rm::Effects::Play(self);                   // 部品「エフェクト」を始めから出す
rm::Effects::Stop(self);                   // やめる (出た粒は寿命まで残る)
bool on = rm::Effects::Playing(self);
float t = rm::Effects::Time(self);         // 今の時刻 (秒)
```

部品「エフェクト」の無い物を渡すと、コンソールに 1 回知らせます。部品の「始めから出す」を外すと、Play のはじめには出さず、`rm::Effects::Play` で出します。

## その場に出す

```cpp
RM_PROPERTY(Edit, Label="爆発") rm::EffectRef boom;

rm::Effects::Spawn(boom, hitPoint);                // その場に出す (終わったら消える)
rm::Effects::Spawn(boom, hitPoint, hitNormal);     // エフェクトの上 (+Y) を当たった面の向きに
rm::Effects::SpawnOn(boom, self);                  // 物に付けて出す (物と一緒に動く)
```

`rm::EffectRef` の欄には、アセットのパネルから .rmeffect をドラッグして入れます。その場に出したエフェクトは、くり返さず、終わって粒が消えたら物ごと消えます。

## 終わったとき

くり返さないエフェクトが終わると、部品を持つ物のスクリプトの OnEvent に届きます (Stop したもの・その場に出したものは届きません)。

```cpp
void OnEvent(rm::Entity self, const rm::Event& e) {
    if (e.Is(rm::Effects::kDone)) { ... }   // e.text: エフェクトのファイルの名前 ("Explosion")
}
```
