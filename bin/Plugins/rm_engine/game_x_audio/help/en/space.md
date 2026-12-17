# Distance and walls

When "Quieter with distance" is on in an "Audio source" component, the sound comes from the entity's position and gets quieter the farther it is from the game's camera (the listener). The fields below decide how it sounds.

## Rolloff

| Type | How it sounds |
|---|---|
| Realistic (steeper when near) | Gets quieter quickly when near and slowly when far (full volume distance ÷ distance, thinning to 0 at the end) |
| Linear | Straight down to 0 from the full volume distance to the silent distance |
| Logarithmic | Somewhere between linear and realistic |
| None (panning only) | The volume does not change; it is only heard left or right |
| Custom | Follows the curve below |

- Up to the **full volume distance** it does not get quieter. At the **silent distance** it reaches 0
- Select an audio source in the Scene view to see both distances as spheres (circles in 2D). The fainter one is the full volume distance

## Custom curve

Set "Rolloff" to "Custom" and a curve appears under the fields. Across is the distance (0 to the silent distance), up is the volume.

| To | Do |
|---|---|
| Move a point | Drag it (it does not move past its neighbours) |
| Add a point | Double-click an empty spot |
| Delete a point | Right-click it (the last point stays) |
| Reset the shape | "Reset shape" (back to the "Realistic" shape) |

- The faint line is the "Realistic" shape; the vertical line is the full volume distance. When there is no curve yet, you start from points on the "Realistic" shape
- Every edit can be undone (Ctrl+Z). One drag is one step

## Muffle with distance

The farther away, the more the high sounds fade and the sound becomes muffled (air absorbs high sounds). 0 means no muffling. At 1, sounds above about 1500 Hz are nearly gone at the silent distance.

## Doppler effect

Approaching sounds are higher and receding sounds lower (like a siren). Use it for fast-moving sources or cameras. A "Doppler strength" of 1 is realistic; larger values change the pitch even for slow movement. Teleporting (very fast movement) does not change it.

## Muffle behind walls

When on, the sound becomes quieter and muffled while colliders are between the source and the camera (needs the physics plugin).

- Five rays (one in the middle and four around it) are cast from the source to the camera. All blocked = **occlusion** (quieter, strongly muffled); some blocked = **obstruction** (slightly muffled)
- **Volume behind walls**: the volume when the way is completely blocked (1 = unchanged)
- **Sound pass-through** on Collider and Collider (2D): 0 (the default) is a wall sound cannot pass; 1 lets it through. Try about 0.5 for thin boards or curtains. Several in a row multiply together
- Rays are cast every few frames, so the muffling changes over a short time
