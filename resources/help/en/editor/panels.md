# Panels

The core panels every software has. Toggle them in the Window menu.

| Panel | What it does |
|---|---|
| Hierarchy | Shows the software's contents as a tree (for a game: the scene's entities). Click, Ctrl and Shift to select, drag to reorder and parent, F2 or double-click to rename, search with the box at the top, right-click for a menu |
| Inspector | Shows the values of what you selected and lets you change them. Every change can be undone (Ctrl+Z) |
| Console | The log (info, warnings, errors) |
| Assets | The files in the project's `Assets` folder. Drag them onto inspector fields or the scene. The selected file's preview appears on the right |
| Help | This help. Closed at first (F1 opens it) |

## Asset preview

Select a file in Assets and its contents appear on the right. The **eye button** next to the search shows and hides it, and dragging the divider changes its width. It hides itself when the panel is too small.

| Kind | What you can do |
|---|---|
| Images (`.png` `.jpg` `.tga` `.psd` ...) | Wheel to zoom, drag to move, "1:1" and "Fit". GIFs are animated |
| Video (`.mp4`) and sound | Play / pause, seek with the bar, and volume when there is room. Sound also shows its waveform |
| 3D models and materials | Drag to rotate, wheel to zoom, double-click for the first angle |
| Markdown | Formatted or as plain text |
| Text, code, fonts | The text, or sample letters of the font |
| Scenes, prefabs and other engine files | A list of the contents |

- **Place**: the ⋮ menu can move it to the bottom of the Inspector
- **Own window**: ↗ opens it in a separate window that cannot be docked. Close it with × to put it back
- A `.psd` is read as one picture with its layers merged. Save it from Photoshop with "Maximize Compatibility"

Software adds its own panels (Scene, Game ...). Their help is on the Plugins tab.
