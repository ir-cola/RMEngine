# The "Path" and "Path Follower" components

## Path

Decides the shape of the path. Moving or rotating the thing with this component (the path object) moves the whole path.

| Field | Meaning |
|---|---|
| Shape | Line (has a start and an end) / Loop (also joins the last point to the first) / Circle (goes round the path object) |
| Points | The points the path passes through (Line and Loop). Two or more, in order from the top |
| Position | The point's position as seen from the path object. 2D uses X and Y |
| Pause (s) | On arriving at this point, it stops for this many seconds |
| Speed multiplier | Multiplies the mover's speed from this point to the next (0.5: half speed) |
| Event | On arriving at this point, sends this name to the mover's script OnEvent |
| Smooth | Joins the points with a curve (it always passes through the points). Off: straight lines that turn at corners |
| Radius | The circle's radius. 3D uses the path object's X-Z plane, 2D the X-Y plane (rotate the path object to tilt it) |

## Path Follower

Add it to the thing you want to move.

| Field | Meaning |
|---|---|
| Path | A thing with the "Path" component |
| Speed | Distance per second. Negative: runs backwards from the end to the start |
| At the end | Stop / back to start / turn back |
| Start at | Where it is when Play starts (fraction of the path length. 0: start, 0.5: middle) |
| Facing | Keep / forward / forward (horizontal only: no tilting up or down) / path center / path center (horizontal only). Turns +Z (3D) or +X (2D) that way |
| Turn speed | How fast it turns. 0: instantly. Larger turns faster (so corners are not jerky) |
| Facing offset (deg) | Extra rotation when the model's front is not +Z (+X in 2D) |
| Position offset | Places it away from the path (in the path object's axes, e.g. to add height) |
| Start on Play | When off, it does not move on Play; rm::Path::Play(object) in a script starts it (it is still placed at "Start at") |
| Carry riders | As a moving floor, how it carries what stands on it: none / by physics / firmly (see "Carrying riders on a moving floor") |

## Pausing at points and events

- On arriving at a point it first waits "Pause (s)", and sends the event when the wait is over (at once when there is no pause)
- It also waits at the first and last points of a line. It never waits twice at the same point (such as where it turned back)
- At the point where it is when Play starts ("Start at" on a point) it does not wait or send the event
- A circle path has no points (pauses and events are for lines and loops only)

## At the end

| | Line | Loop, circle |
|---|---|---|
| Stop | Stops at the last point | Stops at the start after one round |
| Back to start | Jumps to the first point (and waits there too) | Keeps going round |
| Turn back | Turns round and comes back | Turns round at the start |

- On a line with a negative speed it runs from the last point to the first ("Start at" also counts from the end)

## Carrying riders on a moving floor

Give the moving floor a collider (or a rigid body and a collider) and choose "Carry riders". While the path moves it, its rigid body is kinematic. Riders are physics rigid bodies that move (dynamic) and physics characters. 3D and 2D both work.

| Carry riders | What happens |
|---|---|
| None | Nothing is carried: the floor slides underneath (it still lifts things up and pushes what it bumps into) |
| By physics | The floor moves with a speed: rigid bodies are carried by friction and characters by the speed of what they stand on. Things may slip on a fast floor, at sharp turns or sudden stops, and characters do not turn with the floor |
| Firmly | Whatever stands on it is moved by exactly as much as the floor moved that frame (position and turn; characters turn only sideways). No slipping. The floor has no speed of its own, so it pushes things at its sides only weakly |

- Children of the floor move with it anyway (they are not carried twice)
- With "By physics", riders are moved by the physics step, so they can show one frame behind the floor. "Firmly" moves the floor and its riders in the same frame

## Paths that cannot be used

It does not move when no path is picked, the picked thing has no "Path" component, or the path has fewer than two points (the console says so once).
