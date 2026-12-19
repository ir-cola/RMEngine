# スクリプトから (rm::Timeline)

```cpp
#include "RMTimeline.h"

rm::Timeline::Play(director);              // 流す (止めた所から。終わっていれば始めから)
rm::Timeline::Pause(director);             // その場で止める
rm::Timeline::Stop(director);              // やめて始めに戻す (物の値はそのまま)
rm::Timeline::Seek(director, 2.5f);        // その時刻へ (イベントは送らない)
rm::Timeline::Skip(director);              // 最後へ (飛ばした分のイベントを順に送る)
float t = rm::Timeline::Time(director);    // 今の時刻 (秒)
float len = rm::Timeline::Length(director);
bool on = rm::Timeline::Playing(director);
```

`director` は部品「タイムラインを流す」を持つ物です。部品の無い物を渡すと、コンソールに 1 回知らせます。

## 別のタイムラインに差し替える

```cpp
RM_PROPERTY(Edit, Label="エンディング") rm::TimelineRef ending;

rm::Timeline::Play(director, ending);      // 差し替えて始めから
```

`rm::TimelineRef` の欄には、アセットのパネルから .rmtimeline をドラッグして入れます。

## 終わったとき・イベント

```cpp
void OnEvent(const rm::Event& e) override {
    if (e.Is(rm::Timeline::kDone)) {        // "TimelineDone"。e.text はタイムラインのファイルの名前
        // 次の場面へ
    }
    if (e.Is("DoorOpened")) {               // イベントのトラックのキーの名前
        float n = e.number;                 // キーの「数」
    }
}
```

- TimelineDone は部品を持つ物の OnEvent に届きます。「終わったら」が「繰り返す」のときは届きません
- イベントのトラックのキーは、役の物 (役が空なら部品を持つ物) に届きます
