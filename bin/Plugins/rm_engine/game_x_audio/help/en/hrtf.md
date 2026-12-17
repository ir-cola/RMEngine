# 3D audio

**3D audio** (HRTF: head-related transfer function) makes sounds come not only from the left and right but also from **above, below, in front and behind** when you listen with headphones. On the way to your ears, a sound changes a little depending on its direction, because of the shape of your head and ears (the difference in arrival time, how the high sounds change). Applying measured data of those changes makes a sound seem to come from behind or above your head.

- It applies only to sounds whose "Audio source" component has **Quieter with distance** on (spatial sounds)
- It only makes sense **with headphones**. With speakers you cannot tell front/back or up/down, and it may sound muffled
- Sounds without it (or with it turned off) are only panned left and right, as before (the switch is smooth)

## Game settings ▸ 3D audio

| Field | Meaning |
|---|---|
| Use | **Auto (with headphones)** (default): only when Windows says the output is headphones (a headset). **Always**: always, when the output has 2 channels. **Off**: never |
| Voices at once | The most sounds that get 3D audio at the same time (default 32). The loudest (nearest) are chosen first; the others are only panned left and right. Each one costs more processing |

- With 3 or more output channels (5.1 and so on) it is not applied (the speaker layout is used instead)

## The audio source's "3D audio"

Turn off **3D audio (HRTF)** in an "Audio source" component (default: on; shown only when "Quieter with distance" is on) to keep it off for that sound. Use it for sounds whose direction does not matter (ambience that comes from all around, for example).

## Scripts

There are script functions so that players can change it from your settings screen.

| Function | What it does |
|---|---|
| `rm::Audio::SetHrtf(rm::Audio::Hrtf::Auto / On / Off)` | Changes whether it is used (the player's setting; it wins over the game settings and goes back when you stop with ■) |
| `rm::Audio::HrtfSetting()` | The current setting (Auto / On / Off) |
| `rm::Audio::HrtfActive()` | Whether it is applied right now (to show "listening with headphones" on a settings screen) |

## 3D audio preview

Press **3D audio preview** in the bar of the "Mixer" panel to open the preview tool below. It plays **without Play** (it uses the editor's sound and does not change the game settings).

| To | Do |
|---|---|
| Choose a sound | Use the "Sound" field (you can also drag one in from the Assets panel) |
| Play / stop | ▶ (it plays again when it ends) / ■ |
| Direction and distance | Drag the dot in the circle around the head seen from above (up is the front). Rings every 2.5 m, the edge is 10 m. Double-click: back to the front |
| Up and down | The vertical slider right of the circle (elevation). Double-click: level. Measured from -40° to straight up; below that it sounds like -40° |
| Compare | **3D audio (HRTF)** / **Left/right only** lets you hear it with and without |

- The listener is in the middle of the circle, facing the front (up)
- The lines below show the current direction, whether it is headphones (as Windows says) and whether it is applied
- It stops when you start Play, close the preview or close the project. When you hide the tab, it stops at the end of the current pass

## Debug ▸ Sound

During Play, **3D audio (HRTF)** (the setting and whether it is applied now), **Headphones** and **3D audio voices (now / limit)** are shown.

## About the data

The measured data is MIT Media Lab's **KEMAR** (710 directions measured on a dummy head; Bill Gardner and Keith Martin, 1994). Its notice is included in the exported game's LICENSES.txt.
