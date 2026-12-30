# Your First Scene

This walkthrough builds a small lit scene from scratch in a new project. The
end result looks like this (a metallic PBR ball and a custom toon-shaded ball):

![A first scene: red metal ball and blue toon ball on a floor](../images/first-scene.png)

## 1. Create a project

Start the editor (it opens the sample project), then choose
**File → New Project…**:

- **Name**: `HelloWorld`
- **Location**: any folder, e.g. your home folder (**Browse…** opens the folder picker)
- **Pipeline**: **HDR**, for the tone-mapped, bloomy look in the screenshot above.
  (Basic is simpler, with no HDR, so bright highlights clip; None draws nothing until you write a pipeline.)

Click **Create**, then **Open without Saving**. The editor restarts into the new project,
which has an **empty scene**. The viewport shows only the background: you're
looking through the *editor camera*, which belongs to the editor rather than
the scene. Fly it with Alt + mouse / WASD (see
[Moving Around](../editor/navigation.md)).

> From a terminal, `./EchelonEditor ~/HelloWorld` also creates a project
> (with the Basic pipeline). See [Projects](../editor/projects.md).

## 2. Change the pipeline later (optional)

The pipeline lives in `Assets/Pipelines/Forward.ehpipeline` and hot-reloads on
save. To switch an existing project from Basic to HDR, paste the 3-pass example
from [The Render Pipeline](../rendering/pipeline.md#anatomy) into it.

## 3. Add a floor and an object

1. Right-click empty space in the **Hierarchy** → **Create Empty Entity**.
   Select it and rename it `Ground` in the Inspector.
2. **Add Component → Mesh**, and type `Plane` into its mesh field (or pick it
   from the arrow list). Set Scale to `20, 1, 20`.
3. Create an entity named `Ball` with a **Mesh** component, mesh `Sphere`,
   Position `0, 1, 0`.

`Cube`, `Plane` and `Sphere` are built-in meshes. You can use them without any
files on disk.

## 4. Give it a material

A mesh **without a Material component** is drawn in solid pink, the "missing
material" colour. To give it real lighting:

1. In the **Content Browser**, open `Assets/` and click **+ New → Material**.
   A file named `NewMaterial.ehmaterial` appears.
2. Select `Ball`, **Add Component → Material**, and drag `NewMaterial.ehmaterial`
   onto the Material field.
3. Under **Parameters**, change **BaseColor** to a colour you like, set
   **Metallic** to `1` and **Roughness** to `0.3`.
4. Click **Save Material** to write the values to disk.

Do the same for `Ground` (a second material with Metallic `0`, Roughness `0.8`).

## 5. Light

Create an entity named `Sun`, **Add Component → Light** (Directional by
default), and set its Rotation to `-50, -35, 0` so it shines down at an angle.
**Casts Shadows** is on by default.

## 6. Add a scene camera

The editor camera only exists in the editor. To see anything in
[Play Mode](../editor/play-mode.md), the scene needs its own camera: create an
entity named `Camera`, **Add Component → Camera** (leave **Primary** ticked), and
set Position `0, 3, 8`, Rotation `-15, 0, 0`. Without one, Play Mode shows a
black viewport.

## 7. Save

Press **Ctrl+S**. The scene is written to `Scenes/Default.ehscene` in your
project, and opens again next time.

## Shortcut: start from the sample project

Instead of starting empty, you can copy the sample project from the repository,
which already has a pipeline, materials and a model (see
[Projects](../editor/projects.md#creating-a-project)).

## Where to go next

- Import a model: [Meshes](../assets/meshes.md)
- Put a texture on it: [Textures](../assets/textures.md)
- Write the toon shader from the screenshot: [Writing Shaders](../rendering/shaders.md)
- Learn every component field: [Components Reference](../editor/components.md)
