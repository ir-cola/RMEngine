# Scene view (3D)

The panel where you look at a 3D scene and select and move things. Coordinates are **Y-up, left-handed** (right, up and forward are +).

## Moving the camera
| Input | What it does |
|---|---|
| Right drag | Look around. While held, W A S D move forward / left / back / right, Space or E up, Ctrl or Q down. Shift is faster |
| Middle drag | Pan |
| Wheel | Move forward / back. Shift is faster ("Fly speed" on the top bar sets how far) |
| Alt + left drag | Orbit around the selection |
| F | Frame the selection |

## Tools (the column on the left)
| Button | Key | What it does |
|---|---|---|
| Grid | G | Click to turn on / off. While on, the gizmo always moves in grid steps (Ctrl for smooth). Right-click to set the steps (move, rotate, scale) |
| Select | Q | Only select by clicking, no gizmo |
| Move | W | Drag the arrows to move |
| Rotate | E | Drag the rings to rotate. Drag inside the sphere to rotate freely |
| Scale | R | Drag the boxes to resize |

## How it looks (the bar on top)
| Button | What it does |
|---|---|
| 3D / 2D | 3D: perspective (farther is smaller) / 2D: the same scene from the front (along Z) in parallel projection (does not narrow with distance). In 2D, drag to pan and use the wheel to change the size. This only changes the view, not the game space |
| Local / World (X) | The direction of the gizmo. Local: the selected thing's own axes / World: the world axes (scaling always uses the thing's axes) |
| Each / Center (Z) | The center for rotating and resizing several things. Each: every thing in its own place (the gizmo is on the last one selected) / Center: the middle of everything selected |
| Shadows | Lights cast shadows on the floor and things (follows "Cast shadows" of the light components; with no light, a light from above) |
| Sky | Also draw the scene's sky behind this view (select the top row of the hierarchy to set it up; the game view always shows it) |
| Finish | Also apply the scene's finish (tone mapping, exposure) to this view (the game view always has it) |
| Debug | Show the lines scripts draw with `rm::Debug` while playing (the game view always shows them) |
| Shapes: selected / all | Show lines such as colliders for the selected things only, or for everything |
| LOD | Draw models in the color of their LOD level: 0 as is, 1 green, 2 yellow, 3 red (not in the game view) |

## Also
- Click: select. With Ctrl: add / remove
- X: local / world, Z: each / center
- With Grid off, hold Ctrl while dragging the gizmo to move in grid steps
- Esc while dragging: cancel and put things back

> Entities with a Transform show up here as markers. Add a mesh (3D model) component to draw its shape or model.
