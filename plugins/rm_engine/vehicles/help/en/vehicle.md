# The "Vehicle" component

Add it to a thing with a Rigidbody (motion "Dynamic") and a 3D Collider. If one is missing, Play says so once in the Console and the car does not run. Changing a field rebuilds the car at the next physics step (during Play too).

## Type

- **Car**: any number of wheels (4 to start with)
- **Motorcycle**: a front and a rear wheel (placed in the middle, x = 0). It leans into turns to match its speed and steering, and stays up when stopped (Jolt's MotorcycleController). At speed the steering angle is limited automatically so it does not lean too far
- **Airplane**: thrust moves it and wing lift holds it up ("Flying" below). The wheels are landing gear and are not driven by an engine. The front wheel turns together with the yaw control. The engine and gear fields are hidden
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

## Flying (airplane)

| Field | Meaning |
|---|---|
| Flight model | Arcade: flies where the nose points, holds its weight above the lift speed (does not sink when banked), levels its bank when you let go and turns toward the bank. Once landed (a gear touches the ground) it does not lift off until you raise the nose (no bouncing back into the air) / Realistic: computes lift from the wing's angle of attack (stalls above 15 degrees), drag and stability (returns angle of attack and sideslip) |
| Thrust | How hard the engine pushes at full throttle (N). More than the weight (mass × 9.8) and it can climb straight up |
| Top speed | The speed flying straight at full throttle (m/s). Air drag is set to match |
| Wing area | Realistic: bigger lifts off at a lower speed (m²) |
| Lift speed | Arcade: at this speed the wings hold the whole weight (m/s) |
| Pitch / roll / yaw rate | How fast it turns with full control (degrees per second). Weaker when slow, none when stopped |

- Control strength changes with speed. Realistic: the field value applies at the speed where a lift coefficient of 1 holds the weight, and it works more when faster
- Keep "Max tilt" at 180 (smaller and it cannot loop)

## Riding

| Field | Meaning |
|---|---|
| Seat position | Where the rider's feet go (m, seen from the vehicle). The rider becomes a child of the vehicle and is seen here |
| Exit position | Where the rider's feet go on getting out (m, seen from the vehicle). Outside the vehicle. The rider faces the vehicle's forward direction |

Get in and out with the template script "Ride" or rm::Vehicle::Board / Leave from scripts (the "Ride, Vehicle Camera and Engine Sound" page).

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
