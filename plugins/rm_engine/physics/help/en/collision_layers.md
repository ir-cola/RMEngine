# Choosing what collides (layers)

Decide "enemy bullets do not hit enemies", "friends pass through each other" or "the camera's ray ignores glass" with the **layer** of each thing.

## How to use it

1. Add names to "Layers" in **Game settings** ▸ **Scene settings** (for example `Player`, `Enemy`, `EnemyBullet`)
2. In the table **What collides with what** below it, uncheck the pairs that should not collide (for example `Enemy` and `EnemyBullet`)
3. Select a thing and choose its **Layer** under "Entity" in the inspector (if you choose nothing it is "default")

- At first every box is checked (everything collides)
- The table is only half: A and B is the same pair as B and A. A layer can also be paired with itself
- Unchecked pairs do not push each other, and neither `OnHit` nor trigger enter / exit arrives
- Rigidbodies, static colliders, triggers, characters, vehicles (wheels too), ragdolls, terrain and tilemaps all follow the same table. **3D and 2D share it**
- A child uses its own "Layer" (it does not take the parent's)
- Besides the default, up to 31 layers can be used for collisions. From the 32nd on, they collide like the default
- When you rename a layer, things and pairs with the old name do not follow. Pairs with the old name can be removed with the button under the table

## Changing it while playing

```cpp
self.SetLayer("Ghost");  // from the next fixed step it only collides with what Ghost collides with
self.SetLayer("");       // back to the default
```

Things that were asleep (resting on it) wake up and are checked again.

## Choosing layers for rays, spheres and overlaps

`rm::Physics::Raycast`, `SphereCast` and `OverlapSphere` hit things in every layer as they are. Pass a mask to narrow them.

```cpp
#include "RMPhysics.h"

const auto walls = rm::Physics::Mask("Ground", "Wall");    // only these two ("" is the default layer)
rm::Physics::RayHit hit;
if (rm::Physics::Raycast(from, dir, 50.0f, walls, &hit)) { /* a wall or the ground */ }

rm::Physics::SphereCast(from, dir, 0.2f, 4.0f, self, rm::Physics::MaskExcept("Glass"), &hit);  // all but glass
rm::Physics::OverlapSphere(center, 3.0f, self, rm::Physics::Mask("Enemy"));                    // enemies only
rm::Physics::RaycastIgnoring(from, dir, 1.0f, self, rm::Physics::MaskOf(self), &hit);          // only what I collide with
```

- A name that is not in the list is not used, and the console tells you once
- Rays do not look at the table (whoever shoots has no layer). Use `MaskOf` when you want them to follow it
