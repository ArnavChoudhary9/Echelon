# The Render Pipeline (.ehpipeline)

How a frame is drawn is described by a text file in your project:

```text
Assets/Pipelines/Forward.ehpipeline
```

Renderers on the base renderer, such as Ray and Toon, use it; the Compute
renderer ignores it. The renderer loads **this exact path**. If the file is missing, it falls back
to a built-in copy of the Basic preset (below).

## Pipeline presets

The New Project dialog copies a preset of the chosen renderer into
`Forward.ehpipeline`. Ray has these (Toon has None and Basic):

| Preset | What you get |
| ------ | ------------ |
| **None** | No passes at all. The viewport is black until you write your own pipeline. For people who want to build rendering from scratch. |
| **Basic** (default) | One forward pass straight to the screen, plus depth. No HDR, MSAA, bloom or tone mapping; `PBR.slang` gamma-encodes itself. |
| **HDR** | 4× MSAA forward into a linear HDR target, the renderer's bloom, then ACES tone mapping to the screen. The look of the sample project. |

The presets are plain files in `Renderers/<Name>/Templates/Pipelines/` next to
the editor executable. Add your own `.ehpipeline`
there and it appears in the dialog; its leading `#` comment lines become the
description.

A pipeline with **no passes** is valid and draws nothing (black). Only a
*missing* file, or one that fails to parse or compile, falls back to Basic; the
console says why. A mistyped `format:`, `size:`, `type:`, `load:` or `store:` counts as failing to parse. So
does one that names a shader file that doesn't exist, such as a pipeline written
for another renderer; the console says which, and your file is left as it is. A
shader that exists but doesn't compile is not replaced: its pass draws nothing.

The Basic preset looks like this:

```yaml
RenderPipeline:
  resources:
    - { name: depth, format: D32_FLOAT, size: swapchain }
  passes:
    - name: forward
      type: graphics
      color:
        - { resource: "$backbuffer", load: clear, store: store, clear: [0.1, 0.1, 0.12, 1.0] }
      depth: { resource: depth, load: clear, store: dontcare }
```

It draws the scene straight to the screen, with no HDR, bloom or tone mapping.
`PBR.slang` notices this and gamma-encodes its own output; highlights above 1
are clipped.
If you delete the file, the renderer uses an identical built-in version. For
the full look, replace it with the 3-pass example below. (The sample project's own
`Forward.ehpipeline` also uses its `Shaders/BloomTint.slang`, so if you copy
that file, copy the shader too.)

Edits hot-reload: save the file and the pipeline rebuilds immediately.

## Anatomy

A pipeline has two lists:

- **resources**: named textures that passes render into or read from.
- **passes**: the steps of the frame. Each pass reads some resources and
  writes others.

You don't have to list passes in execution order. Echelon works out the order
from what each pass reads and writes.

```yaml
RenderPipeline:
  resources:
    - { name: hdr,   format: RGBA16_FLOAT, size: swapchain }
    - { name: depth, format: D32_FLOAT,    size: swapchain }
    - { name: bloom, format: RGBA16_FLOAT, size: fixed, width: 640, height: 360 }
  passes:
    - name: forward                     # 1. draw the scene in HDR
      type: graphics
      samples: 4
      color:
        - { resource: hdr, load: clear, store: store, clear: [0.02, 0.03, 0.05, 1.0] }
      depth: { resource: depth, load: clear, store: dontcare }

    - name: bloom                       # 2. glow from bright pixels
      type: compute
      shader: Bloom.slang
      inputs:
        - { resource: hdr,   binding: 0 }
        - { resource: bloom, binding: 1, storage: true }
      groups: [80, 45, 1]

    - name: tonemap                     # 3. combine + tone map to the screen
      type: fullscreen
      shader: Tonemap.slang
      inputs:
        - { resource: hdr,   binding: 0 }
        - { resource: bloom, binding: 1 }
      color:
        - { resource: "$backbuffer", load: dontcare, store: store }
```

## Resources

| Key      | Values | Meaning |
| -------- | ------ | ------- |
| `name`   | any unique identifier | How passes refer to it |
| `format` | see below | Pixel format |
| `size`   | `swapchain` (default) or `fixed` | Follow the viewport size, or use a fixed size |
| `scale`  | number, default `1.0` | For `swapchain` size: fraction of the viewport (e.g. `0.5` = half resolution), up to `4` |
| `width`, `height` | integers, 1 to 16384 | For `fixed` size |

**Formats** (case-insensitive): `RGBA8_UNORM`/`rgba8`, `RGBA8_SRGB`,
`BGRA8_UNORM`, `BGRA8_SRGB`, `RGBA16_FLOAT`/`rgba16f`, `RGBA32_FLOAT`/`rgba32f`,
`R8_UNORM`, `RG8_UNORM`, `R16_FLOAT`, `RG16_FLOAT`, `R32_FLOAT`, `RG32_FLOAT`,
and depth formats `D16_UNORM`, `D24_UNORM_S8_UINT`, `D32_FLOAT`,
`D32_FLOAT_S8_UINT`.

The special name **`$backbuffer`** is the screen (or the editor viewport). You
don't declare it.

## Passes

| Key       | Applies to | Meaning |
| --------- | ---------- | ------- |
| `name`    | all        | Unique name |
| `type`    | all        | `graphics`, `fullscreen` or `compute` |
| `enabled` | all        | `false` to switch the pass off (default `true`) |
| `shader`  | fullscreen, compute, optional for graphics | Shader to run |
| `samples` | graphics   | MSAA sample count (default 1, up to 64 or what the GPU supports) |
| `color`   | graphics, fullscreen | List of colour outputs |
| `depth`   | graphics   | Depth output |
| `inputs`  | fullscreen, compute | Textures the shader reads (or, for compute, writes) |
| `groups`  | compute    | Dispatch size `[x, y, z]` in thread groups, up to 65535 each |

Input `binding` numbers go from 0 to 79. Numbers outside these ranges are moved
to the nearest limit, with a warning in the Console.

### Pass types

- **graphics**: draws every mesh in the scene with its own material. The scene
  is only drawn when one graphics pass is named `forward` (the Console
  warns if none is). If you
  give it a `shader`, every mesh is drawn with **that** shader instead, which
  is useful for depth-only, normals or ID passes.
- **fullscreen**: runs a shader once over the whole output, for post-processing.
- **compute**: runs a compute shader. Mark the input it writes with
  `storage: true`. Every resource the shader declares needs an input at its
  binding number, or the pass is not run and the Console says which one is missing.

### Outputs (`color` / `depth`)

| Key        | Values | Meaning |
| ---------- | ------ | ------- |
| `resource` | resource name or `$backbuffer` | Where to write |
| `load`     | `clear` (default), `load`, `dontcare` | What to do with old contents |
| `store`    | `store` (default), `dontcare` | Keep the result for later passes? |
| `clear`    | colour: `[r, g, b, a]`. depth: `{ depth: 1.0, stencil: 0 }` | Clear value |

### Inputs

| Key        | Meaning |
| ---------- | ------- |
| `resource` | Resource to read |
| `binding`  | Shader binding slot it is bound to |
| `storage`  | Compute only: bind as a writable image. This pass becomes the resource's writer |

## Rules

- **One writer per resource.** Two passes can't both write the same resource.
  To modify an image, read it and write a *new* resource (see the
  example below).
- MSAA depth can't be read by later passes.
- A later pass that adds to `$backbuffer` (`load: load`) and has an extra colour
  output, or is the first one with depth, always draws with 1 sample. After an MSAA
  pass, one with an extra colour output is not hidden behind earlier geometry either;
  don't give it a depth output with `load: load`, there is nothing to load.
- A compute pass's `groups` must cover the output. With `[numthreads(8, 8, 1)]`
  and a 640×360 target that's `[80, 45, 1]`. For `swapchain`-sized targets
  pick groups big enough for the largest window you expect, and make the
  shader return early for out-of-range pixels.

## Shader names in passes

- A **bare name** such as `Bloom.slang` or `Tonemap.slang` refers to a shader
  shipped with the renderer (in its `Renderers/<Name>/Shaders/` folder).
- A **path** such as `Shaders/BloomTint.slang` refers to a file in your
  project's `Assets/`. These hot-reload.

## Example: add your own colour-grading step

`DefaultProject` ships this exact example. Add a resource for the graded
result:

```yaml
    - { name: bloomGraded, format: RGBA16_FLOAT, size: fixed, width: 640, height: 360 }
```

Add a compute pass that reads `bloom` and writes `bloomGraded`:

```yaml
    - name: bloomtint
      type: compute
      shader: Shaders/BloomTint.slang
      inputs:
        - { resource: bloom,       binding: 0 }
        - { resource: bloomGraded, binding: 1, storage: true }
      groups: [80, 45, 1]
```

Point the tonemap pass at the new resource (`- { resource: bloomGraded, binding: 1 }`).
The shader itself is shown in [Writing Shaders](shaders.md#compute-shaders).
