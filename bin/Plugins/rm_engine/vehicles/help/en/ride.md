# Ride, Vehicle Camera and Engine Sound

Walk up to a vehicle, press a button to get in and drive, and press it again to get out. While riding, the camera follows the vehicle and the engine sound changes with the revs. None of these needs a script build (Visual Studio).

## The template script "Ride"

Put it on the rider (the player). **Ride** in the "Vehicles" folder of the component list.

| Field | Meaning |
|---|---|
| Get in/out action | Gets into a free vehicle nearby. Pressed while riding, gets out (default: Interact) |
| Reach | Can get in when closer than this to the vehicle's center (m) |
| Vehicle Camera | The game camera while riding (an entity with the Camera and Vehicle Camera components). Switches back to the previous camera on getting out. Empty: does not switch cameras |

- Interact is not in a new game's "Input", so add it to the game settings "Input" (the sample uses F and the pad's Y)
- On getting in, the rider becomes a child of the vehicle and is seen at the "Seat position" (a field of the Vehicle component). While riding, the vehicle keeps the rider's body components (physics character, rigidbody, collider) with their values and takes them off, and turns off the scripts' "Move by input" (the enabled field: Easy Move and so on). On getting out, the rider stands at the "Exit position" and everything comes back
- On the vehicle, turn on **Only with a driver** in Vehicle Drive so it does not move (brakes) while nobody is in it
- Removing the vehicle while someone is riding removes the rider too

## The template script "Vehicle Camera"

Put it on a game camera (an entity with the Camera component). Follows the vehicle from behind and above, looking at it. Cars and motorcycles are followed only in their horizontal direction (no shaking on slopes or leans); airplanes with their direction and bank.

| Field | Meaning |
|---|---|
| Vehicle to follow | Empty: Ride puts in the vehicle it got into (until then, its parent) |
| Distance / Height | Behind / above the vehicle's center (m) |
| Look height | Looks this far above the vehicle's center (m) |
| Smoothing | How far behind it follows (s). 0: exactly |
| Keep out of walls | Casts a physics sphere from the vehicle's look point to the camera and moves in front of a wall or block it hits (the vehicle itself is skipped. Default: on) |

## The "Engine Sound" component (connector Vehicles × Audio)

Put it on a vehicle together with the usual **Audio Source** component (an engine loop as the sound, with Loop and Play on start on). Every frame it sets the Audio Source's pitch and volume from the engine rpm for cars and motorcycles, or the thrust for airplanes (distance, walls and the mixer stay the Audio Source's).

| Field | Meaning |
|---|---|
| Idle pitch / volume | At the lowest rpm (airplane: zero thrust) |
| Top pitch / volume | At the highest rpm (airplane: full thrust). A straight line in between |
| Silent when empty | Volume 0 while nobody is riding (Ride) |

- Engine Sound writes the Audio Source's "Volume" and "Pitch" every frame (the inspector values are not used)
- Without an Audio Source it says so once in the log

## The "Bicycle Sound" component (connector Vehicles × Audio)

Put it on a bicycle (a "Vehicle" of type Bicycle) to play two sounds, the chain and the tires. Each points to an entity with an Audio Source (Loop and Play on start on), such as a child of the bicycle. The sample uses `Assets/Sounds/chain.wav` (freewheel clicking) and `tire.wav` (rolling).

| Field | Meaning |
|---|---|
| Chain sound / Tire sound | The entity with the Audio Source. Empty: silent |
| Freewheel volume | Chain volume while rolling without pedaling |
| Pedaling volume | Chain volume while pedaling |
| Tire volume | Volume at top speed (0 when stopped; a straight line in between) |
| Slow / top-speed pitch | The pitch of both Audio Sources, a straight line over speed (the clicking gets faster when fast) |

- When starting off (up to 1 m/s) the chain volume also rises from 0
- If a pointed entity has no Audio Source it says so once in the log
