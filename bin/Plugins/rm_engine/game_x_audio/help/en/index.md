# Game audio

A connector plugin that comes in automatically when both Game Production and Audio are installed. Give an entity an "Audio source" component and it plays sound during Play (Add ▸ Sound ▸ Audio source).

- [Mixer](mixer): split sounds into buses and set each bus's volume and effects (equalizer, reverb ...). Snapshots (named mixer states to switch between)
- [Distance and walls](space): how a sound gets quieter with distance (a curve you draw), muffling far away, the Doppler effect, muffling behind walls
- [Audio zones](zone): areas that apply a snapshot when you enter (echo in a cave, muffled under water)
- [3D audio](hrtf): sounds from above, below, in front and behind with headphones (HRTF), and the 3D audio preview

## Audio source

| Field | Meaning |
|---|---|
| Sound | The sound asset to play (WAV or OGG recommended) |
| Output | Sound effects or BGM (BGM plays one at a time; switching cross-fades) |
| Mixer bus | Chosen from the mixer's buses in the row under the fields. Default: follows the output (the BGM bus for BGM, the sound effects bus for sound effects) |
| Pitch variation (semitones) | Randomizes the pitch by this range each time it plays (makes repeated footsteps sound natural) |
| Fade with distance | The farther from the game camera, the quieter, and it is heard left or right. Rolloff, muffling with distance, the Doppler effect and muffling behind walls: see [Distance and walls](space) |
