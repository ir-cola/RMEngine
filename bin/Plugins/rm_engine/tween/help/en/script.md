# From scripts (rm::Tween)

Use it with `#include "RMTween.h"`. The calls are the same for 3D and 2D things.

```cpp
#include "RMTween.h"

rm::Tween::MoveTo(door, {0, 3, 0}, 1.0f);                              // there in 1 second (without a curve: ease out)
rm::Tween::MoveBy(coin, {0, 0.3f, 0}, 0.8f, rm::Tween::Ease::InOut,
                  {.loop = rm::Tween::Loop::PingPong});                // +0.3 m from here, back and forth forever
rm::Tween::RotateBy(fan, {0, 360, 0}, 2.0f, rm::Tween::Ease::Linear,
                    {.loop = rm::Tween::Loop::Repeat});                // keeps turning
rm::Tween::ScaleTo(pop, 1.2f, 0.2f, rm::Tween::Ease::Back, {.delay = 0.5f});
rm::Tween::FadeTo(ghost, 0.f, 1.0f);                                   // alpha only
rm::Tween::ColorTo(lamp, {1, 0.3f, 0.3f, 1}, 0.5f);
rm::Tween::Stop(door);                                                 // stop all of the thing's tweens where they are
bool moving = rm::Tween::Playing(door);
rm::Tween::Play(platform);                                             // start the "Motion (Tween)" components
```

- MoveTo / MoveBy, RotateTo / RotateBy, ScaleTo / ScaleBy, ColorTo, FadeTo: the last `{...}` takes `.delay` (seconds to wait), `.loop` (`Once` / `Repeat` / `PingPong`), `.count` (times. 0 is forever) and `.id` (the TweenDone number)
- Curves: `Linear`, `In`, `Out`, `InOut`, `Bounce`, `Back`
- When it cannot move (no such thing, the thing has no Transform and no sprite, the position and rotation of a physics character) it does nothing, returns false and tells the Console once

## When it finishes (TweenDone)

When it finishes, the thing's script gets it in OnEvent. Stopped ones and ones that loop forever do not send it.

```cpp
void Door::OnEvent(rm::Entity self, const rm::Event& e) {
    if (e.Is(rm::Tween::kDone) && e.text == "move" && e.number == 1) {
        // the move requested with .id = 1 has finished
    }
}
```

`e.text` is what finished (`"move"`, `"rotate"`, `"scale"`, `"color"`) and `e.number` is the `.id` given when it was requested.
