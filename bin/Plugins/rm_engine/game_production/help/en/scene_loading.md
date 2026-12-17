# Loading Scenes in the Background, Adding Scenes, Keeping Entities

Scene switches load in the background. The scene file, models, images and sounds are read on another thread and uploaded to the GPU before the switch, so even a large scene does not freeze the screen.

## While switching
- **Curtain transitions** (Fade, Wipe with a solid curtain, and so on): the curtain stays closed until loading finishes, then opens on the next scene
- **Show-through transitions, Cross-fade and others**: the current scene keeps running until loading finishes, then the transition starts
- **Cut**: the current scene keeps running and switches right after the frame loading finishes
- A scene that cannot be loaded: the current scene stays and a closed curtain opens again (the reason goes to the console)
- Stopping with ■ throws away anything half loaded

## Loading scene
Pick a scene for "Loading scene" in File ▸ Game settings ▸ Scene settings to show it while the next scene is still loading after the curtain has closed. When loading finishes, the curtain closes again and switches to the next scene.
- Progress bar: in that scene's script, use `rm::Game::LoadProgress()` (0..1, never goes back) as the bar width. `rm::Game::LoadingScene()` gives the name of the scene being loaded
- When empty, the curtain simply stays closed

## Keep when switching scenes
- An entity with "Keep when switching scenes" in the inspector moves to the next scene with everything inside it when the scene switches during Play. Its id stays the same and its scripts keep running without EndPlay or BeginPlay (for music, managers, the player)
- From scripts: `rm::Game::Keep(e)` (`Keep(e, false)` to undo) and `rm::Game::IsKept(e)`
- A kept entity whose parent is not kept moves to the top level (reported once in the console)
- If a kept id collides with one in the next scene, the next scene's entity gets a new id
- Two entities with the same name are both kept

## Always-loaded scene
The scene picked for "Always-loaded scene" in File ▸ Game settings ▸ Scene settings is loaded on top of the first scene when the game starts, and everything in it is kept. It cannot be removed and is not part of the saved "world".

Scenes picked for "Always-loaded scene" and "Loading scene" must also be in the game's scene list (the Scenes panel); otherwise they are not used.

## Adding scenes (Play only)
- `rm::Game::AddScene("Room2")`: loads another scene in the background and adds it to the current one. Added entities get new ids and their scripts receive BeginPlay
- `rm::Game::SceneAdded("Room2")`: whether it has finished loading and was added
- `rm::Game::RemoveScene("Room2")`: removes everything that scene added (except kept entities)
- Switching with `LoadScene` also removes added scenes

## Loading ahead
`rm::Game::Preload("Stage2")` loads a scene in the background without switching. A later `LoadScene("Stage2")` switches at once. `rm::Game::Loading()` tells whether something is loading.
