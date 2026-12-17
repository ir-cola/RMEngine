# Branches and merges

A follower can leave a path partway along onto another path (a branch), and at the end of the branch come back to the original path (or another one) (a merge). Use it for railway switches, detours on a patrol, shortcuts and so on.

## How to set it up

1. Place the main path and the branch path on separate objects (both with the "Path" component). Put the first point of the branch path where it branches off
2. On the main path, pick the branch path object in "Branch" of the point where it branches
3. Write the name of a **bool global variable** in "Switch variable" (create it under "Global variables" in the game settings). On: take the branch, off: stay on the main path
4. On the branch path (shape "Line"), put the main path object in "Merge into" and the index (from 0) of the point to return to in "Merge point". Empty: at the end of the branch, the follower does what its "At the end" says

When a path is selected in the scene view, the paths it connects to are drawn faintly and the connections as dashed lines (branch: the start point colour, merge: the path colour).

| Field | Where | Meaning |
|---|---|---|
| Branch | Path point | The path that branches off here. Taking it runs from that path's first point. Empty: no branch |
| Switch variable | Path point | Name of a bool global variable. On: take the branch. Empty: take it only when a script decides with `rm::Path::SetRoute` |
| Merge into | Path (Line) | The path to move to on reaching the last point |
| Merge point | Path (Line) | Index of the point on that path (from 0) |

## Rules

- Whether to take a branch is decided after the pause at that point and after its event is sent. The order is **the script's SetRoute > the switch variable > stay on the current path**
- Taking a branch arrives at the branch path's first point (that point's pause, event and branch also apply)
- Merging arrives at the merge point, and that point's pause, event and branch also apply (it can go straight onto another branch)
- The variable is read only when leaving the point. Turning it off while on the branch does not pull the follower back; it runs to the end of the branch
- At the end of a branch with no merge, "Back to start" returns to the start of the follower's own "Path" (the main path). "Stop" stops there and "Turn back" goes back along the branch
- Any number of followers can run on one path, and each one keeps track of which path it is on
- Branches may form loops (detours that come back to the same place, figure eights). But a loop with almost no length (arriving and immediately moving on again) is stopped once a follower moves between paths more than 64 times in one frame, with one message in the console
- Circle paths have no points, so they cannot branch (they can be the target of a branch or a merge)

## Running backwards or turning back

While the speed is negative (running backwards) and while coming back with "Turn back", the follower **does not take branches or merges**. Going back follows the path it is on (it does not remember the way it came). If you want something to go back and forth on a path with branches, split the back-and-forth part into a separate path without branches. Not recommended.

## Preview

The inspector preview (slider and ▶) moves only along the follower's own "Path" (it does not take branches or merges). Check branches with Play.

## From scripts

```cpp
#include "RMPath.h"

rm::Path::SetRoute(train, sideRail);          // take sideRail at the next branch (a point with a branch)
rm::Path::SetRoute(train, rm::Entity());      // stay on the current path at the next branch (even if the variable is on)
rm::Entity on = rm::Path::CurrentPath(train); // the path object it is running on now
```

- SetRoute decides only the **next branch** for that one follower. If the path you pick is not that point's branch, it stays on the current path; either way it is used once and cleared
- A point's event and its branch are decided at the same moment, so calling SetRoute after receiving that point's event is too late for that point. Decide earlier, for example on the previous point's event
- Distance, Progress, SetDistance and SetProgress use the path it is running on now (CurrentPath)
- Starting again with `rm::Path::Play` (for a follower stopped at the end) goes back to the start of its own "Path" (the main path)
