# Writing Shaders

Echelon shaders are written in **[Slang](https://shader-slang.org/)**, an
HLSL-like language. Put your shaders anywhere under `Assets/`
(`Assets/Shaders/` by convention). They compile when first used and
recompile whenever you save.

There are three kinds:

| Kind | Used by | Entry points |
| ---- | ------- | ------------ |
| **Material shader** | a material template, drawing meshes | `[shader("vertex")]` + `[shader("fragment")]` |
| **Fullscreen shader** | a `fullscreen` pipeline pass | `[shader("vertex")]` + `[shader("fragment")]` |
| **Compute shader** | a `compute` pipeline pass | `[shader("compute")]` |

Compile errors appear in `ECHELON-EchelonEditor.log`, and the object or pass falls back to
the magenta error shader (or the last good version on hot reload). A shader that
failed is compiled again once you save it, or a file it imports.

`#include` and `import` reach files inside your project folder and the renderers'
`Shaders/` folders. Anything else is refused, also through `..`, an absolute path
or a link.

Entry-point `uniform` parameters and push constants are not supported in any
shader; use a top-level `ConstantBuffer<>`.

## Material shaders

A material shader draws a mesh, and belongs to one renderer. This page is
about **Ray**, the default: start the shader with `import Ray;`, which gives you
its built-in inputs. Another renderer on the base renderer has only the first
five rows, through `import Base;` (see
[Writing a Renderer](writing-a-renderer.md)).

| Name | What it holds |
| ---- | ------------- |
| `VertexInput` | `Position`, `Normal`, `TexCoord` (the only vertex attributes; there are no tangents) |
| `VertexOutput` | `ClipPos` (required), `WorldNrm`, `TexCoord`, `WorldPos` |
| `g_Frame` | `View`, `Projection`, `ViewProjection`, `CameraPosition`, `TimeParams` (always zero for now) |
| `g_Object` | `Model`, `NormalMatrix`, `ObjectId` |
| `g_Lights` | `Ambient`, `Count.x`, and `Lights[16]` (`Position.w` = type, `Color.w` = intensity) |
| `g_Shadows`, `g_ShadowDir`, `g_ShadowSpot`, `g_ShadowPoint` | Shadow maps + helpers `PcfShadow2D`, `PcfShadowCube` |
| `g_IrradianceMap`, `g_PrefilterMap`, `g_BrdfLUT`, `g_Ibl` | Image-based lighting |

The full definitions are in `Renderers/Ray/Shaders/Ray.slang` and `Base.slang` next to
the editor executable, and `PBR.slang` beside it is a complete real-world example.

### Your own parameters and textures

Everything that is *not* one of the built-ins above belongs to your material:

- **One `ConstantBuffer`** of your own holds the material parameters. Its
  field names are the parameter names in `.ehmaterial` / `.ehmaterialtype`
  files.
- **Each `Sampler2D`** is a texture slot. Its variable name is the slot name.

The engine finds both by reflection. You don't register anything.

### Example: a simple toon shader

`Assets/Shaders/Toon.slang`:

```hlsl
import Ray;

struct ToonParams
{
    float4 BaseColor;
    float  Bands;          // number of light steps
};
ConstantBuffer<ToonParams> g_Material;

Sampler2D u_Albedo;

[shader("vertex")]
VertexOutput vertexMain(VertexInput vin)
{
    VertexOutput o;
    float4 world = mul(g_Object.Model, float4(vin.Position, 1.0));
    o.WorldPos = world.xyz;
    o.ClipPos  = mul(g_Frame.Projection, mul(g_Frame.View, world));
    o.WorldNrm = mul((float3x3)g_Object.NormalMatrix, vin.Normal);
    o.TexCoord = vin.TexCoord;
    return o;
}

[shader("fragment")]
float4 fragmentMain(VertexOutput fin) : SV_Target
{
    float3 n = normalize(fin.WorldNrm);
    float  light = 0.0;
    for (int i = 0; i < g_Lights.Count.x; ++i)
    {
        GpuLight l = g_Lights.Lights[i];
        // Directional lights (type 0) shine along Direction.xyz.
        float3 L = (l.Position.w == 0.0) ? -l.Direction.xyz
                                         : normalize(l.Position.xyz - fin.WorldPos);
        light += saturate(dot(n, L)) * l.Color.w;
    }
    float stepped = floor(saturate(light) * g_Material.Bands) / g_Material.Bands;
    float3 albedo = g_Material.BaseColor.rgb * u_Albedo.Sample(fin.TexCoord).rgb;
    return float4(albedo * (0.15 + stepped), 1.0);
}
```

To use it, write a template for it. See
[Custom Material Templates](material-templates.md).

### Rules of thumb

- Output **linear** colour. The HDR pipeline tone maps and gamma-encodes at the
  end. Under **Basic** nothing does: `PBR.slang` encodes itself there, your own
  shader has to as well.
- Use `g_Object.NormalMatrix` for normals, not `Model`, so scaled objects light
  correctly.
- Opaque materials should output alpha 1: the editor viewport blends with
  whatever alpha is written. `g_Object.ObjectId.y` is 1 for `Transparent` draws.
- Unused texture slots are bound to a white 1×1 texture, so sampling an empty
  slot is safe but gives white. Gate optional maps with a parameter, as
  `PBR.slang` does with its `Use…Map` flags.

## Fullscreen shaders

A fullscreen pass draws one big triangle. **Take the position as a vertex
attribute** (`float3 Position : POSITION`). Don't rely on `SV_VertexID`
alone, because some drivers draw nothing without vertex attributes.

```hlsl
[[vk::binding(0, 0)]] Sampler2D u_Scene;   // pass input with binding: 0

struct FsOut { float4 Pos : SV_Position; float2 UV : TEXCOORD0; };

[shader("vertex")]
FsOut vertexMain(float3 Position : POSITION)
{
    FsOut o;
    o.Pos = float4(Position.xy, 0.0, 1.0);
    o.UV  = Position.xy * 0.5 + 0.5;
    return o;
}

[shader("fragment")]
float4 fragmentMain(FsOut fin) : SV_Target
{
    float3 c = u_Scene.Sample(fin.UV).rgb;
    float  g = dot(c, float3(0.2126, 0.7152, 0.0722));
    return float4(g, g, g, 1.0);            // greyscale
}
```

Each pipeline input's `binding:` must match the shader's binding for that
texture. Writing `[[vk::binding(N, 0)]]` makes this explicit.

## Compute shaders

Compute passes read sampled inputs and write **storage images**. This is the
`BloomTint` example from `DefaultProject`:

```hlsl
[[vk::binding(0, 0)]] Sampler2D u_Bloom;
[[vk::binding(1, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> u_Graded;

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 tid : SV_DispatchThreadID)
{
    uint w, h;
    u_Graded.GetDimensions(w, h);
    if (tid.x >= w || tid.y >= h) return;          // guard the edges

    float2 uv = (float2(tid.xy) + 0.5) / float2(w, h);
    float3 c  = u_Bloom.SampleLevel(uv, 0.0).rgb;
    u_Graded[tid.xy] = float4(c * float3(1.06, 1.0, 0.9), 1.0);
}
```

**Always give storage images an explicit format** with
`[[vk::image_format("...")]]` matching the resource's format (`rgba16f` for
`RGBA16_FLOAT`, `rgba8` for `RGBA8_UNORM`, …). Without it, writes silently do
nothing on some GPUs (notably NVIDIA).

A compute pass runs only if **every resource its shader declares** is one of the
pass's inputs, bound at the same number and as the same kind (`storage: true` for
an `RWTexture`). Otherwise the pass is skipped, and the Console names what is
missing, once. Passes can't supply constant or storage buffers, so a pass shader
can't declare any, nor import `Ray` or `Base`, which declare theirs.
