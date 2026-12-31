# Components Reference

## Transform

| Field    | Meaning |
| -------- | ------- |
| Position | Location relative to the parent (or the world, for root entities) |
| Rotation | Euler angles in **degrees**: X = pitch, Y = yaw, Z = roll |
| Scale    | Size multiplier per axis |

Cameras and lights look down their local **−Z** axis. Rotate X negative to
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

AngelScript files (`.as`) with a class that runs in [Play Mode](play-mode.md).
Add one with **Add Component → Script** and **Add Script**, or drag a `.as` from
the Content Browser onto the Inspector. An entity can have several.

The class's public variables of type `bool`, `int`, `uint`, `float`, `double`,
`string`, `vec2`, `vec3`, `vec4`, `Entity`, `Mesh` and `Material` show as fields.
Drag an entity from the Hierarchy onto an `Entity` field; drag or pick a mesh or
material for the others. Only values you change are saved in the scene (their
names are highlighted); **x** goes back to the script's default.

A script that does not compile, or is missing, shows why in place of its fields,
and keeps its saved values. Fields are read-only during Play.

### Editing a script while it runs

Save the file during [Play Mode](play-mode.md) and the running scripts switch to
the new code:

- Public variables of the types above keep their current values, and timers go on.
  A variable you retype starts at its new default.
- Private variables, global variables and public variables of other types start
  over. Constructors run again; `OnStart` and `OnDestroy` don't.
- So what `OnStart` puts in a private variable is gone afterwards: make it public,
  or look it up again when it is invalid. An `OnStart` that failed is not rerun.
- If the new code does not compile (or a constructor fails), the Console shows the
  file and line and the old code keeps running.
- A script that never compiled starts, with `OnStart`, once you fix it.

To show the defaults, the editor compiles the script and constructs its class
when you select the entity, so global initialisers and the constructor run
outside Play too. They can't reach your scene there: `entity` is a blank
stand-in. Only open projects you trust.

On Linux, double-clicking a script opens it with the application set for plain
text files (needs `xdg-mime` and `gtk-launch`).
