# スクリプトから (rm::Path)

`#include "RMPath.h"` で使えます。3D の物にも 2D の物にも同じ呼び方です。動かすのは部品「道に沿って動く」を付けた物です。

```cpp
#include "RMPath.h"

rm::Path::Play(lift);                        // 動き出す (端で止まった物は始めから)
rm::Path::Stop(lift);                        // その場で止める
bool moving = rm::Path::Playing(lift);
rm::Path::SetSpeed(train, -3.0f);            // マイナス: 逆に進む
rm::Path::SetProgress(train, 0.5f);          // 道の真ん中へ (0: 始め、1: 終わり)
float done = rm::Path::Progress(train);
rm::Path::SetDistance(train, 2.0f);          // 始めから 2 の所へ
float length = rm::Path::Length(rail);       // 道の長さ (rail は部品「道」を持つ物)
rm::Vec3 p = rm::Path::PointAt(rail, 0.25f); // 道の 1/4 の所 (ワールド)
rm::Path::SetRoute(train, sideRail);         // 次の分岐で sideRail へ (分岐と合流のページ)
rm::Entity on = rm::Path::CurrentPath(train); // 今走っている道の物
```

- 道のりは道の物から見た長さです (道の物の大きさが 1 なら、ワールドの長さと同じ)
- SetDistance・SetProgress で点の上に置くと、その点は済ませたことになります (待たない・イベントを送らない)
- 部品が無い・道が使えないときは何もせず false / 0 を返し、コンソールに 1 回知らせます

## 点のイベント

道の点に「イベント」の名前を書くと、その点で待ち終えたときに、動く物のスクリプトの OnEvent に届きます。

```cpp
void Guard::OnEvent(rm::Entity self, const rm::Event& e) {
    if (e.Is("LookAround")) {
        // e.number: 点の番号 (0 から)、e.entity: 道の物
    }
}
```

テンプレートのスクリプト **道のイベントを出す** を動く物に付けると、届いたイベントをコンソールに出します (いつ届くかを確かめるのに)。
