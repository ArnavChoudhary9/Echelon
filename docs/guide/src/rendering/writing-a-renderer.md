# Writing a Renderer

A renderer is a shared library that the engine loads at startup. It gets a
scene, a camera view and a texture, and fills the texture. You write one of two
kinds:

| Kind | You write | You get for free | Example to copy |
| ---- | --------- | ---------------- | --------------- |
| **On the base renderer** | Shaders and a little C++ | Mesh drawing, materials, lights, the [render pipeline](pipeline.md), picking | `Renderers/Toon/` (small), `Renderers/Ray/` (full PBR) |
| **Directly on `RendererAPI`** | Everything that happens to the picture | Nothing: the scene, the GPU device and the output texture are all you have | `Renderers/Compute/` |

Pick the base unless you draw in a completely different way (ray casting,
compute only, ...).

## The folder

A renderer is one folder. Its name is the renderer's name, and four things must
match it: the folder, `RendererProject("…")`, the `Renderer:` key of its
materials and the `Renderer:` line of a project that uses it.

```text
Soft/
├── premake5.lua
├── Soft.cpp                         any number of .hpp/.cpp, sub-folders too
├── Shaders/
│   ├── Soft.slang
│   └── Soft.ehmaterialtype          material types go here, beside the shaders
└── Templates/
    ├── DefaultMaterial.ehmaterial   what New Material starts from
    └── Pipelines/
        └── Basic.ehpipeline         presets for the New Project dialog
```

Put it in the repo's `Renderers/` folder or anywhere else. The examples below
build a renderer called `Soft`, then a direct one called `Fill`.

## On the base renderer

### 1. `premake5.lua`

```lua
RendererProject("Soft")
UseRendererBase()
```

`RendererProject` sets up the whole library: sources, include paths, the link to
the engine and the output folders. `UseRendererBase` links `RendererBase/` and
installs its shaders next to yours.

### 2. The C++ class

`Soft.cpp`:

```cpp
#include "RendererBase/BaseRenderer.hpp"

class Soft : public Echelon::BaseRenderer {
public:
    Soft() : BaseRenderer("SOFT") {}      // the tag of its log lines

    Echelon::RendererInfo GetInfo() const override {
        return { .Name = "Soft", .Version = "1.0", .Author = "You" };
    }
};

ECHELON_EXPORT_RENDERER(Soft)
```

That is a complete renderer. `ECHELON_EXPORT_RENDERER` goes in exactly one
`.cpp` file, at global scope, and exports the functions the engine looks for.
The class needs a default constructor.

### 3. A shader and its material type

`import Base;` gives a shader the base's inputs:

| Name | What it holds |
| ---- | ------------- |
| `VertexInput` | `Position`, `Normal`, `TexCoord` |
| `VertexOutput` | `ClipPos` (required), `WorldNrm`, `TexCoord`, `WorldPos` |
| `g_Frame` | `View`, `Projection`, `ViewProjection`, `CameraPosition`, `TimeParams` (always zero for now) |
| `g_Object` | `Model`, `NormalMatrix`, `ObjectId` |
| `g_Lights` | `Ambient`, `Count.x`, `Lights[16]` (`GpuLight`: `Position.w` = type, `Direction.w` = range, `Color.w` = intensity, `SpotParams`) |
| `ObjectToClip(position)` | Object space to clip space |

`Shaders/Soft.slang`:

```hlsl
import Base;   // vertex layout, g_Frame, g_Object, g_Lights

struct MaterialParams { float4 BaseColor; };
ConstantBuffer<MaterialParams> g_Material;   // filled from the material

[shader("vertex")]
VertexOutput vertexMain(VertexInput v)
{
    VertexOutput o;
    o.ClipPos  = ObjectToClip(v.Position);
    o.WorldNrm = mul((float3x3)g_Object.NormalMatrix, v.Normal);
    o.TexCoord = v.TexCoord;
    o.WorldPos = mul(g_Object.Model, float4(v.Position, 1.0)).xyz;
    return o;
}

[shader("fragment")]
float4 fragmentMain(VertexOutput f) : SV_Target
{
    float3 n     = normalize(f.WorldNrm);
    float3 light = float3(0.2, 0.2, 0.2);
    for (int i = 0; i < g_Lights.Count.x; ++i)
    {
        GpuLight l = g_Lights.Lights[i];
        if (l.Position.w != 0.0) continue;   // directional lights only, to keep this short
        light += l.Color.rgb * (0.5 + 0.5 * dot(n, -l.Direction.xyz)) * 0.5;
    }
    return float4(g_Material.BaseColor.rgb * light, 1.0);
}
```

`Shaders/Soft.ehmaterialtype` (see
[Custom Material Templates](material-templates.md) for every key):

```yaml
MaterialTemplate:
  Shader: shader:Soft.slang
  Params:
    BaseColor: { Type: Float4, Default: [0.8, 0.8, 0.8, 1.0], Ui: Color }
```

`shader:` means "in this renderer's `Shaders/` folder".

### 4. The default material and a preset

`Templates/DefaultMaterial.ehmaterial` (the file name is fixed):

```yaml
Material:
  Renderer: Soft
  Template: Soft.ehmaterialtype
  Params:
    BaseColor: { Type: Float4, Value: [0.8, 0.8, 0.8, 1] }
```

A material without a `Renderer:` key counts as Ray's, and another renderer's
material is drawn pink. Without this file, *New Material* and *New Material
Template* are refused.

For presets, copy `Renderers/Toon/Templates/Pipelines/Basic.ehpipeline` into
your `Templates/Pipelines/`. The leading `#` comment lines become the
description in the New Project dialog. Without any preset, new projects get the
built-in Basic pipeline.

## Changing what the base does

Override only what differs. All four steps are optional:

| Step | When it runs | Use it for |
| ---- | ------------ | ---------- |
| `CreateResources()` | Once, during `Init` | Buffers, textures, pipelines of your own; new shader inputs |
| `ReleaseResources()` | During `Shutdown` | Dropping all of them |
| `RebuildPipelines()` | After an asset was hot-reloaded | Rebuilding your own pipelines |
| `BeforePasses()` | Every frame the pipeline has a `forward` pass, before the passes run | Extra render targets such as shadow maps, per-frame data |

If you override `ReleaseResources`, call `Shutdown()` in your destructor, as
below. The base's destructor can no longer reach your override.

A **shader input** is a buffer or texture your renderer supplies to every
material shader. Add it to `m_Inputs` under the name the shader declares;
materials then never treat it as a parameter. Here `Soft` supplies the sky
colour. The complete `Soft.cpp`:

```cpp
#include "RendererBase/BaseRenderer.hpp"
#include "Echelon/GraphicsAPI/Buffer.hpp"

#include "glm/glm.hpp"

class Soft : public Echelon::BaseRenderer {
public:
    Soft() : BaseRenderer("SOFT") {}      // the tag of its log lines
    ~Soft() override { Shutdown(); }      // needed because ReleaseResources() is overridden

    Echelon::RendererInfo GetInfo() const override {
        return { .Name = "Soft", .Version = "1.0", .Author = "You" };
    }

private:
    void CreateResources() override {
        Echelon::BufferDesc desc;
        desc.Size   = sizeof(glm::vec4);
        desc.Usage  = Echelon::BufferUsage::UniformBuffer;
        desc.Memory = Echelon::MemoryUsage::CPUToGPU;
        m_Sky = m_Device->CreateBuffer(desc);

        const glm::vec4 sky(0.2f, 0.25f, 0.35f, 1.0f);
        m_Sky->SetData(&sky, sizeof(sky));
        m_Inputs.Buffers.insert({ "g_Sky", m_Sky });   // insert: the base's inputs are already there
    }

    void ReleaseResources() override { m_Sky = nullptr; }

    Echelon::Ref<Echelon::Buffer> m_Sky;
};

ECHELON_EXPORT_RENDERER(Soft)
```

In `Soft.slang`, declare the input and use it instead of the fixed grey:

```hlsl
struct Sky { float4 color; };
ConstantBuffer<Sky> g_Sky;                   // filled by the renderer
```

```hlsl
    float3 light = g_Sky.color.rgb;
```

Add inputs in `CreateResources` and keep the same buffer or texture: to change
what it holds, write into it (`SetData`, for example in `BeforePasses`).
Replacing the entry later has no effect until an asset reloads.

Textures go in `m_Inputs.Textures` as `{ name, { texture, sampler } }`. The base
also offers `LoadShaderAsset`, `BuildPipeline`, `BuildFullscreenPipeline`,
`DrawOpaqueWith` and, in `m_SceneLights`, the lights of this frame.
`RayRenderer.cpp` uses them for shadows.

A file in your `Shaders/` with the name of a base shader (`Base.slang`,
`Flat.slang`, `Error.slang`, `EntityID.slang`) replaces the base's.

## Directly on `RendererAPI`

`Echelon/Renderer/RendererAPI.hpp` is the whole contract:

| Function | What it must do |
| -------- | --------------- |
| `Init(device)` | Set up. Return `false` if you can't run |
| `Shutdown()` | Release everything, including every reference to the device and the output. Only called after `Init` returned `true`; `Init` may follow again |
| `Render(scene, view, output)` | Draw the scene into `output` |
| `GetInfo()` | Name, version, author |
| `Pick(x, y)` *(optional)* | The entity at a pixel, `entt::null` for the background, `std::nullopt` if you can't tell |
| `GetStats()` *(optional)* | Draw calls of the last frame |
| `RenderMaterialPreview(material, output)` *(optional)* | Draws the material on a lit sphere that fills `output`, for the Content Browser. Return `false` if you can't; the editor shows an icon |

About `Render`:

- `output` is `RGBA8`, usable as colour attachment, storage image and sampled.
  Its size is the size to draw at. It may be a different texture next frame.
- **Row 0 is the bottom** of the picture, also for `Pick`.
- The scene's meshes and materials are already loaded
  (`MeshComponent::RuntimeMesh`, `MaterialComponent::RuntimeMaterial`).
- World transforms come from `scene->GetWorldTransform(entity)`;
  `TransformComponent` is relative to the parent.

### Example: a compute shader and nothing else

`premake5.lua` is one line, `RendererProject("Fill")`.

`Fill.cpp`:

```cpp
#include "Echelon/Compute/ComputeShader.hpp"
#include "Echelon/GraphicsAPI/Texture.hpp"
#include "Echelon/Renderer/RendererAPI.hpp"
#include "Echelon/Renderer/RendererService.hpp"   // GetFile()

class Fill : public Echelon::RendererAPI {
public:
    bool Init(const Echelon::Ref<Echelon::Device>& device) override {
        m_Shader = Echelon::ComputeShader::Load(device, Echelon::Renderer::Get().GetFile("Shaders/Fill.slang"));
        return m_Shader != nullptr;   // the reason is logged
    }

    void Shutdown() override { m_Shader = nullptr; }

    void Render(const Echelon::Ref<Echelon::Scene>&, const Echelon::RenderView&,
                const Echelon::Ref<Echelon::Texture>& output) override {
        m_Shader->SetStorageTexture("g_Output", output);
        m_Shader->Dispatch((output->GetWidth() + 7) / 8, (output->GetHeight() + 7) / 8);
    }

    Echelon::RendererInfo GetInfo() const override { return { "Fill", "1.0", "You" }; }

private:
    Echelon::Ref<Echelon::ComputeShader> m_Shader;
};

ECHELON_EXPORT_RENDERER(Fill)
```

`Shaders/Fill.slang`:

```hlsl
[[vk::binding(0, 0)]] [[vk::image_format("rgba8")]] RWTexture2D<float4> g_Output;

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
    uint w, h;
    g_Output.GetDimensions(w, h);
    if (id.x >= w || id.y >= h) return;
    g_Output[id.xy] = float4(float2(id.xy) / float2(w, h), 0.5, 1.0);   // row 0 is the bottom
}
```

A renderer finds its own installed files with
`Renderer::Get().GetFile("Shaders/...")`, as above.

`Fill` ships no default material, so *New Material* is refused, and a scene that
names `DefaultMaterial` logs an error. That is fine for a renderer that ignores
materials.

## Using `ComputeShader`

`Echelon::ComputeShader` runs a `.slang` compute shader, inside a renderer of
either kind or in an application without one:

- `Load(device, path)` compiles a file with exactly one
  `[shader("compute")]` entry point. It returns null on failure.
- `SetBuffer`, `SetTexture` and `SetStorageTexture` bind by the name used in the
  shader, and return `false` if the name or kind doesn't fit (`GetError()`).
- `Dispatch(x, y, z)` takes a number of thread groups. It does nothing, and
  returns `false`, while any declared resource is unbound. Each failure is
  logged once, however often it repeats.
- `Create(device, asset, name)` does the same for a `ShaderAsset` you already
  have, and `NameAt(binding)` gives the name declared at a binding number. The
  base renderer runs its compute passes this way.
- Read results back with `Buffer::GetData`.

The shader may declare top-level `ConstantBuffer`s, structured or byte-address
buffers, combined textures (`Sampler2D`, ...) and `RWTexture`s, each on its own
binding number. Loose `uniform`s, `ParameterBlock`, arrays and separate
samplers are refused. Always give storage images a
`[[vk::image_format("...")]]`. `Renderers/Compute/` shows constant and storage
buffers with readback for picking.

## Build it

List the renderers to build. The first is the default for projects that name
none:

```bash
Vendor/premake5 gmake --renderers=Ray,Soft            # Renderers/Soft
Vendor/premake5 gmake --renderers=Ray,../MyStuff/Soft # a folder outside the repo
make config=debug
```

- A new folder is **not** built until it is in the list. Pass `--renderers`
  every time you run premake, or it falls back to `Ray,Toon,Compute`.
- Run premake again after adding any file. `.cpp`, shaders and templates are
  all found when premake runs.
- Each renderer is installed into `Renderers/<Name>/` next to the application:
  the library, `Shaders/*.slang`, `Shaders/*.ehmaterialtype`,
  `Templates/*.ehmaterial` and `Templates/Pipelines/*.ehpipeline`. Nothing else
  is copied, and no sub-folders.
- After editing a renderer's code or shaders, `make` updates the installed
  copy. Restart the editor to load new code.
- A renderer outside the repo gets its `Makefile` in its own folder; the output
  still goes to the repo's `bin/`.

A folder of that installed shape dropped into `Renderers/` counts as installed.
The library must be built with the same compiler and engine version.

## Use it in a project

Any of these:

- **File → New Project…**, field **Renderer**;
- **File → Renderer** in an open project (restarts the editor);
- the `Renderer: Soft` line in the [`.ehproj`](../editor/projects.md#the-ehproj-file).

One renderer runs at a time, chosen at startup. Materials belong to a renderer
and are not converted: after switching, the old renderer's materials are drawn
pink and left untouched.

If it can't be loaded or `Init` fails, the editor runs without a picture and
the Viewport says why.

## Known limits

- Fullscreen and compute pipeline passes don't get `g_Frame`, `g_Lights` or your
  shader inputs. A compute pass whose shader declares them is not run.
- `BeforePasses` can't see the camera or the output size.
- `g_Frame.TimeParams` is always zero.
- The base draws the scene only when the pipeline has a pass named `forward`.
- Editing only an imported module (such as `Base.slang`) does not reload the
  shaders that import it.
- A renderer folder outside the repo whose path contains a space fails to
  compile.
- A renderer dropped from `--renderers` stays installed: delete its folder.
- After changing which renderer is first in the list, clean the application
  (`make -C EchelonEditor config=debug clean`).
