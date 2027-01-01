# Running Without the Editor

`EchelonRunner` plays a project's start scene, scripts included, in a plain window. It is built with
the editor and runs from the build folder; the AppImage does not include it.

```bash
./bin/Release-linux-x86_64/EchelonRunner/EchelonRunner path/to/project   # a folder or its .ehproj
```

- The view comes from the camera with **Primary** ticked. Without one the window stays empty.
- [Input actions](../editor/input-actions.md) come from the project's `Assets/Input.ehinput`.
- Scripts get keys, mouse and controllers whenever the window has focus. Click to give a script back the cursor
  after **Esc** (or after switching windows) released it.
- A script that fails is logged once and switched off; the rest keeps running. There is no pause.
- Closing the window runs `OnDestroy`. Ending the process another way (`Ctrl+C`) does not.
- `Debug::Log` lines and script errors go to the terminal. Release and Debug builds also write
  `Echelon Runner.log` and `ECHELON-EchelonRunner.log` to the [log folder](../getting-started/launching.md).

[Scripts](../scripting/writing-scripts.md) can crash or hang it: only run projects you trust.
Try it on the [sample game](../scripting/sample-game.md).

The runner never creates, repairs or saves anything in the project. A wrong path, or a start scene
that is missing or can't be read, ends it with a message and a non-zero exit code.
