# Effects (Effekseer style)

A plugin for making things like explosions, magic circles and shock waves, where several pictures overlap at set times. You lay ingredients (boards, rings, particles) on time bands and change each one's size, color and so on with "a start value, an end value and a curve". It works the same way as Effekseer.

- [From scripts (rm::Effects)](script): play, stop, spawn at a spot, and EffectDone when one ends

## How to make one

1. Right-click the hierarchy and choose "Add ▸ Effects ▸ Effect" to place an object with the Effect component
2. With it selected, open the Effects tab (next to Particles) and pick a sample from "Make an effect …" (explosion, magic circle, shock wave, glow and ring). An .rmeffect is made in Assets/Effects
3. Add boards, rings and particles with "+ Ingredient". Drag a band to move it, and drag its ends to change its length
4. Click a row's name to show that ingredient's fields in the Inspector (size, color, radius, facing …)
5. Click or drag the time ruler to see the effect at that time. ▶ plays it and ■ goes back to the start

While stopped, selecting an object with the Effect component in the scene view shows its effect looping. In Play, objects with "Play at start" show their effects.

## Ingredients

| Ingredient | What it is | Main fields |
|---|---|---|
| Board | One square picture (flash, magic circle). Without a picture it uses the "Board shape" (soft circle, circle, ring line, flare, square) | Size, spin, color, facing |
| Ring | A spreading ring (shock wave). With a "Tube height" it becomes a tube (pillar of light) | Radius, width, tube height, edge softness, color, facing |
| Particles | Emits an .rmparticle made in the Particles tab during its band (the particles live out their life) | Particles, particle speed |

Value fields (size, color …) change from "From" to "To" along the "Curve" (linear, ease in, ease out, both, bounce, overshoot) between the start and end of the band.

## Facing

- **Face the camera**: always faces you (flash, ball of light)
- **Lay flat**: lies flat on the floor (magic circle, shock wave running along the ground)
- **Object's facing**: faces the object's front (+Z) (an upright ring)

## Other settings

- **Loop** (on the tab's bar): starts again when the last ingredient ends (bonfire, aura). Effects spawned at a spot never loop
- **Follow the object** (ingredient field): when off, the ingredient stays where it started (smoke left behind while running)
- **Blend**: add (glows) / alpha (overlaps like smoke)
- Per-object time (hit stop) and the component's "Speed" change how fast time runs
