# One-way collision (pass-through)

Turn on **One-way** on a "Collider" or "Collider (2D)" component and the shape only stops things that come from its **solid side**; from every other direction things pass through. Use it for floors you can jump up through (pass-through platforms), one-way walls, one-way doors and so on.

## Fields

| Field | Meaning |
|---|---|
| One-way | On: only things coming from the solid side are stopped |
| Solid side | The direction of the solid side (**as seen from this thing**: it turns with the thing; any length). Up (0, 1, 0) / (0, 1): a floor you land on from above. (1, 0): a wall that only stops things coming from the right |

- Only things that approach from the solid side (hitting within 60 degrees of it) and are not moving fast toward the solid side are stopped. Things jumping up from below or coming from the other side pass through
- A character lands only when it touches near the end of its body opposite the solid side (its feet for an upward floor); touching with the head or the middle of the body does not stop it
- Turning the thing turns the solid side too. It also works on moving things (kinematic or dynamic rigidbodies). Things standing on a one-way platform that moves up are carried along
- It has no effect on **triggers** (they report entering and leaving from any direction)
- On a dynamic rigidbody, it does not even hit the ground from a side other than the solid side (it falls through)
- Tilemap tiles with "One-way (from above)" work the same way. Flipping or rotating a tile turns its solid side too (flipped upside down: solid from below only)

## Dropping through (rm::Physics::DropThrough)

A script can make a character (or rigidbody) standing on a one-way floor drop down. After the call, that thing passes through every one-way shape (these colliders and one-way tiles) for **0.3 seconds** of Play time.

```cpp
#include "RMPhysics.h"

void Player::Tick(rm::Entity self, float dt) {
    if (downPressed && jumpPressed && rm::Character::Grounded(self)) {
        rm::Physics::DropThrough(self);  // drop off the one-way floor
    }
}
```

- Returns false when the thing has no body and no character
- Ordinary (two-sided) floors and walls still collide
