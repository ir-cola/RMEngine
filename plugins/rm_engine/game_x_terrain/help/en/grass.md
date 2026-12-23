# Making terrain grass lighter

Grassy terrain gets heavy with the **number of grass blades** (the screen size changes it little). The fields of the "Terrain" component make it lighter.

## Grass fields of the "Terrain" component

| Field | To make it lighter |
|---|---|
| Grass draw distance (m) | **Smaller**. Past half the draw distance the grass thins out bit by bit, down to none at the draw distance. Far grass is more than it looks: drawing it hundreds of meters away costs about as much as the near grass |
| Coarse grass distance (m) | **Smaller** (40 to 70 is good). Past this distance, tufts drop to a quarter each time the distance doubles, with wider blades. 0 means never coarse, which is very heavy |
| Grass amount | Smaller. It multiplies the number of painted grass tufts (for slow PCs) |
| Fewer far grass blades | **On** (default). Tufts past 10 m have half the blades and past 30 m a quarter, with wider blades. Off: this terrain's grass is never reduced |

> Example (RTX 4060): a meadow with tufts 0.3 m apart and 24 blades each, drawn to 1400 m with a coarse distance of 70 m, took 9.8 ms of GPU per frame. With "Fewer far grass blades" on it took 6.7 ms (1902 x 973 pixels). Measured before blades were dropped, a draw distance of 210 m saved about 1.3 ms and 70 m about 2.9 ms (1920 x 1080). A smaller window does not save much.

## The player setting "Grass detail"

When "**Let players choose the quality**" in Game settings ▸ Graphics is on, the player setting "Grass detail" (`"graphics"` in `options.json` in the save folder) changes how many far blades are dropped.

| Grass detail | Past 10 m | Past 30 m (and coarse grass) |
|---|---|---|
| High | As is | As is |
| Middle (default) | Half | A quarter |
| Low | A quarter | An eighth |

- When players do not choose, or have not chosen yet, it is "Middle"
- Terrain with "Fewer far grass blades" **off** is never reduced, whatever the grass detail (the look the maker chose stays)
- Grass within 10 m is the same at every grass detail
