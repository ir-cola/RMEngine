# Audio zones

The "**Audio zone**" component is a box or sphere area. While the game's camera (the listener) is inside, it applies a mixer [snapshot](mixer) (reverb when entering a cave, muffled under water). Place one with Add ▸ Sound ▸ Audio zone.

## How to use

1. In the Mixer panel, create a snapshot and store the values you want to change (reverb amount, BGM volume ...)
2. Place an audio zone and choose that snapshot in "Snapshot" under its fields
3. Set the area with "Shape" and its size. Select it in the Scene view to see the area (outer lines) and the inside where it applies fully (faint lines)

## Fields

| Field | Meaning |
|---|---|
| Snapshot | The mixer snapshot to apply (from the game settings' "Mixer") |
| Shape | Box or sphere (in 2D a sphere is a circle and a box ignores depth) |
| Box size, Radius | The size of the area |
| Border blend | Fully applied once this far inside the edge (gradually in between). 0: fully as soon as you enter |
| Intensity | 1: exactly the snapshot. 0.5: mixed in by half |
| Priority | Where zones overlap, larger values are applied on top (give a small room inside a cave a larger value) |

- Overlapping zones all apply (stacked from the lowest priority up)
- They stack on top of script switching (`rm::Audio::SetSnapshot`) and blending (`BlendSnapshot`)
- During Play, the right of the Mixer panel's bar shows the snapshots applied now and their weights
