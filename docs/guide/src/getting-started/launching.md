# Launching the Editor

Run the editor from its output folder:

```bash
cd bin/Debug-linux-x86_64/EchelonEditor
./EchelonEditor
```

With no arguments the editor opens `./DefaultProject` **in the current
working directory**, so to get the sample project start it from its own folder as shown (the build
places a copy of `DefaultProject` there).
That's a sample project with a ground plane, five PBR spheres, a textured cube,
a monkey model, and four lights.

## Opening a different project

Pass a project folder, or a `.ehproj` file, as the first argument:

```bash
./EchelonEditor ~/Games/MyGame            # folder that contains a .ehproj
./EchelonEditor ~/Games/MyGame/MyGame.ehproj
```

If the path doesn't contain a project yet, Echelon **creates one there**. The
project is named after the folder and gets an empty `Default.ehscene`. This is
currently how you make a new project; see [Projects](../editor/projects.md).

## What happens at startup

1. The asset system starts and scans the project's `Assets/` folder.
2. The project and its **start scene** load. If the start scene is missing or
   corrupt, an empty one opens in its place (a corrupt file is
   [backed up first](../editor/projects.md#recovery-behaviour)).
3. A window opens and the default renderer plugin (`Ray`) loads.
4. The editor UI appears.

## Logs

Log messages go to the editor's [Console](../editor/console.md), to the
terminal, and to files next to the executable (`ECHELON.log` is not written in
Dist builds). Replies to Console commands, and errors from opening or creating a
project, appear only in the Console.

- `ECHELON.log`: engine messages (asset loading, shader compilation, renderer)
- `Echelon Editor.log`: application messages

When something doesn't look right, the logs are the first place to look.
Shader compile errors, missing assets and unresolved materials are all
reported there. Debug and Release builds also write Chrome-trace profiling
files (`profile_startup.json`, `profile_runtime.json`,
`profile_shutdown.json`), each limited to about 100 MB. Open them in `chrome://tracing` or
[Perfetto](https://ui.perfetto.dev).

## Window size

The editor opens at 1920×1080, and its default layout is tuned for that size or
larger. If the 3D viewport looks small, **maximize the window**. You can also drag
the panel splitters, and the editor saves your layout in `imgui.ini`.
