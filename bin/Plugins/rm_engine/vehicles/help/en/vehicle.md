# The "Vehicle" component

Add it to a thing with a Rigidbody (motion "Dynamic") and a 3D Collider. If one is missing, Play says so once in the Console and the car does not run. Changing a field rebuilds the car at the next physics step (during Play too).

## Type

- **Car**: any number of wheels (4 to start with)
- **Motorcycle**: a front and a rear wheel (placed in the middle, x = 0). It leans into turns to match its speed and steering, and stays up when stopped (Jolt's MotorcycleController). At speed the steering angle is limited automatically so it does not lean too far
- **Airplane**: thrust moves it and wing lift holds it up ("Flying" below). The wheels are landing gear and are not driven by an engine. The front wheel turns together with the yaw control. The engine and gear fields are hidden
- **Bicycle**: two wheels like the motorcycle, and it leans into turns. A person pedals it instead of an engine ("Pedaling" below). Whether it falls over when stopped is set by the "Support" field. The engine and gear fields are hidden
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
| Caster angle | Motorcycle and bicycle: how far the fork of the steering wheel is tilted back (degrees). Makes it run straight more easily |
| Max lean angle | Motorcycle and bicycle: the most it leans into a turn (degrees) |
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

## Pedaling (bicycle)

| Field | Meaning |
|---|---|
| Top speed | The speed pedaling flat out on level ground (m/s). Air drag is set to match |
| Pedal power | The power of a person pedaling flat out (W). Force = power ÷ speed, so it is weaker the faster you go, and slower uphill as the weight wins. 100–300 W for an ordinary person |
| Max pedal force | The strongest push when starting off (at low speed) (N) |
| Back-up speed | How fast the rider walks it backward when pushing back after stopping (m/s). 0: never backs up (brake only) |
| Support | Training wheels: never falls over / Foot down: stays up while someone is riding, even when stopped, and falls over when they get off (at the start of Play, before anyone has ridden, it stands on its kickstand) / Real: falls over when slower than 1 m/s without pedaling, even with a rider |

- The pedal force only pushes while a wheel with "Driven by the engine" touches the ground (in the air it spins freely). When you stop pedaling the wheels freewheel and air drag slows it gently
- The pedaling speed (cadence, rpm) goes into rpm of `rm::Vehicle::GetState` in scripts (0 when not pedaling)
- The weight is the Rigidbody's mass (80 kg in the sample for bicycle and rider; the rider's body does not move in the physics)
- When it lies fallen and stopped, the template script "Vehicle Drive" stands it up only while someone is riding (one that fell after the rider got off stays down)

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
