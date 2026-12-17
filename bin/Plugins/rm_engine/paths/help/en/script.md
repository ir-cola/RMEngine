# From scripts (rm::Path)

Use it with `#include "RMPath.h"`. The calls are the same for 3D and 2D things. What moves is a thing with the "Path Follower" component.

```cpp
#include "RMPath.h"

rm::Path::Play(lift);                        // starts moving (one stopped at the end starts over)
rm::Path::Stop(lift);                        // stops where it is
bool moving = rm::Path::Playing(lift);
rm::Path::SetSpeed(train, -3.0f);            // negative: runs backwards
rm::Path::SetProgress(train, 0.5f);          // to the middle of the path (0: start, 1: end)
float done = rm::Path::Progress(train);
rm::Path::SetDistance(train, 2.0f);          // to 2 from the start
float length = rm::Path::Length(rail);       // the path length (rail has the "Path" component)
rm::Vec3 p = rm::Path::PointAt(rail, 0.25f); // the point a quarter of the way along (world)
rm::Path::SetRoute(train, sideRail);         // take sideRail at the next branch (see Branches and merges)
rm::Entity on = rm::Path::CurrentPath(train); // the path object it is running on now
```

- Distances are lengths as seen from the path object (with the path object at scale 1, the same as world lengths)
- Placing it on a point with SetDistance or SetProgress counts that point as done (no pause, no event)
- Without the component, or with a path that cannot be used, nothing happens: it returns false / 0 and the console says so once

## Point events

Write a name in a path point's "Event" and it reaches the mover's script OnEvent when the pause at that point is over.

```cpp
void Guard::OnEvent(rm::Entity self, const rm::Event& e) {
    if (e.Is("LookAround")) {
        // e.number: the point's number (from 0), e.entity: the path object
    }
}
```

Add the template script **Log path events** to the mover and the events it receives are written to the console (to check when they arrive).
