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

### Kinds of effects

| Group | Effects |
|---|---|
| Tone | Equalizer, high-pass (cuts lows), low-pass (cuts highs) |
| Space | Reverb, delay (echo) |
| Dynamics | Compressor, limiter, ducking, noise gate (silences quiet parts), expander (makes quiet parts quieter), de-esser (tames "s" sounds in voices), maximizer (louder without clipping) |
| Modulation | Chorus (thickens and widens), flanger (sweeping whoosh), phaser (sweeping notches), tremolo (the level wobbles; offset left and right for auto-pan) |
| Drive | Saturator (soft), overdrive (amp-like), distortion (clip / fuzz / fold), bitcrusher (retro game console grit) |
| Stereo | Pan (left/right balance), stereo imager (width, and gathering the lows to the center) |
| Pitch | Pitch shifter (changes pitch without changing speed; works on chords), autotune (corrects a voice to the nearest note of a key and scale) |

- Drive effects make the sound louder; lower "Output" to match. The three distortions compute at 4x internally so the highs stay clean (this adds 0.7 ms of delay)
- Modulation rates are in Hz (wobbles per second). "Stereo spread" offsets the wobble between left and right
- Pan and the stereo imager work on buses with left and right (2 channels or more)
- When you pick a "Key bus" for the noise gate or expander, it opens and closes by that bus's level (None: its own sound)
- The limiter and maximizer look 5 ms ahead, so they delay the sound by that much
- The pitch shifter delays by 21 ms or 43 ms, autotune by about 38 ms. Put autotune on a bus with a single voice. During Play, the measured pitch shows under its fields

## Snapshots

A **snapshot** is a named state of the mixer ("Underwater", "Pause", "Cave" ...). It stores only the values you changed; everything else stays as in the base mixer. In the game, scripts switch to snapshots (with a fade) and the "[Audio zone](zone)" component blends them in inside its area.

| To | Do |
|---|---|
| Create one | "+" on the bar at the top (or the chooser's list ▸ Add a snapshot). You can type its name right away |
| Edit one | Choose the snapshot in the bar's chooser. While it is chosen, moving a fader, mute, an effect's on/off or an effect's value stores it in that snapshot (the base mixer does not change) |
| See stored values | A small round mark appears next to each stored value. Columns and effects show the values with the snapshot applied |
| Forget a stored value | Right-click the column, the effect's heading or the field ▸ Forget the stored value (it goes back to the base mixer's value) |
| Rename or delete | "⋯" on the bar |
| Switch time | The fade length when a script switches without giving a time |
| Go back to the base mixer | Choose "None (the base mixer)" |

- Adding, removing and reordering buses and effects, renaming buses and the key bus (ducking) always change the base mixer, even while a snapshot is chosen. Removing or moving an effect fixes the stored values for it too
- **Listen**: turn it on during Play to hear the chosen snapshot at full weight on top of everything. The right of the bar shows the snapshots the game applies now, with their weights (%)
- Scripts: `rm::Audio::SetSnapshot("Underwater", seconds)` (empty name: back to none), `rm::Audio::BlendSnapshot("name", weight, seconds)`, `rm::Audio::SnapshotWeight("name")`

## Rules

- Every edit can be undone (Ctrl+Z). It is written to the file when you release the slider or finish typing (and on Ctrl+S)
- Faders and effects changed during Play are heard at once. Stopping with ■ keeps the mixer changes (they are edits to the file)
- The game settings' "Volume" (Master, BGM, Sound effects) is the player's volume and applies separately from the faders
- If a file uses an effect whose plugin is not installed, it shows as an "unknown effect" and the sound passes through unchanged (it stays in the file)
