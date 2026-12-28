# How Assets Work

An asset is any file under your project's `Assets/` folder that Echelon knows
how to load:

| Extension | Asset type | Page |
| --------- | ---------- | ---- |
| `.obj` | Mesh | [Meshes](meshes.md) |
| `.png` `.jpg` `.jpeg` `.tga` `.bmp` `.psd` `.gif` `.hdr` | Texture | [Textures](textures.md) |
| `.ehmaterial` | Material | [Materials](materials.md) |
| `.ehmaterialtype` | Material template | [Custom Material Templates](../rendering/material-templates.md) |
| `.slang` | Shader | [Writing Shaders](../rendering/shaders.md) |
| `.ehpipeline` | Render pipeline | [The Render Pipeline](../rendering/pipeline.md) |
| `.ehscene` | Scene (lives in `Scenes/`) | [Scenes](../editor/scenes.md) |

## Referring to assets

Wherever a field asks for an asset, you can give it one of these:

- **A path relative to `Assets/`**, for example `Materials/Gold.ehmaterial` or
  `Meshes/Monkey.obj`. This is what you'll use almost always.
- **A built-in name.** Built-ins exist without any file in your project:
  - meshes `Cube`, `Plane`, `Sphere`
  - material `DefaultMaterial`, the renderer's default material
  - material templates shipped with the renderer, such as `PBR.ehmaterialtype`
  - shaders shipped with the renderer, such as `PBR.slang`, `Bloom.slang` and
    `Tonemap.slang` (used by bare name in pipelines)

The file must really be inside `Assets/`: paths or symbolic links that lead out
of it are refused.

## `.meta` files

The first time Echelon sees an asset it writes a small sidecar file next to
it, for example `Gold.ehmaterial.meta`:

```yaml
Handle: 6ef0fa11-5a10-4d58-991b-63778d628988
Type: Material
```

The `Handle` is the asset's permanent ID. Scenes store it alongside the path,
so references keep working.

- **Commit `.meta` files** together with their assets.
- When you move or rename an asset outside the editor, move its `.meta` with it.
- If you delete a `.meta`, a new ID is generated and anything that referred
  to the old one falls back to the path.
- If you copy an asset together with its `.meta`, the copy gets a new ID. The
  file with the oldest `.meta` keeps the original one.
- A damaged `.meta` is replaced, with a warning in the Console.

## Hot reload

In Debug and Release builds the editor watches your project folder. When you
save a file in another program, such as a shader in your text editor, a
texture in an image editor, or a material or pipeline by hand, the asset
reloads and everything that uses it updates on the next frame.

- A shader that fails to compile keeps the last working version and logs the
  error. Fix it, save again, and it reloads.
- Hot reload is **compiled out of Dist builds** (see
  [Build Configurations](../shipping/configurations.md)).
