# Your First Scene

This walkthrough builds a small lit scene from scratch in a new project. The
end result looks like this (a metallic PBR ball and a custom toon-shaded ball):

![A first scene: red metal ball and blue toon ball on a floor](../images/first-scene.png)

## 1. Create a project

```bash
cd bin/Debug-linux-x86_64/EchelonEditor
./EchelonEditor ~/EchelonProjects/HelloWorld
```

The folder doesn't exist yet, so Echelon creates a project there.

**What you'll see:** a new scene has no camera, so the editor fills it with a
*demo layout*: a camera, a ground plane, spheres, a cube, a monkey and four
lights. The demo's materials point at files from the sample project that your
new project doesn't have, so the objects are drawn in rainbow "surface
direction" colours by the Flat debug shader.

For this walkthrough, keep **Camera** and **Sun**, and delete everything else:
right-click each entity in the Hierarchy and choose **Delete**.

## 2. Add the render pipeline

A new project has no render pipeline, so the renderer falls back to a single
basic pass with no HDR, bloom or tone mapping. Give it the standard one:

1. Create the folder `Assets/Pipelines/` in your project.
2. Create `Assets/Pipelines/Forward.ehpipeline` and paste in the 3-pass example
   from [The Render Pipeline](../rendering/pipeline.md#anatomy).
3. Restart the editor (Ctrl+S first if you want to keep the deletions).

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

A mesh **without a Material component** is drawn with the Flat debug shader,
which colours it by surface direction. To give it real lighting:

1. In the **Content Browser**, open `Assets/` and click **+ New → Material**.
   A file named `NewMaterial.ehmaterial` appears.
2. Select `Ball`, **Add Component → Material**, and drag `NewMaterial.ehmaterial`
   onto the Material field.
3. Under **Parameters**, change **BaseColor** to a colour you like, set
   **Metallic** to `1` and **Roughness** to `0.3`.
4. Click **Save Material** to write the values to disk.

Do the same for `Ground` (a second material with Metallic `0`, Roughness `0.8`).

## 5. Light

The demo **Sun** you kept is a directional light. Select it to tweak it, or add
your own: **Add Component → Light** on any entity, then set its Rotation (for
example `-50, -35, 0`) so it shines down at an angle. **Casts Shadows** is on by
default.

## 6. Save

Press **Ctrl+S**. The scene is written to `Scenes/Default.ehscene` in your
project, and opens again next time.

## Shortcut: start from the sample project

Instead of steps 1–2, you can copy the sample project from the repository,
which already has a pipeline, materials and a model (see
[Projects](../editor/projects.md#creating-a-project)).

## Where to go next

- Import a model: [Meshes](../assets/meshes.md)
- Put a texture on it: [Textures](../assets/textures.md)
- Write the toon shader from the screenshot: [Writing Shaders](../rendering/shaders.md)
- Learn every component field: [Components Reference](../editor/components.md)
