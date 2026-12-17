# Path (moving along a path)

A plugin that moves things along a path you place. Patrolling enemies, moving floors that go back and forth, things that orbit something, a camera moving along a path (cutscenes): you can make these without animation clips or scripts. It works the same way for 3D and 2D things.

- [The "Path" and "Path Follower" components](components): place a path and pick it on the thing to move
- [Branches and merges](branch): leave a path at a point onto another path and come back at the end of the branch (switched by a global variable or a script)
- [From scripts (rm::Path)](script): Play, Stop, SetProgress and so on, and how to receive point events

## How to use

1. Place an empty thing and add the "Path" component (Add component → Motion → Path). Set the positions of its points (as seen from the path object)
2. Add the "Path Follower" component to the thing to move, and pick the thing from step 1 as its "Path"
3. Press Play and it moves along the path

- Any number of things can run along one path. Shift "Start at" to space them evenly
- Moving or rotating the path object moves the whole path. Make a circle path a child of something and it goes round that
- A camera is an ordinary thing too: add the component to a camera and the camera moves along the path

## With physics

When the physics plugin is installed as well, the connector "Path × Physics" comes in automatically.

- While a thing with a rigidbody is moved along a path, its rigidbody is made "kinematic". Things on top are carried, and things it bumps into are pushed
- A thing with only a collider (a moving floor and so on) gets a kinematic rigidbody while it is moved along a path
- A physics "Character" is not moved (the console says so once)

## Sample

The template **Patrol and orbit sample (3D)**, used when making a new project in the Hub, is the sample (an enemy that patrols a square and waits at the corners, a box that goes round a centre, and a moving floor that waits at both ends and goes back and forth).
