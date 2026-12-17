# Sprite Animator

Animates a 2D character **frame by frame**. Clips (sequences of cells cut from an image) are switched by the same **states and rules** (`.rmanim`) as 3D animators.

## Making one
1. Put a sprite sheet (an image with the frames laid out) into the Assets panel
2. Right-click in the Assets panel → Create → **Frame clips** (`.rmframes`)
3. Select it, put the image in Image and set Columns and Rows
4. Add clips (idle, walk …) with + Add clip, then click cells (or drag across several) to add them. Drag frames in the strip to reorder; × or right-click removes
5. Give the entity a Sprite and a Sprite Animator, and set Frame clips

## Fields
| Field | What it does |
|---|---|
| States and rules | `.rmanim`. When set, the rules choose the state during the game |
| Frame clips | `.rmframes` |
| Clip | Clip to play (empty: the first) |
| Loop | Off: stops on the last frame. It repeats only if the clip's Repeat is also on |
| Speed | Multiplier; negative plays backwards |
| Play on start | Off: stays on the first frame |

## 2D rules
- `t` is the fraction of the current clip (0..1); `ended` means a one-shot clip has shown its last frame (or a loop went round once)
- No fades (it switches at once)
- Blend states (1D / 2D) pick the clip with the **largest weight**, keeping the fraction (feet stay in step)
- If Sprite Animation is also attached, the animator wins

## Scripts
```cpp
#include "RMAnim2D.h"
rm::SpriteAnimator anim(self);
anim.SetFloat("speed", v);   anim.SetTrigger("attack");
anim.PlayClip("jump");       anim.Play("Idle");
int cell = anim.Frame();     bool done = anim.Ended();
```
Frame events (Events on a clip) arrive at `OnEvent`.
