# Game Production

The plugin that provides the "Game" software: scenes (entities and components), Play, C++ scripts, prefabs and exporting the game.

- 3D and 2D drawing and their scene views come from the connector plugins "Game Production × 3D" and "Game Production × 2D" (under this page)
- ▶ starts Play (runs a copy of the scene). ■ stops it and returns to the scene as it was before Play

## Game settings

The window that "Open game settings" opens.

- **Game**, "Game space": whether you are making a 3D or a 2D game. Choose 2D here for a game in 2D space. The 3D / 2D switch above the scene view only changes how it looks (2D: the same scene from the front in parallel projection)
- The scene tab, "Start scene": the scene an exported game starts with (Play in the editor starts with the open scene). Values of each scene (gravity, sky) are in the inspector when you select the scene row at the top of the hierarchy
- The save tab, "Global variables": values of the whole game that `rm::Save` can save. While playing in the editor, `rm::Save` writes to `Library/Saves` of this project (an exported game: "exe name/Saves" under `%LOCALAPPDATA%`)
- **Build**, "Startup logo": the picture below shows it the way the exported game will. "Preview the startup logos" plays it from the start (click the picture to skip the current logo)
