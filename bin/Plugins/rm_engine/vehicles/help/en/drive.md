# The template script "Vehicle Drive"

Drives the "Vehicle" component on the same thing with the input actions from the game settings "Input". No script build (Visual Studio) is needed. Add it with **Vehicle Drive** in the "Vehicles" folder of the component list.

| Field | Meaning |
|---|---|
| Move by input | Off: input is not read (throttle released, braking) |
| Only with a driver | On: reads input only while someone is in it ("Ride"). Off: always |
| Steering time (s) | Seconds from center to full lock (smooth even with keys). 0: instant |
| Throttle action | + forward, - reverse (default: MoveY = W/S, up/down, left stick) |
| Steering action | + right (default: MoveX = A/D, left/right) |
| Brake action | Empty: no brake button (pushing the throttle the other way brakes) |
| Hand brake action | Default: Jump (Space). Empty: none |
| Right it when flipped (s) | When it has been stopped on its side or upside down for this many seconds, stands it up (keeping its heading) and lifts it 1 m (it drops onto its wheels). 0: never (default: 3 s) |

### For airplanes

When the "Vehicle" component's type is Airplane, it reads these instead of the throttle, steering and brake above.

| Field | Meaning |
|---|---|
| Throttle action | While held, + raises the thrust and - lowers it (it stays when released). - also brakes on the ground (default: Throttle = Shift raises, Space lowers) |
| Pitch action | + (W) lowers the nose (pushing the stick). Default: MoveY |
| Invert pitch | On: + raises the nose |
| Roll action | + rolls right. Default: MoveX (A/D) |
| Yaw action | + turns right (also the front wheel on the ground). Default: Yaw = Q/E |
| Throttle time | Seconds to hold it to go from 0 to full |

Throttle and Yaw are not in a new game's "Input", so add them to the game settings "Input" (the "Vehicle sample (3D)" template has them).

To change it, use the component's ⋮ → "Make it my script…" in the Inspector to copy it to Assets/Scripts.
