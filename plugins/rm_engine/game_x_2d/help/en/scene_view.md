# Scene view (2D)

The panel where you look at a 2D scene and select and move things.

| Input | What it does |
|---|---|
| Right / middle drag | Pan |
| Wheel | Zoom in / out |
| Click | Select (Ctrl: add / remove) |
| Drag from an empty spot | Box select |
| Drag a thing | Move it |
| F | Frame the selection |
| W / E / R | Move, rotate, scale |
| X | Local (the thing's own axes) / world (the world axes; scaling always uses the thing's axes) |
| Z | Each (rotate and resize every thing in its own place) / center (around the middle of everything selected) |
| Ctrl + drag | Move in steps |
| Esc | Cancel the drag |

## Buttons on the top bar
- **Debug**: shows the lines scripts draw with `rm::Debug` while playing (the game view always shows them)
- **Shapes: selected / all**: shows lines such as colliders for the selected things only, or for everything

> Entities with a Transform 2D show up here as small rings. Add a sprite component to draw its picture (a white square when there is no image).
