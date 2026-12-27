# Player Options (Window and Volume)

Keeps the settings the player changed inside the game for the next start. They go into `options.json` in the exported game's save folder (`%LOCALAPPDATA%\<exe name>\Saves\`).

## What can be changed
- **Window**: window mode (windowed, fullscreen, borderless), window size, vsync and target FPS
- **Volume**: overall, music and effects (the group of the Accessibility plugin)
- Values the player has not changed follow "Display" and "Target FPS" in the game settings

## From scripts
Write `#include "RMOptions.h"`. Changes work at once, and `Save` keeps them for the next start.

- `rm::Options::SetWindowMode(rm::WindowMode::Borderless)` / `GetWindowMode()`
- `rm::Options::Resolutions()`: the window sizes that fit the current monitor
- `rm::Options::SetResolution(1600, 900)` / `Resolution()`
- `rm::Options::SetVSync(false)` and `rm::Options::SetTargetFps(144)` (the limit while vsync is off)
- `rm::Options::SetNumber("accessibility", "volumeMusic", 50)`
- `rm::Options::Reset("display")`: put only the window settings back to the game's defaults

## Good to know
- **The window does not change in the editor's Play** (only the values do). Check it in the exported game
- The window size only matters while windowed. Fullscreen and borderless both cover the whole monitor
- Sizes use the same unit as "Width" and "Height" in the game settings. On a PC with 125% Windows scaling, a 1280 × 720 window is 1600 × 900 pixels
- Sample options screen: "Screen and sound" on the title of the "Game UI sample" template. After changing the window it goes back in 10 seconds if nobody answers
