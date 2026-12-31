# Projects

A project is a folder. Everything a game needs (scenes, models, textures,
materials, shaders, render pipeline) lives inside it.

```text
MyGame/
├── MyGame.ehproj          project file
├── Scenes/
│   └── Default.ehscene    scenes
├── Builds/                created automatically, currently unused
├── Resources/             created automatically, currently unused
└── Assets/                all other assets
    ├── Input.ehinput      the input actions
    ├── Materials/
    ├── Meshes/
    ├── Images/
    ├── Shaders/
    └── Pipelines/
        └── Forward.ehpipeline   (optional) the render pipeline
```

Only `Scenes/` and `Assets/` are required. How you organise sub-folders of
`Assets/` is up to you. The folder names above are conventions, not rules,
**except** `Pipelines/Forward.ehpipeline`, which the renderer looks for by that
exact path (see [The Render Pipeline](../rendering/pipeline.md)).

## The `.ehproj` file

```yaml
Project:
  Name: MyGame
  StartScene: Default.ehscene
  Renderer: Ray
```

| Key          | Meaning |
| ------------ | ------- |
| `Name`       | Display name of the project |
| `StartScene` | Scene opened at startup, **relative to `Scenes/`** (default `Default.ehscene`). It must be inside the project folder; a symlink there may lead to a `.ehscene` file elsewhere. Anything else is ignored with an error. |
| `Renderer`   | Renderer the project uses: a folder name in `Renderers/`. Without it, the build's default. A name that isn't installed opens the project without a picture, with an error. |

To change which scene opens first, edit `StartScene`.

### Changing the renderer

**File → Renderer** lists the installed renderers; the current one is ticked.
Picking another asks whether to save your scene, stores the choice in the
`.ehproj` and **restarts the editor**.

## Creating a project

**File → New Project…** (`Ctrl+Shift+N`) opens the New Project dialog:

| Field    | Meaning |
| -------- | ------- |
| Name     | The project's name. A folder with this name is created inside *Location*. |
| Location | The parent folder (your home folder if the open project is a shipped sample). **Browse…** opens your system's folder picker, or type the path. |
| Renderer | The installed renderer the project uses. |
| Pipeline | The starting render pipeline: **None**, **Basic** (default) or **HDR**. See [Pipeline presets](../rendering/pipeline.md#pipeline-presets). |

The line under the fields shows the folder that will be created, or why it
can't be (empty name, missing location, folder not empty, a project already
there). **Create** builds the project, then asks whether to save your current
scene, and the editor **restarts into the new project**. If **Browse…** or
**Create** fails, the dialog stays open and shows the error in red; the error
is also in the [Console](console.md).

You can also skip the dialog and point the editor at an empty or non-existent
folder; that creates a project with the Basic pipeline:

```bash
./EchelonEditor /path/to/MyGame
```

Either way, a brand-new project has:

- An **empty** scene, with no camera or lights. The editor views it through its own
  editor camera; add a scene camera for Play Mode.
- `Assets/Pipelines/Forward.ehpipeline`, copied from the preset you picked.
  Edit it freely (see [The Render Pipeline](../rendering/pipeline.md)).

## Opening a project

- **File → Open Project…** (`Ctrl+O`): pick the project's `.ehproj` file.
- **File → Open Recent**: the last 10 projects you opened, newest first. The
  current project is greyed out; **Clear Recent** empties the list. The list is
  stored in `~/.config/Echelon/recent.yaml` (or `$XDG_CONFIG_HOME/Echelon/`).
- From a terminal: `./EchelonEditor /path/to/MyGame` (the folder or its `.ehproj`).

Opening another project **restarts the editor** after asking whether to save
the current scene, so nothing from the old project stays loaded.

If **Open Project…** fails, for example because the file you picked isn't a
`.ehproj`, the [Console](console.md) comes to the front with the error.

> **Only open projects you trust.** A project's scripts can crash or hang the editor, even without
> Play: selecting an entity runs their constructors.

A quick way to start with working examples is to copy the sample project from
the repository:

```bash
cp -r <repo>/DefaultProject ~/MyGame
mv ~/MyGame/DefaultProject.ehproj ~/MyGame/MyGame.ehproj   # optional rename
./EchelonEditor ~/MyGame
```

## Recovery behaviour

Echelon tries hard to always open:

- If the `.ehproj` you open is missing or unreadable but the folder has another
  readable one, that one is opened.
- If the folder has no readable `.ehproj`, a fresh project is created in that
  folder. The unreadable file is kept as `.ehproj.bak`, and your existing
  `Assets/` and `Scenes/` files are not touched.
- If the start scene is missing, an empty scene is opened under the same name.
  It is only written to disk when you save.
- If the start scene is corrupt, the same happens, and a copy of the broken file
  is kept beside it as `<name>.ehscene.bak` (`.bak1`, … if that exists). The
  [Console](console.md) shows where. To repair a scene, close the editor
  **without saving** and fix the original file.
- If the scene file was changed by another program (`git pull`, a text editor) since you
  opened or saved it, saving first keeps that version as `<name>.ehscene.bak` and says so in the Console.
- Files that a link leads outside the project are not written: no new project files, renderer
  change, new material or `.meta` there. A linked scene or start scene is saved after you confirm.
- A save that fails (disk full, read-only file) leaves the old file as it was.
  The exit, switch-project and open-scene prompts then stay open and show the error.

## Version control

Commit everything in the project folder, including the `.meta` files
described in [How Assets Work](../assets/overview.md). Those files hold
the IDs that scenes use to find assets.
