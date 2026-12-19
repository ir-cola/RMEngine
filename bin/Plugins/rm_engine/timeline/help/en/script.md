# From scripts (rm::Timeline)

```cpp
#include "RMTimeline.h"

rm::Timeline::Play(director);              // play (from where it stopped; from the start if it had finished)
rm::Timeline::Pause(director);             // stop where it is
rm::Timeline::Stop(director);              // stop and go back to the start (values stay as they are)
rm::Timeline::Seek(director, 2.5f);        // go to that time (no events are sent)
rm::Timeline::Skip(director);              // go to the end (sends the skipped events in order)
float t = rm::Timeline::Time(director);    // the current time (seconds)
float len = rm::Timeline::Length(director);
bool on = rm::Timeline::Playing(director);
```

`director` is a thing with the "Play a timeline" component. Passing a thing without it prints a note to the Console once.

## Swapping in another timeline

```cpp
RM_PROPERTY(Edit, Label="Ending") rm::TimelineRef ending;

rm::Timeline::Play(director, ending);      // swap it in and play from the start
```

Drag an .rmtimeline from the Assets panel into an `rm::TimelineRef` field.

## When it ends, and events

```cpp
void OnEvent(const rm::Event& e) override {
    if (e.Is(rm::Timeline::kDone)) {        // "TimelineDone". e.text is the timeline file's name
        // go to the next scene
    }
    if (e.Is("DoorOpened")) {               // the name of a key on an event track
        float n = e.number;                 // the key's "number"
    }
}
```

- TimelineDone reaches OnEvent of the thing with the component. It does not come when "When it ends" is "Loop"
- Keys on event tracks reach the role's thing (the thing with the component if the role is empty)
