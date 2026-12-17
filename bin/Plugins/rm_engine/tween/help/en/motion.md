# The "Motion (Tween)" component

Add it from "Add component" → Motion → **Motion (Tween)** in the Inspector. A thing can have as many as you like (go back and forth while spinning, and so on). If one thing has two of them with the same "What", the later one replaces the earlier one (the Console tells you).

| Field | Meaning |
|---|---|
| What | Position, rotation, scale or color (alpha too) |
| How | To here (To): to the value / Add to the current value (By): to the value added to where it was when it started moving |
| Value | Position (m), rotation (degrees), scale (times). Rotation turns even past 360. 2D things use X and Y (Z for rotation) |
| Color | When "What" is color. Alpha changes too |
| Seconds | Seconds for one run (one way for ping-pong) |
| Easing | Linear, ease in, ease out, ease in and out, bounce, overshoot and back (the same curves as UI motion) |
| Delay (s) | Time from Play until it starts moving |
| Repeat | Once / Loop (go back to the start and run again) / Ping-pong (go, then come back along the same curve reversed) |
| Count | How many times to loop or ping-pong (there and back is one for ping-pong). 0 is forever |
| Start on Play | When off, it does not move on Play. Start it with `rm::Tween::Play(thing)` in a script |

- "By" counts from the value when the delay ends. Loop goes back to that value each time before running again
- When it finishes, the thing's script gets a TweenDone event ([From scripts](script)). One that loops forever never finishes
