# Moving rigid bodies with Tween

A connector plugin that comes along when both Tween and Physics are installed.

- While the **position or rotation** of a thing with a rigid body is moved by a tween, that rigid body is made "Kinematic" (the Console tells you once). Things on top are carried and things it hits are pushed. When it finishes, it goes back to how it moved before (moving or not moving)
- For a thing with **only a collider** (a thing that does not move), a kinematic rigid body is added only while it is moved, and removed when it finishes. This is how to make a moving floor
- Physics **Characters** are not moved (the Console tells you once). Move characters with Easy Move or with rm::Character in scripts
- Scale and color tweens do not change how physics moves the thing
