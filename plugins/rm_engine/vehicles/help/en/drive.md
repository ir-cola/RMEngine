# The template script "Vehicle Drive"

Drives the "Vehicle" component on the same thing with the input actions from the game settings "Input". No script build (Visual Studio) is needed. Add it with **Vehicle Drive** in the "Vehicles" folder of the component list.

| Field | Meaning |
|---|---|
| Move by input | Off: input is not read (throttle released, braking) |
| Steering time (s) | Seconds from center to full lock (smooth even with keys). 0: instant |
| Throttle action | + forward, - reverse (default: MoveY = W/S, up/down, left stick) |
| Steering action | + right (default: MoveX = A/D, left/right) |
| Brake action | Empty: no brake button (pushing the throttle the other way brakes) |
| Hand brake action | Default: Jump (Space). Empty: none |

To change it, use the component's ⋮ → "Make it my script…" in the Inspector to copy it to Assets/Scripts.
