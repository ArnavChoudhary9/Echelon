# Play Mode

Play Mode previews the scene through its **primary camera**.

| Button  | Action |
| ------- | ------ |
| Play    | Start (or resume) Play Mode (`P` with the viewport focused) |
| Pause   | Freeze the simulation |
| Stop    | Leave Play Mode (`P` again) |
| Restart | Stop and immediately play again from the saved edit state |
| Step    | While paused, advance exactly one frame |

## What happens when you press Play

1. The editor makes a **copy** of the scene and runs that copy.
2. The view switches from the editor camera to the scene's camera that has
   **Primary** ticked. If the scene has no primary camera, the viewport goes
   **black** and shows *No primary camera in scene*. Add a Camera component to
   an entity to see anything in Play Mode.
3. On **Stop**, the copy is thrown away and you're back to the scene exactly as
   it was. Changes made during Play are never saved.

## Current limitations

There is no gameplay runtime yet. While playing, every mesh except one tagged
`Ground` slowly **spins** (a placeholder that shows the simulation is running).
Real behaviour has to come from C++. See
[Building Your Own Application](../programming/application.md).

You can't open a different scene or spawn meshes by drag-and-drop during Play
Mode.
