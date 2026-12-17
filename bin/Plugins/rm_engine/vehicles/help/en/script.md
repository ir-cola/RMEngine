# From scripts (rm::Vehicle)

Available with `#include "RMVehicle.h"`.

```cpp
#include "RMVehicle.h"

rm::Vehicle::SetInput(car, accel, steer);            // throttle (-1..1, - reverses), steering (-1..1, + is right)
rm::Vehicle::SetInput(car, 0, 0, 1.0f);              // brake (0..1)
rm::Vehicle::SetInput(car, 0, 0, 0, 1.0f);           // hand brake (0..1)
rm::Vehicle::SetGear(car, 2);                        // with manual gears (1..: forward, -1: reverse, 0: neutral)
rm::Vehicle::State s = rm::Vehicle::GetState(car);   // s.speed (m/s), s.rpm (bicycle: cadence), s.gear, s.wheelsOnGround, s.running, s.kind
rm::Vehicle::SetFlight(plane, 1.0f, pitch, roll, yaw); // airplane: thrust 0..1, nose (+ up), roll (+ right), yaw (+ right)
                                                       // s.throttle, s.altitude (height of the center of mass). Ground brakes: brake in SetInput
rm::Entity car2 = rm::Vehicle::NearestFree(pos, 3.5f);   // a free vehicle nearby (center within 3.5 m. None: invalid)
rm::Vehicle::Board(car2, self);                          // get in (at the start of the next frame). s.driver is the rider
rm::Vehicle::Leave(rm::Vehicle::RidingIn(self));         // get out
```

- Input stays until you change it (setting it every frame is fine)
- The state is the value after the latest physics step
- On things without a "Vehicle" component, or without the Vehicles plugin, nothing happens and false / 0 is returned
- If the same thing also has "Vehicle Drive", it sets the input every frame too. When you drive from your own script, turn off "Move by input" on "Vehicle Drive"
