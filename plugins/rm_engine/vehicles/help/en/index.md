# Vehicles

A plugin that drives cars and motorcycles on top of physics (Jolt Physics). Wheels, suspension, engine, gears and brakes are all simulated by the physics.

- [The "Vehicle" component](vehicle): wheel positions and sizes, suspension, engine, gears
- [The template script "Vehicle Drive"](drive): drive with input actions (no script build needed)
- [From scripts (rm::Vehicle)](script): throttle, steering, brakes, gears, and speed and RPM

## How to make one

1. Give the thing that will be the car body a **Rigidbody** (motion "Dynamic", a mass of about 1000 to 2000 kg) and a **Collider** (a box or so)
2. Add **Vehicle** from the "Vehicles" folder of the component list. It starts with 4 wheels (the front 2 steer, all 4 are driven, the hand brake works on the rear 2). The Scene view shows the wheel circles and suspension lines
3. Add **Vehicle Drive** from the same folder, and in Play it drives with W/S (throttle and reverse), A/D (steering) and Space (hand brake)
4. Put the wheel looks (cylinders or so) under the car, and pick them as each wheel's "Visual": they move and spin with the wheels
5. For a motorcycle, set the component's "Type" to **Motorcycle**. It gets a front and a rear wheel, and the engine and other fields take motorcycle values (fields you changed stay as they are). Give the rigidbody a mass of about 200 to 300 kg and a thin box collider (about 0.4 x 0.6 x 0.8 m)

## Sample

The **Vehicle sample (3D)** template, chosen when you make a new project in the Hub, is the sample (the Main scene has a car, a slope, a platform and boxes to knock over; the Bike scene has a motorcycle, cones and a slope. The camera is a child of the vehicle).
