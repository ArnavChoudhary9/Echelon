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
```

| Key          | Meaning |
| ------------ | ------- |
| `Name`       | Display name of the project |
| `StartScene` | Scene opened at startup, **relative to `Scenes/`** |

To change which scene opens first, edit `StartScene`.

## Creating a project

There is no *New Project* dialog yet. Point the editor at an empty or
non-existent folder:

```bash
./EchelonEditor /path/to/MyGame
```

Echelon creates `MyGame.ehproj`, `Scenes/Default.ehscene` and the folders.
Two things to know about a brand-new project:

- Its scene is **empty**, with no camera or lights. The editor views it through its own
  editor camera; add a scene camera for Play Mode.
- It gets `Assets/Pipelines/Forward.ehpipeline`, the **basic pipeline** (one
  pass straight to the screen). Extend it, or delete it to use the identical
  built-in fallback (see [The Render Pipeline](../rendering/pipeline.md)).

A quick way to start with working examples is to copy the sample project from
the repository:

```bash
cp -r <repo>/DefaultProject ~/MyGame
mv ~/MyGame/DefaultProject.ehproj ~/MyGame/MyGame.ehproj   # optional rename
./EchelonEditor ~/MyGame
```

## Recovery behaviour

Echelon tries hard to always open:

- If the `.ehproj` is missing or unreadable, a fresh project is created in that
  folder. Your existing `Assets/` and `Scenes/` files are not touched.
- If the start scene is missing or corrupt, an empty scene is opened under the
  same name. It is only written to disk when you save.

## Version control

Commit everything in the project folder, including the `.meta` files
described in [How Assets Work](../assets/overview.md). Those files hold
the IDs that scenes use to find assets.
