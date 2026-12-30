# Navigation

Tools that **walk enemies and villagers to a destination**. "Baking" the walkable surface (a navmesh) lets paths be found around walls and ledges. What you use depends on the space (3D / 2D) and how the game is viewed.

| Game | Volume | Walker |
|---|---|---|
| 3D | NavMesh | Nav agent |
| 2D (top-down) | NavMesh 2D | Nav agent / Grid agent |
| 2D (side view) | Side-view navigation | Side agent |

To try it right away, choose "Navigation sample (3D)" or "Navigation sample (2D)" for a new project in the Hub.

## Getting started (3D / top-down 2D)

1. Hierarchy right-click ▸ Add ▸ Navigation ▸ **NavMesh** (in 2D, **NavMesh 2D**), or the add-volume button in the Navigation tab. Size it so the floor and walls (in 2D, the map) fit inside
2. In the **Navigation** tab press **Bake**. The walkable surface is filled in the map and the scene view
   - With the "Try a path" tool, click two places to see the path and its length
3. Add ▸ Navigation ▸ **Nav agent**
4. Set destinations from a script

```cpp
#include "RMNav.h"
rm::NavAgent(self).SetDestination(target);   // rm::Vec2 in 2D
void Enemy::OnEvent(rm::Entity self, const rm::Event& e) {
    if (e.Is("NavArrived")) { /* arrived */ }
}
```

When you change shapes, an "out of date" mark appears. Bake again with **Bake** or **Only what changed** (the component also has **Rebake automatically**).

## Changing what gets baked

| Component | What it does |
|---|---|
| Nav geometry | Don't bake / unwalkable (wall only) / set an area |
| Nav area | Makes the floor inside a swamp, road, forbidden area and so on. **Closed** makes a door (no rebake). In 2D, **Make it a wall** and a polygon tool |
| Nav link | Crosses gaps and ledges by walking, jumping or a script (3D volumes can also make **Automatic links**) |
| Nav obstacle | A box you place: agents steer around it, and with **Use moving obstacles** it cuts a hole once it stops |

Area costs and body sizes (agent types) are set in the Navigation tab.

- After changing the body shape of an **agent type**, bake again (the "out of date" mark appears)
- **Area** costs and "impassable" work without baking again. The first area in the list is the ordinary floor where no area is set

## 2D tilemaps

Tiles with a collision shape, and tiles tagged **通れない** (impassable), become walls.

### Cell-by-cell movement (RPG, tactics)

Add ▸ Navigation ▸ **Grid agent**. Without baking, it walks tile by tile (4, 8 or 16 directions). The tile data **移動コスト** (movement cost) makes swamps worth avoiding. Agents reserve the next cell, so they never overlap.

```cpp
rm::NavGridAgent(self).SetDestination(target);
```

### Platformers

Add ▸ Navigation ▸ **Side-view navigation** and **Side agent**. Platforms are built on tiles and colliders; agents walk, jump and drop. Tune **Jump height** and **Jump distance**. No baking needed.

```cpp
rm::NavSideAgent(self).SetDestination(target);   // NavJump when a jump, fall or drop-through starts (number 0 / 1 / 2)
```

**One-way platforms**: agents also walk on 2D colliders with **One-way** and tiles with **One-way (from above)**. They jump up through such a floor from right below and drop down through it. A sideways one-way wall stops them only when they come from its receiving side.

**Ladders**: place Add ▸ Navigation ▸ **Ladder (nav)**, or tag tiles with `はしご` and paint them in a column. Side agents climb up and down the middle of the ladder at **Climb speed**; `NavClimb` arrives with number 1 when they grab it and 0 when they let go. Ladders can pass through one-way floors.

**Moving platforms**: agents ride platforms that have **Path Follower** and a 2D collider. They wait beside the platform's route, ride it when it arrives and get off on the side they want (`NavRide` with number 1 when they get on, 0 when they get off). To keep them off a platform, add the **Moving platform (nav)** component and turn off **Enemies can ride**. They do not wait for a stopped platform; they look for another way. Platforms are assumed not to rotate (setting **Facing** to **Keep** is recommended).

**Slopes**: agents walk along slopes. A slope steeper than the agent type's **Max slope** can only be gone down: agents slide down it, speeding up with gravity (`NavSlide` arrives with number 1 when the slide starts and 0 when it ends).

## Terrain that changes in the game

Turn on **Rebake in the game** on the volume and the places where walls were broken or added are rebaked in the background. A script can also call `rm::Nav::RebakeAll()`.

## Large maps and many enemies

- **Unload tiles farther than** on the volume keeps only the tiles around agents and "Nav center" objects
- In the Navigation scene settings: **Agents before the crowd uses a thread** and the maximum number of agents

## No sliding feet

- **Walk with root motion** on the Nav agent: the clip moves the body (pick the walk with the "Nav: desired speed" parameter feed)
- **Match speed** on the Animator: playback follows the actual speed
