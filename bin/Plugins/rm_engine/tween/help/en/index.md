# Tween (moving things over time)

A plugin that changes the position, rotation, scale and color of things over time. A door opening, a coin that bobs and spins, a floor that goes back and forth, something that fades away: you can add these without making animation clips. It works the same way for 3D and 2D things.

- [The "Motion (Tween)" component](motion): move things from the Inspector alone, with no script
- [From scripts (rm::Tween)](script): MoveTo, FadeTo and so on, and TweenDone when they finish

## What moves

| What | 3D things | 2D things |
|---|---|---|
| Position | The Transform position (as seen from the parent) | The Transform 2D position (X and Y. Z is not used) |
| Rotation | The Transform rotation (degrees) | The Transform 2D rotation (the Z value. Counter-clockwise is +) |
| Scale | The Transform scale | The Transform 2D scale (X and Y) |
| Color | The mesh "Color" | The sprite "Color" |

- For 3D things, color changes the mesh "Color" (multiplied with the model and material colors). With alpha below 1, things with an opaque material are drawn see-through too. At 0 they are not drawn (and cast no shadow). Between 0 and 1 they still cast a shadow
- A new request for the same thing on the same thing (position for position) stops the old one where it is and replaces it. Different ones, such as position and rotation, run together
- Deleting the thing or stopping Play removes its tweens too

## With physics

When the Physics plugin is installed too, the connector "Tween × Physics" comes along.

- While the position or rotation of a thing with a rigid body is moved, that rigid body is made "Kinematic". Things on top are carried and things it hits are pushed. When it finishes, it goes back to how it moved before
- For a thing with only a collider (a thing that does not move), a kinematic rigid body is added only while it is moved, and removed when it finishes
- Physics "Characters" are not moved (the Console tells you once). Move characters with Easy Move or with rm::Character in scripts. Their scale and color can still be changed

## Sample

The project template **Tween sample (3D)** in the Hub is a sample (a coin that bobs and spins, a floor that goes back and forth with a box on it, a sphere that fades in and out, and a box that pops up).
