# The "Vehicle" component

Add it to a thing with a Rigidbody (motion "Dynamic") and a 3D Collider. If one is missing, Play says so once in the Console and the car does not run. Changing a field rebuilds the car at the next physics step (during Play too).

## Type

- **Car**: any number of wheels (4 to start with)
- **Motorcycle**: a front and a rear wheel (placed in the middle, x = 0). It leans into turns to match its speed and steering, and stays up when stopped (Jolt's MotorcycleController). At speed the steering angle is limited automatically so it does not lean too far
- Changing the type sets the fields still at the old type's defaults (wheels, engine, gears, brakes and so on) to the new type's defaults. Fields you changed stay as they are (one Undo puts it back)

## Wheels and suspension

| Field | Meaning |
|---|---|
| Wheels | One by one: position (the wheel center as seen from the vehicle, with the suspension fully extended), radius, width, steers, driven by the engine, hand brake works, visual |
| Steering angle | The wheel angle at full lock (degrees) |
| Suspension length | From the mount to the wheel center (fully extended) |
| Suspension travel | How far the suspension compresses |
| Suspension stiffness | Oscillations per second (Hz). Higher is stiffer |
| Suspension damping | 0: keeps bouncing to 1: settles at once |
| Caster angle | Motorcycle: how far the fork of the steering wheel is tilted back (degrees). Makes it run straight more easily |
| Max lean angle | Motorcycle: the most it leans into a turn (degrees) |
| Tire grip | A multiplier on grip. The friction of the ground's rigidbody also applies |

- Left and right wheels at the same front-back position form a pair and get a differential (lets the two turn at different speeds) and an anti-roll bar
- For a wheel's "Visual", pick a child of the car (a cylinder along Y or so). In Play it copies the wheel's position, steering and spin, and keeps its own scale

## Engine and gears

| Field | Meaning |
|---|---|
| Engine torque | N·m |
| Minimum / maximum RPM | rpm |
| Gears | Automatic: shifts by RPM / Manual: with `rm::Vehicle::SetGear` from scripts |
| Gear ratios | From first gear up (bigger is stronger and slower) |
| Reverse gear ratio | |
| Shift-up / shift-down RPM | For automatic |
| Differential ratio | The reduction from behind the gearbox to the wheels |

## Brakes and posture

| Field | Meaning |
|---|---|
| Brake strength | Torque on each wheel (N·m) |
| Hand brake strength | Only on wheels with "Hand brake works" |
| Anti-roll | How strongly a left-right pair keeps the same compression. 0: none |
| Lower the center of mass | Lowers the center of mass by this much from the collider center (harder to flip) |
| Max tilt | Never tilts further than this from upright. 180: no limit |

- Pushing the throttle against the direction you are moving brakes until you stop, then drives in reverse (or forward)
- Lowering the center of mass keeps the rigidbody's mass as it is
