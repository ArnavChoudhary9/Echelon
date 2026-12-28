# Introduction

Echelon is a C++20 game engine with a built-in editor. You build scenes from
**entities** and **components**, light them with physically based materials,
and render them through a **data-driven render pipeline** that you can extend
with your own shaders. You don't have to recompile anything to do this.

![The Echelon editor showing the default scene](images/editor-overview.png)

## What you can do today

| You want to…                                   | Where to look |
| ---------------------------------------------- | ------------- |
| Build the engine and open the editor           | [Installing and Building](getting-started/building.md) |
| Make a scene with meshes, lights and a camera  | [Your First Scene](getting-started/first-scene.md) |
| Change how an object looks                     | [Materials](assets/materials.md) |
| Import your own models and textures            | [Meshes](assets/meshes.md), [Textures](assets/textures.md) |
| Add post-processing or a custom render pass    | [The Render Pipeline](rendering/pipeline.md) |
| Write your own shaders                         | [Writing Shaders](rendering/shaders.md) |
| Draw scenes your own way                       | [Writing a Renderer](rendering/writing-a-renderer.md) |
| Write game code in C++                         | [Building Your Own Application](programming/application.md) |
| Build an optimised, shippable binary           | [Build Configurations](shipping/configurations.md) |

## Key ideas

- **Projects** are folders on disk. A project holds a `.ehproj` file, a
  `Scenes/` folder and an `Assets/` folder. Everything you make lives there.
- **Assets are text files.** Scenes, materials and render pipelines are
  YAML you can read and edit by hand. Shaders are [Slang](https://shader-slang.org/).
- **Hot reload.** Save an asset in your text editor and the running editor
  picks up the change. Shaders, materials, textures, meshes and pipelines all
  reload live.
- **Swappable renderer.** Drawing is done by a renderer *plugin* (the default
  is called **Ray**, a PBR renderer), loaded at startup as a shared library. You
  can [write your own](rendering/writing-a-renderer.md).

## What Echelon does not have (yet)

Be aware of these before you plan a project:

- **No scripting language.** Game logic is written in C++ (see
  [Building Your Own Application](programming/application.md)).
- **No physics or audio.**
- **OpenGL only.** The graphics layer is designed for more back ends, but only
  OpenGL 4.6 is implemented.
- **Play mode is a preview.** Pressing Play runs a throw-away copy of the scene
  with a placeholder spin animation; there is no gameplay runtime yet.
- **Windows support is untested.** The build scripts exist, but
  Linux is the primary platform.

## Conventions in this guide

- `bin/<config>-<os>-x86_64/` is the build output folder, for example
  `bin/Debug-linux-x86_64/`.
- Asset paths such as `Materials/Gold.ehmaterial` are **relative to the
  project's `Assets/` folder** unless stated otherwise.
