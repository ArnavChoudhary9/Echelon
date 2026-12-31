# Launching the Editor

Start the editor from any folder:

```bash
bin/Debug-linux-x86_64/EchelonEditor/EchelonEditor
```

With no arguments the editor opens the **most recent project**. If there is none, or it
is gone or can't be loaded, it opens your own copy of the sample project, in
`~/.local/share/Echelon/DefaultProject`. The copy is made from the `DefaultProject` beside
the executable the first time it's needed, and never overwritten: delete the folder to get a fresh one.
That's a small [game](../scripting/sample-game.md): press Play and collect the spheres with the monkey.
A copy made by an older version is kept as it is; move the folder away to get the new sample.

## Opening a different project

Pass a project folder, or a `.ehproj` file, as the first argument:

```bash
./EchelonEditor ~/Games/MyGame            # folder that contains a .ehproj
./EchelonEditor ~/Games/MyGame/MyGame.ehproj
```

If the path doesn't contain a project yet, Echelon **creates one there**. The
project is named after the folder and gets an empty `Default.ehscene`. This is
currently how you make a new project; see [Projects](../editor/projects.md).

The sample beside the executable opens this way too, but is not remembered as recent; nor is any
other project in the editor's own folder if that folder is read-only.

`--help` and `--version` print and exit. Any other argument that starts with `-` is refused.

## What happens at startup

1. The asset system starts and scans the project's `Assets/` folder.
2. The project and its **start scene** load. If the start scene is missing or
   corrupt, an empty one opens in its place (a corrupt file is
   [backed up first](../editor/projects.md#recovery-behaviour)).
3. A window opens and the default renderer plugin (`Ray`) loads.
4. The editor UI appears.

## Logs

Log messages go to the editor's [Console](../editor/console.md), to the
terminal, and to files in `~/.local/state/Echelon/` (the engine logs are not written in
Dist builds). Replies to Console commands, and errors from opening or creating a
project, appear only in the Console.

- `ECHELON-EchelonEditor.log`: engine messages (asset loading, shader compilation, renderer).
  The runner writes its own, `ECHELON-EchelonRunner.log`
- `Echelon Editor.log`: application messages

When something doesn't look right, the logs are the first place to look.
Shader compile errors, missing assets and unresolved materials are all
reported there.

## Profiling traces

Debug builds, and Release builds started with the environment variable `ECHELON_PROFILE=1`,
write Chrome-trace files to the same folder (`profile_startup.json`, `profile_runtime.json`,
`profile_shutdown.json`), each limited to about 100 MB:

```bash
ECHELON_PROFILE=1 ./EchelonEditor
```

Open them in `chrome://tracing` or
[Perfetto](https://ui.perfetto.dev).

## Window size

The editor opens at 1920×1080, and its default layout is tuned for that size or
larger. If the 3D viewport looks small, **maximize the window**. You can also drag
the panel splitters, and the editor saves your layout in `~/.config/Echelon/imgui.ini`.

## Where the editor keeps its files

The editor writes nothing to its own folder or the current one:

| Folder | Holds | Moved by |
| ------ | ----- | -------- |
| `~/.config/Echelon` | panel layout, recent projects, Console history | `XDG_CONFIG_HOME` |
| `~/.local/share/Echelon` | your copy of the sample project | `XDG_DATA_HOME` |
| `~/.local/state/Echelon` | logs and profiling traces | `XDG_STATE_HOME` |
