# UI view

The panel where you lay out the game's screen UI (canvases, buttons, text, images, bars).

## Getting started
Right-click the Hierarchy → Add → UI → Canvas. Then create Button, Text and so on under it.

## Controls
| Input | What it does |
|---|---|
| Click | Select (Shift / Ctrl to add) |
| Drag from an empty spot | Box select |
| Drag | Move (release with Ctrl held: make it a child of that thing) |
| Double-click | Type text |
| Squares | Resize |
| Top circle | Rotate |
| Inner ring | Move the pivot |
| Alt | No snapping |
| Wheel | Zoom |
| Right drag | Pan the view |
| Drop an image asset | Place an image |
| Path points (green) | Drag to move (Shift for the pivot when they overlap) |

## Wiring (where the keys / a pad move)
Turn on Wiring in the top bar to see where each button moves to, as lines. 8 directions (up, down, left, right and the diagonals).
| Input | What it does |
|---|---|
| Drag a dot around a button → release on another button | Draw that direction's line (the way back too: there are no one-way lines) |
| Right-click a dot → Remove this line | Remove the line and its way back |
- Solid lines: drawn lines. Faint dotted lines: where a direction without a line goes automatically, from the positions
- With no line up/down/left/right, the line of a neighboring diagonal is used (if both, the one further in the pressed direction). Diagonals only move where a line is drawn
- The canvas's Wrap around at the edges goes from an edge to the far opposite edge
