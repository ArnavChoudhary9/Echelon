# Meshes

## Built-in meshes

`Cube`, `Plane` and `Sphere` are always available. Type the name into a Mesh
component's field.

| Name     | Shape |
| -------- | ----- |
| `Cube`   | 1×1×1 cube centred on the origin |
| `Plane`  | 1×1 flat square on the XZ plane, facing +Y. Scale it to make floors |
| `Sphere` | UV sphere with 32 segments |

## Importing a model

Echelon imports **Wavefront OBJ** (`.obj`).

1. Copy the file into your project, for example `Assets/Meshes/Chair.obj`.
2. In the Content Browser, open `Assets/Meshes/` and **drag `Chair.obj` into
   the viewport**.

A new entity named `Chair` appears with a Mesh component. If a material named
`Chair.ehmaterial` sits **in the same folder as the mesh**, it is assigned
automatically. Otherwise it gets the built-in `DefaultMaterial`, which you can
replace with your own.

To change the mesh of an existing entity, drag the `.obj` onto its Mesh field
in the Inspector, or type the path.

## Exporting OBJ files for Echelon

- **Include normals** for the most exact shading. Missing ones are computed on
  import: smooth within the file's smoothing groups (`s 1`), flat everywhere
  else.
- **Include UVs** if you want to texture the model.
- Quads and polygons are fine; they are triangulated on import.
- **Use counter-clockwise winding for front faces** (the default in Blender and
  most tools). Back faces are culled, so a mesh with inverted winding looks
  inside-out or invisible.
- Each `.obj` becomes **one mesh**. Multiple objects in a file are merged.
- **`.mtl` material files are ignored.** Make an `.ehmaterial` and assign it
  instead (see [Materials](materials.md)).

## Units and orientation

One unit is one metre by convention. **+Y is up**, and cameras look down **−Z**.
