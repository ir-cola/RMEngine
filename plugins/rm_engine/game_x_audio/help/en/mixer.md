# Mixer

The game's sounds reach the speakers through paths called **buses**. A mixer is a file (`.rmmixer`) holding the tree of buses and each bus's volume, mute and effects. By default there is only "Master" with "BGM" and "Sound effects" under it.

## Making one

1. In the "**Mixer**" panel (next to the Scene and Game tabs; if it is not there, use the "Window" menu) press "Create a mixer". A file is made in `Assets/Audio` and chosen as the game settings' "Mixer"
2. You can also right-click in the Assets panel ▸ Create ▸ Mixer. Then choose it yourself as the game settings' "Mixer"
3. In an "Audio source" component's "Mixer bus", choose the bus that sound goes through (empty: follows the output)

## Buses (the columns at the top)

Each column is one bus. Children come after their parent, and a child column shows its parent's name in small letters (`↳ Master`). A child bus's sound goes through its parent bus.

| To | Do |
|---|---|
| Change the volume | Drag the fader up or down (Shift for fine steps). It stops briefly at 0 dB. Double-click for 0 dB. Typing into the dB field works too |
| Mute | Press "Mute" (the child buses go silent too) |
| Add a bus | "+ Bus" (it becomes a child of the selected bus) |
| Rename | Double-click the name, or right-click ▸ Rename |
| Change the parent | Right-click ▸ Change parent ▸ the new parent (buses under it cannot be chosen) |
| Delete | Right-click ▸ Delete. Its child buses are connected to its parent. "Master" cannot be deleted |

During Play, the meter on the right of each column shows how loud the sound is now (green: normal, yellow: above -6 dB, red: above 0 dB = about to clip). The short line above is the recent maximum.

## Effects (at the bottom)

The selected bus's effects apply from the top down.

- "+ Effect": choose a kind (tone, space, dynamics ...) and add it
- Check box: when off, that effect is skipped (the sound passes through unchanged)
- ↑ ↓: change the order. ×: delete
- Values: drag the slider (frequencies are logarithmic: the low end gets more room), type a number, or double-click for the initial value
- The "key bus" of ducking (lowers this bus while another bus plays) is chosen from the list of buses

## Rules

- Every edit can be undone (Ctrl+Z). It is written to the file when you release the slider or finish typing (and on Ctrl+S)
- Faders and effects changed during Play are heard at once. Stopping with ■ keeps the mixer changes (they are edits to the file)
- The game settings' "Volume" (Master, BGM, Sound effects) is the player's volume and applies separately from the faders
- If a file uses an effect whose plugin is not installed, it shows as an "unknown effect" and the sound passes through unchanged (it stays in the file)
