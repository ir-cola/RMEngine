# From scripts (rm::Effects)

```cpp
#include "RMEffects.h"

rm::Effects::Play(self);                   // play the Effect component from the start
rm::Effects::Stop(self);                   // stop (particles already out live out their life)
bool on = rm::Effects::Playing(self);
float t = rm::Effects::Time(self);         // current time (seconds)
```

Passing an object without the Effect component tells the console once. Turn off "Play at start" on the component to play it with `rm::Effects::Play` instead of at the start of Play.

## Spawning at a spot

```cpp
RM_PROPERTY(Edit, Label="Explosion") rm::EffectRef boom;

rm::Effects::Spawn(boom, hitPoint);                // spawn at a spot (removed when it ends)
rm::Effects::Spawn(boom, hitPoint, hitNormal);     // point the effect's up (+Y) along the hit surface
rm::Effects::SpawnOn(boom, self);                  // spawn on an object (moves with it)
```

Drag an .rmeffect from the Assets panel into an `rm::EffectRef` field. Effects spawned at a spot never loop, and the object is removed once the effect ends and its particles are gone.

## When it ends

When an effect that does not loop ends, the OnEvent of the scripts on the object with the component receives it (not for stopped effects or spawned ones).

```cpp
void OnEvent(rm::Entity self, const rm::Event& e) {
    if (e.Is(rm::Effects::kDone)) { ... }   // e.text: the effect file's name ("Explosion")
}
```
