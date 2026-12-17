# Tilemap

Build the ground, walls and background of a 2D game by **laying small square pictures (tiles) on a grid**. Prepare one image cut into tiles of the same size (a tileset), then paint with it in the Scene view like a brush.

To try it first, create a project from the Tilemap sample (2D) template (Game ▸ 2D ▸ Tilemap).

## How to make one

1. Right-click in the Assets panel and choose Create ▸ Tileset. A `.rmtileset` file appears
2. Right-click in the Hierarchy and choose Add ▸ 2D Object ▸ Tilemap. You get the grid "Tilemap" with a layer "Ground" below it
3. Select "Ground" and put the `.rmtileset` from step 1 in the Inspector's Tileset field
4. In the **Tiles** tab (next to the Scene and Game tabs; if it isn't there, open it from the Window menu), go to the Tileset page, press Add source image, and set the image with the tiles laid out, plus the tile width, height, margin and spacing
5. On the Palette page, click a tile (drag over a rectangle for a stamp), then paint in the Scene view

## Components

| Component | What it does |
|---|---|
| Tile grid | The cell size (1 x 1 unit by default = 1 m in physics). Every layer below follows this grid. Moving or turning it with its Transform 2D takes the layers along |
| Tile layer | The tileset, the order (in front or behind, in the same line as sprites' order) and a color. One layer = one entity, so reordering in the Hierarchy, on / off and Prefabs work as they are |

## Tools in the Scene view

Select a tile layer and the tools appear in the bar at the Scene view's top left.

| Tool | Key | What it does |
|---|---|---|
| Brush | B | Click or drag to paint. Shift to erase, Alt to pick |
| Rectangle | U | Fill the dragged rectangle. Shift for just the outline |
| Fill | G | Connected cells of the same tile (same kind for autotiles). Shift to erase |
| Random (dice) | | One of the tiles chosen in the palette, by weight (on / off) |
| Flip / turn | X / Y / Z | Flip the tiles you are about to place, or turn them 90 degrees |
| Eraser | | Click or drag to empty cells |
| Picker | I | Take the tile in a cell. Drag over a rectangle to take a stamp |
| Preview motion (▶) | | Animate animated tiles while stopped (on / off) |
| (back to Move) | W / Esc | |

> One drag is one Undo step (Ctrl+Z). **You can paint while playing** (fix things as you play), but stopping with ■ discards what you painted during play.

## Tile palette

**Tile palette** in the Window menu is a tab listing the things you can place (animated tiles, autotile kinds, named tiles) as big pictures. Click one to switch to the brush and place it in the Scene view.

## Animated tiles

On the Tiles tab's Tileset ▸ Animated tiles page, drag over a run of frames (two or more) and press Make animated: the first tile becomes animated. Click a frame to edit its name, frames per second and loop. A stopped view animates only while ▶ in the bar is on; Play and exported games always animate. The cell value stays the first tile, so colliders and saves use that tile.

## Colliders, tags and custom data

On the Tiles tab, go to Tileset ▸ Tiles and paint collision shapes over the picture (the shape bar: Select, None, All, Top, Bottom, Left, Right, four slopes, Draw). Select a tile with Select to get its name, collider, tags and custom data fields. Add custom data fields (a name and a type) on the Custom data fields page.

With the Physics plugin, layers with Make colliders on collide in physics (connected colliders are merged into large boxes). The Scene view's Shapes: Selected / All switch shows their outlines.

## Gimmick tiles and collider properties

On the Tiles tab's Tileset ▸ Tiles page, pick a tile with Select to set its collider properties and gimmick (needs the Physics plugin).

| Field | What it does |
|---|---|
| Friction, Bounciness | Low friction for ice, high bounciness for rubber |
| One-way (from above) | A pass-through floor (flipping or rotating the tile turns the solid side too; upside down: solid from below only. Drop down with `rm::Physics::DropThrough` in a script) |
| Gimmick: Breakable | Disappears when hit fast from the chosen side |
| Gimmick: Item box | Puts the content Prefab above and turns into the tile-after-hit |
| Gimmick: Spring | Launches what lands on it |
| Gimmick: Conveyor belt | Carries what is on it |

When one works, the layer entity's script gets `TileBroken` / `TileOpened` / `TileSpring` in `OnEvent` (text "x,y").

## Autotiles

Paint a **kind** such as grass and edges that join are chosen from the neighbours. On the Tiles tab's Tileset ▸ Autotile page, make a set (matching: 3x3, 2x2 corners or sides only) and its kinds, then paint marks on the 3 x 3 parts of each tile (sheets in the standard layout get them in one go with Apply layout). To paint, pick the kind in the bar at the top of the Palette page. After changing marks, use Repaint by rules.

## Scripts (RMTilemap.h)

```cpp
#include "RMTilemap.h"
rm::Tilemap ground(rm::Find("Ground"));             // the tile layer's entity
rm::Cell c = ground.CellAt({1.5f, 0.5f});           // world point -> cell
if (ground.HasTag(c, "breakable")) ground.Erase(c);
ground.Set(c, ground.TileNamed("open chest"));
ground.Paint(c, "grass");                           // by autotile kind (neighbours re-chosen)
int hard = ground.Int(c, "hardness");               // custom data
```

To keep in-game changes in saves, add a Saveable component to the layer. World saves (`rm::Save::WriteWorld`) store only the chunks that differ from what was loaded.

## Shapes, tall art and Y sorting

Choose square, isometric, staggered or hexagonal on the grid's Shape (or add a Tilemap (isometric / hexagonal)). Turn on Tall art on a tileset source to bottom-align trees and walls on cells. Turn on Sort by Y on a layer and on sprites with the same order to decide front and back by foot height (characters walk behind trees).

## Very large maps

Turn on Keep chunks in separate files on the grid and saving splits the chunks into small files under `SceneData`. The editor puts them back when opening, so you work as usual. The exported game reads only the chunks around the camera and moving things (unread areas have no colliders or navigation).

## Saving and exporting

The painted cells go in the scene file as text per 32 x 32 chunk (a run of the same tile is written "value*count"). Chunks with nothing painted don't appear in the file. An exported game also gets the tileset and its images.
