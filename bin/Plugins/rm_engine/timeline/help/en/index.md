# Timeline (cutscenes)

A door opens, the hero walks in, a light turns on, and a cue starts a script... A plugin for making "things that happen in a set order over time", laid out as bars with time across and "tracks" down. It works the same way as Unity's Timeline and Unreal's Sequencer.

- [From scripts (rm::Timeline)](script): play, pause, skip, and TimelineDone when it finishes

## How to make one

1. Open the "Timeline" tab (in the bottom row at first, next to Console and Assets) and press "+ Create a timeline". It makes a thing with the "Play a timeline" component (named "Timeline") and a timeline file (an .rmtimeline in Assets/Timelines)
2. Select the thing you want to move in the Hierarchy, and pick "Motion", "Active" or "Event" from "+ Track". The track's "role" becomes the thing's name, and role → thing goes into the component's "Bindings"
3. Press (or drag) the time ruler to show that moment in the Scene view (preview). Press ■ to stop previewing and the scene goes back as it was
4. Move the thing where you want it, set the time and press "◆ Key" to make a key at that time. You can also double-click an empty spot of a row to add one
5. When you press Play, it plays if the component's "Start on Play" is on

## Kinds of tracks

| Kind | What sits on the row | What it does |
|---|---|---|
| Motion | Keys (◆) | Moves between keys with each key's "Curve to the next key". It moves the position, rotation and scale that the track has turned on (default: position and rotation). "Hold" keys are squares and keep the value until the next key |
| Active | Bars | Makes the thing active only during the bars, and inactive outside them |
| Event | Flags | When playback passes that time, sends the key's name, number and text to OnEvent of the role's thing's scripts. With an empty role, it goes to the thing with the component |

- Motion tracks whose "Values" is "Difference from the value when it started" add the key values to the values when playback started (scale is multiplied). You can reuse one timeline with things in other places
- The eye button on a track stops that track (it does not play)
- Press a track, key, bar or event to change its values in the panel on the right of the tab (time, position, curve, name...). Delete removes it. Drag keys and bars to move their time (grab the end of a bar to change its length)

## ● Record

While "● Record" is on, moving a previewed thing with the Scene view gizmo or the Inspector does not move the thing itself; the new value becomes a key at the current time (you can undo it). Without Record, moving a previewed thing is undone and a note appears in the Console (preview values are never saved).

## The "Play a timeline" component

| Field | Meaning |
|---|---|
| Timeline | The .rmtimeline to play |
| Start on Play | When off, start it with rm::Timeline::Play(thing) in a script |
| When it ends | Stay at the end / Go back to before it played (the values and active state of the things it moved) / Loop |
| Bindings | A table that ties track "roles" to things in the scene. Roles not in the table look for a thing with the same name (if none is found, the Console says so once) |

- Values are written through the same port as Tween, so it works for 3D and 2D things. Things with a rigidbody become kinematic only while they are moved (when the physics plugin is in)

## Sample

The new-project sample "Timeline sample (3D)" lets you try a door rising, a box moving and turning, and a light turning on. Add a script to receive the event track's "DoorOpened" and "BoxArrived" in OnEvent.
