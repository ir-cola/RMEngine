# Scene Transitions

Switching scenes can play a transition such as a fade or a wipe. Transitions run in real time (they keep going even when the game's time scale is 0).

## Types
- **Cut**: no transition (switches at once)
- **Fade**: darkens to the curtain color, then brightens on the next scene
- **Cross-fade**: the old picture and the next scene blend
- **Wipe**: a band crosses the screen. "Angle" sets the direction (0 = left to right, 90 = top to bottom)
- **Iris**: a circle or star hole closes, then opens again
- **Slide**: the old picture is pushed out and the next scene comes in from the other side. Pick the "Direction"
- **Mosaic**: the screen turns into coarse cells, switches, and sharpens again. "Cell size" is the coarsest size
- **Shatter**: the old picture breaks and falls. The pattern differs each time (up to 256 shards)
- **Rule image**: the next scene appears from the dark areas of a grayscale image first. "Edge softness" blends the edge

Wipe and Iris have a "Look": **Solid curtain** (closes with the curtain color, then opens; switches in the middle) or **Next scene shows through** (switches at the start and cuts the old picture away by the shape).

"Easing" offers Ease in, Bounce, Overshoot and more. Even overshooting curves never make the curtain see-through.

## Where to set it
- **Game default**: File ▸ Game settings ▸ Scenes, "Scene transition". Every switch that does not name a transition uses it (Cut for a new game)
- **UI buttons**: in a button's "Switch the scene" action, turn on "Own transition" to give that button its own transition
- **Scripts**: `rm::Game::LoadScene("Stage", rm::Transition::Fade(0.5f));`. `LoadScene("Stage")` without a second argument uses the game default
  - `rm::Transition::Wipe(0.8f, 90).Reveal()`, `rm::Transition::Iris(1.0f, true)` (star), `rm::Transition::Slide(0.6f, rm::Transition::Direction::Up)`
  - `rm::Transition::RuleImage(rule, 1.0f, 0.2f)` (rule is an `rm::ImageRef` field marked `RM_PROPERTY()`), `.Ease(rm::Transition::Curve::InOut)` for the curve
  - `rm::Game::Transitioning()`: true from the switch request until the transition ends

## Preview (without Play)
- "Preview the transition (game view)" in Game settings ▸ Scenes plays the default transition in the game view
- Select a UI button: a "Scene switch" row appears above the fields in the inspector. Use it to play that button's transition
- The scene does not change. After the switch point a "Next scene" panel stands in for it

## During a transition
- UI buttons cannot be pressed (mouse, keys and pads alike)
- Other switch requests are dropped, with one message in the console. Scripts keep running
- ■ throws away a transition part way through (nothing carries over to the next Play)
