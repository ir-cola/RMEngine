# Joints (joining two things)

The "Joint" component joins a thing with a rigidbody to another thing (or to the world). You can make doors, pendulums, springs, drawers, rope bridges and so on without writing scripts. A thing can have any number of joints (Add component → Physics → Joint).

| Joint type | Movement | Examples |
|---|---|---|
| Fixed | sticks them together (the two move as one) | breakable walls, stuck-on cargo |
| Hinge | turns only around the axis | doors, seesaws, wheels |
| Spring | tries to keep the length between two points | suspension, a hanging weight |
| Ball joint | joined at one point, turns any way | pendulums, chains |
| Slider | slides only along the axis | drawers, pistons, lifts |

## Fields

| Field | Meaning |
|---|---|
| Connected to | A thing with a rigidbody (or a collider). Empty: the world (holds it in place) |
| Anchor | The point of the joint, seen from this thing (same units and directions as the Transform) |
| Axis | The direction it turns / slides in, seen from this thing (hinge, ball joint, slider) |
| Limit, Limit (lower), Limit (upper) | Hinge: an angle (degrees), slider: a length. **Where it is when Play starts is 0**: lower is 0 or less, upper is 0 or more |
| Cone angle | How far a ball joint can tilt away from the axis (degrees). 0: no limit |
| Other anchor, Spring length, Spring stiffness, Spring damping | The other end of the spring (seen from the connected thing; the world position when it is empty), the length to keep (0: the distance when Play starts), stiffness (Hz; 0: a rod that does not stretch), how quickly the bouncing dies down |
| Motor | Drives a hinge or slider. Drive at speed (hinge: degrees per second) / Drive to target (hinge: degrees). Motor strength is the most force it can give (make it larger for heavy things) |
| Break force | Comes apart when pulled harder than this (N). 0: never breaks |
| Connected objects collide | Usually off (the two joined things do not collide even when they overlap) |

- Joints are made from **the two positions when Play starts**. The point on the other side is the point at the same place at that moment
- You can join to a "Static" thing (a door post), but at least one of the two must be a rigidbody that moves ("Dynamic")
- A joint that cannot be made (the other thing is missing, is itself, has no rigidbody, or neither moves) is skipped, and the console tells you once
- 2D things (Collider 2D) move only in the plane: a hinge always turns around the depth axis, a slider's axis is kept in the X-Y plane, and a ball joint works like a hinge (its cone angle is how far it can turn each way)

## Breaking

A joint pulled harder than its "Break force" comes apart, and **OnJointBreak** arrives in OnEvent of the scripts on the thing with the joint and on the thing it was joined to.

```cpp
void Bridge::OnEvent(rm::Entity self, const rm::Event& e) {
    if (e.Is("OnJointBreak")) {
        // e.number: the joint's index (which joint of the thing that has it, from 0)
        // e.entity: the other thing (invalid for the world)
        // e.text:   "self" (a joint of this thing) / "other" (a joint of the other thing)
    }
}
```

A broken joint stays broken while playing (■ puts it back).

## From scripts (rm::Joint)

Available with `#include "RMPhysics.h"`. `n` is which joint of the thing (from 0).

```cpp
rm::Joint::Break(door, 0);                   // break it (does not send OnJointBreak)
bool gone = rm::Joint::Broken(door, 0);      // has it come apart?
rm::Joint::SetMotorSpeed(wheel, 0, 180.0f);  // motor at a speed: hinge degrees/s, slider length/s
rm::Joint::SetMotorTarget(lift, 0, 2.0f);    // motor to a target: hinge degrees, slider length
float deg = rm::Joint::Angle(door, 0);       // the hinge's angle now (degrees; 0 when Play starts)
float pos = rm::Joint::Position(lift, 0);    // the slider's position now (0 when Play starts)
int count = rm::Joint::Count(door);          // how many joints the thing has
```

## Sample

The template **Joints sample (3D)**, used when you make a new project in the hub, is a sample (a hinged door, a pendulum, a spring, a platform moved up and down by a motor, and a bridge whose middle comes apart under a heavy ball).
