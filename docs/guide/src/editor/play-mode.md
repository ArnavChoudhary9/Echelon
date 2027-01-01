# Play Mode

Play Mode previews the scene through its **primary camera**.

| Button  | Action |
| ------- | ------ |
| Play    | Start (or resume) Play Mode (`Ctrl+P`) |
| Pause   | Freeze the simulation |
| Stop    | Leave Play Mode (`Ctrl+P` again) |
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

## Handles while paused

While paused you can select entities and use the
[move, rotate and scale handles](navigation.md#moving-rotating-and-scaling),
seen through the game's camera. **Stop** takes the changes back with everything
else. The camera you are looking through, and its parents, have no handles.

The [light and camera icons](navigation.md#lights-and-cameras) show while paused
too, without one for that camera.

## Scripts

Play runs the [scripts](../scripting/writing-scripts.md) on the scene's entities. Plain keys, `P`
and `` ` `` included, go to them while the viewport has focus; after pressing the **Play** button,
click the viewport (again after **Restart**). **Esc** releases a locked cursor. While the game has
the input, `Ctrl+S`, `Ctrl+O` and `Ctrl+Shift+N` are its keys too and do nothing in the editor
(pause, or click another panel, to use them); `Ctrl+P` and `F1` still work.

[Input actions](input-actions.md) follow the same rule, controllers included, and
`Input.ehinput` is reloaded during Play.

A script error pauses Play and shows the file and line in the [Console](console.md). Saving a
script during Play [reloads it](../scripting/writing-scripts.md#changing-a-script-while-it-runs).

To play a project outside the editor, see [the runner](../shipping/runner.md).

## Current limitations

You can't open a different scene or spawn meshes by drag-and-drop during Play Mode. There is no
physics or collision: scripts compare positions themselves.
