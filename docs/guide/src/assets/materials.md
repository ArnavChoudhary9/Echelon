# Materials

A **material** (`.ehmaterial`) sets how a surface looks: colour, metalness,
roughness, textures. Every material is built on a **template**
(`.ehmaterialtype`), which picks the shader and lists which parameters exist.
Materials and templates belong to a renderer. The default renderer, Ray, ships
`PBR.ehmaterialtype`, a standard metallic/roughness PBR model.

## Creating a material

In the Content Browser, go to the folder you want and click **+ New →
Material**. Then assign it to an object by dragging it onto the object's
Material field. Edit values in the Inspector; **Ctrl+S** saves them with the
scene, and **Save Material** saves just this one. Changes made during Play are
undone on Stop. If another program changed the file meanwhile, that version is
kept as a `.bak` file.

A new material is a copy of the renderer's default material.

Or write the file yourself:

```yaml
Material:
  Template: PBR.ehmaterialtype
  Params:
    BaseColor: { Type: Float4, Value: [1.0, 0.76, 0.34, 1.0] }
    Metallic:  { Type: Float,  Value: [1.0] }
    Roughness: { Type: Float,  Value: [0.28] }
    Occlusion: { Type: Float,  Value: [1.0] }
  Textures:
    u_Albedo: Images/Wood.png        # path relative to Assets/
```

| Key           | Meaning |
| ------------- | ------- |
| `Renderer`    | The renderer the material was made for. New materials get it; without it the material is Ray's |
| `Template`    | The template this material uses |
| `Transparent` | Optional, `true` for alpha-blended rendering (default `false`) |
| `AutoEmissive` | Written by the editor when it turned `Emissive` white for an emissive map, so clearing the map turns it off again |
| `Params`      | Parameter values. Each has a `Type` and a `Value` list |
| `Textures`    | Shader texture slot name → image path |

Parameters you leave out use the template's default.

When the editor saves a material it rewrites the file: your YAML comments are dropped.

## PBR parameters (Ray)

| Parameter          | Type   | Range  | Effect |
| ------------------ | ------ | ------ | ------ |
| `BaseColor`        | Float4 | 0–1    | Surface colour (RGB) and alpha (A) |
| `Emissive`         | Float4 | 0+     | Light the surface emits. Values above 1 glow and trigger bloom |
| `Metallic`         | Float  | 0–1    | 0 = plastic/wood/stone, 1 = metal |
| `Roughness`        | Float  | 0–1    | 0 = mirror-smooth, 1 = fully matte |
| `Occlusion`        | Float  | 0–1    | Ambient-light multiplier (1 = none) |
| `NormalScale`      | Float  | 0+     | Strength of the normal map |
| `Use…Map`          | Float  | 0 or 1 | Enable the matching texture slot (see [Textures](textures.md)) |

### Recipes

| Look            | BaseColor              | Metallic | Roughness |
| --------------- | ---------------------- | -------- | --------- |
| Gold            | `1.0, 0.76, 0.34, 1`   | 1        | 0.3 |
| Brushed steel   | `0.6, 0.6, 0.62, 1`    | 1        | 0.45 |
| Glossy plastic  | any colour             | 0        | 0.2 |
| Rubber / chalk  | any colour             | 0        | 0.9 |
| Glowing panel   | dark, plus `Emissive: [4, 2, 0.5, 1]` | 0 | 0.5 |

## Sharing

A material is shared by every object that uses it: change it once and they all
change. For per-object variation, make separate material files.

## Parameter types

`Float`, `Float2`, `Float3`, `Float4`, `Int`, `Mat4`. The `Value` list always has
as many numbers as the type has components.

## Troubleshooting materials

- **Object is black.** Shader values that neither the material nor its
  template provides are zero, and a zero `BaseColor` or `Occlusion` renders
  black. Ray's PBR template has sensible defaults. If you write your own
  template, give every parameter a `Default`.
- **Material shows "unresolved".** The path is wrong or the file failed to parse.
  Check `ECHELON-EchelonEditor.log`.
- **Bright magenta/pink.** The object has no material, the material belongs to
  another renderer (the Inspector names it), or its shader failed to compile. The
  log has the Slang error.
