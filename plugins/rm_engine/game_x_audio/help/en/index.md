# Game audio

A connector plugin that comes in automatically when both Game Production and Audio are installed. Give an entity an "Audio source" component and it plays sound during Play (Add ▸ Sound ▸ Audio source).

- [Mixer](mixer): split sounds into buses and set each bus's volume and effects (equalizer, reverb ...)

## Audio source

| Field | Meaning |
|---|---|
| Sound | The sound asset to play (WAV or OGG recommended) |
| Output | Sound effects or BGM (BGM plays one at a time; switching cross-fades) |
| Mixer bus | Chosen from the mixer's buses in the row under the fields. Default: follows the output (the BGM bus for BGM, the sound effects bus for sound effects) |
| Pitch variation (semitones) | Randomizes the pitch by this range each time it plays (makes repeated footsteps sound natural) |
| Fade with distance | The farther from the game camera, the quieter, and it is heard left or right |
