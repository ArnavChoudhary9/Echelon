# Components Reference

## Transform

| Field    | Meaning |
| -------- | ------- |
| Position | Location relative to the parent (or the world, for root entities) |
| Rotation | Euler angles in **degrees**: X = pitch, Y = yaw, Z = roll |
| Scale    | Size multiplier per axis |

Cameras and lights look down their local **−Z** axis
(in the viewport, [their icons and shapes](navigation.md#lights-and-cameras) show where). Rotate X negative to
point them downward.

## Mesh

| Field  | Meaning |
| ------ | ------- |
| Mesh   | A built-in mesh name (`Cube`, `Plane`, `Sphere`) or a path to a `.obj` file under `Assets/` |

The label under the field shows **resolved** when the mesh loaded, or
**unresolved** if the name or path is wrong. Check the log for details.

## Material

| Field       | Meaning |
| ----------- | ------- |
| Material    | Path to a `.ehmaterial` under `Assets/` |
| Transparent | Draw with alpha blending (sorted back-to-front) |
| Parameters  | The material's values. The list comes from its template |
| Textures    | Texture slots. Type a path or drag an image here |

Editing parameters changes the **material asset**, so every object that uses
that material changes too. **Ctrl+S** or **Save Material** writes the change to
the `.ehmaterial` file. Choosing an `u_Emissive` texture turns `UseEmissiveMap`
on, with a white `Emissive` colour if it was black. A parameter the material overrides shows a small red **x** that resets it to the template default.

Without a Material component (or with an empty one), a mesh is drawn in solid
**pink**, the "missing material" colour. Add a Material for real lighting.

## Camera

| Field              | Meaning |
| ------------------ | ------- |
| Primary            | The camera used in Play Mode. Have exactly one per scene |
| Projection         | Perspective or Orthographic |
| FOV                | Vertical field of view in degrees (perspective) |
| Near / Far         | Clip distances |
| Size               | Visible height in world units (orthographic) |
| Fixed Aspect Ratio | Don't stretch when the viewport resizes (orthographic) |

## Light

| Field         | Applies to   | Meaning |
| ------------- | ------------ | ------- |
| Type          | all          | Directional (sun), Point (bulb), Spot (cone) |
| Color         | all          | Light colour |
| Intensity     | all          | Brightness. Directional lights use ~1–5; point and spot lights need more (~20–60) because they fall off with distance |
| Range         | point, spot  | Distance at which the light fades to zero |
| Inner Angle   | spot         | Half-angle (degrees) of the fully lit centre |
| Outer Angle   | spot         | Half-angle (degrees) where the light reaches zero |
| Casts Shadows | all          | Whether this light may cast a shadow (see below) |
| Shadow Bias   | all          | Raise it if you see shadow "acne" stripes; lower it if shadows detach from objects. Point lights typically need ~0.05 |
| Enabled       | all          | Turn the light off without removing it |

**Limits:** up to **16 lights** per scene. With the Ray renderer, shadows are rendered for at most
**one light of each type**: the first directional, the first spot and the first
point light that have *Casts Shadows* ticked. Directional lights ignore
position; point lights ignore rotation.

## Scripts

AngelScript files (`.as`) that run in [Play Mode](play-mode.md). Add one with **Add Component →
Script** and **Add Script**, or drag a `.as` from the Content Browser onto the Inspector. An entity
can have several, and the script's public variables show as fields. See
[Writing Scripts](../scripting/writing-scripts.md).

Selecting an entity compiles and constructs its scripts, to read the defaults. **Only open projects
you trust.**
