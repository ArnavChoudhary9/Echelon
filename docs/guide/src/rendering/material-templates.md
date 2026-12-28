# Custom Material Templates

A **material template** (`.ehmaterialtype`) connects a shader to the material
system. It names the shader, sets render state, and declares the parameters and
texture slots (with defaults) that materials built on it can set.

The quickest start: in the Content Browser click **+ New → Material Template**.
This creates a copy of the renderer's default template (PBR with Ray) that you can edit.

## Format

```yaml
MaterialTemplate:
  Shader: Shaders/Toon.slang      # path under Assets/, or shader:PBR.slang for the renderer's own
  Cull: Back
  Winding: CCW
  DepthTest: true
  DepthWrite: true
  Topology: TriangleList
  Params:
    BaseColor: { Type: Float4, Default: [0.8, 0.8, 0.8, 1.0], Ui: Color }
    Bands:     { Type: Float,  Default: [3.0] }
  Textures:
    u_Albedo: ""                  # slot name → default image ("" = white)
```

| Key          | Values | Default |
| ------------ | ------ | ------- |
| `Shader`     | project path, or `shader:<Name>.slang` for a renderer built-in | (required) |
| `Cull`       | `None`, `Front`, `Back`, `FrontAndBack` | `Back` |
| `Winding`    | `CCW`, `CW` (front-face winding) | `CCW` |
| `DepthTest`  | `true` / `false` | `true` |
| `DepthWrite` | `true` / `false` | `true` |
| `Topology`   | `TriangleList`, `TriangleStrip`, `LineList`, `LineStrip`, `PointList` | `TriangleList` |
| `Params`     | name → `{ Type, Default, Ui }` | |
| `Textures`   | slot name → default image path | |

`Ui: Color` shows a colour picker in the Inspector. Otherwise (`Auto`) the
editor shows plain number fields.

Parameter and texture names **must match** the names in the shader (the
fields of its material `ConstantBuffer` and its `Sampler2D` variables).

## Using the template

Point a material at it:

```yaml
Material:
  Template: Materials/Toon.ehmaterialtype
  Params:
    BaseColor: { Type: Float4, Value: [0.2, 0.6, 1.0, 1.0] }
    Bands:     { Type: Float,  Value: [4.0] }
```

Changes to the template or the shader hot-reload into every material that
uses them.

Under a renderer other than Ray, a material also needs a `Renderer: <name>`
line, or it is drawn pink.

## Tips

- Double-sided geometry (leaves, cloth): `Cull: None`.
- Transparent materials: set `Transparent: true` on the **material** and
  output alpha from the shader. Transparent objects are alpha-blended, don't
  write depth, and are drawn back-to-front after opaque ones.
- Give every parameter a `Default`. Parameters with no value anywhere are zero.
