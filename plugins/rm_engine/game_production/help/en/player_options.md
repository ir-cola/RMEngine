# Player Options (Window and Volume)

Keeps the settings the player changed inside the game for the next start. They go into `options.json` in the exported game's save folder (`%LOCALAPPDATA%\<exe name>\Saves\`).

## What can be changed
- **Window**: window mode (windowed, fullscreen, borderless), window size, vsync and target FPS
- **Render scale (3D games)**: draws the 3D picture at 50-100% of the screen's width and height, then stretches it over the screen. Lower is lighter for the GPU but blurrier
- **Volume**: overall, music and effects (the group of the Accessibility plugin)
- Values the player has not changed follow "Display" and "Target FPS" in the game settings

## From scripts
Write `#include "RMOptions.h"`. Changes work at once, and `Save` keeps them for the next start.

- `rm::Options::SetWindowMode(rm::WindowMode::Borderless)` / `GetWindowMode()`
- `rm::Options::Resolutions()`: the window sizes that fit the current monitor
- `rm::Options::SetResolution(1600, 900)` / `Resolution()`
- `rm::Options::SetVSync(false)` and `rm::Options::SetTargetFps(144)` (the limit while vsync is off)
- `rm::Options::SetRenderScale(75)` / `RenderScale()`: the render scale (%). `RenderScale()` is -1 when the game is not 3D
- `rm::Options::SetNumber("accessibility", "volumeMusic", 50)`
- `rm::Options::Reset("display")`: put only the window settings back to the game's defaults

## Alt+Enter
In an exported game, Alt+Enter switches between fullscreen and a window (no script needed). The window mode is kept in `options.json` for the next start. That Enter is not given to the game, so it does not press the selected button.

## Good to know
- The render scale only changes the 3D picture. Game UI and 2D are drawn at the screen's size. It does not speed up a game that is slow because of the CPU
- The default is "Render scale (3D)" under "Quality" in the game settings. It also shows in the editor's Game view
- **The window does not change in the editor's Play** (only the values do). Check it in the exported game
- The window size only matters while windowed. Fullscreen and borderless both cover the whole monitor
- Sizes use the same unit as "Width" and "Height" in the game settings. On a PC with 125% Windows scaling, a 1280 × 720 window is 1600 × 900 pixels
- Sample options screen: "Screen and sound" on the title of the "Game UI sample" template. After changing the window it goes back in 10 seconds if nobody answers
