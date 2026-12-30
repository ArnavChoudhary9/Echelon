# Scenes, Entities and Hierarchy

A **scene** is a list of **entities**. An entity is just an ID with a name.
What it *is* comes from the **components** attached to it: a Mesh component
makes it visible, a Light component makes it emit light, and so on.

## Every entity has

| Component       | Purpose |
| --------------- | ------- |
| ID              | A permanent UUID, used for parenting and saving |
| Tag             | The display name |
| Transform       | Position, rotation, scale |
| Relationship    | Parent and children |

You can add Camera, Light, Mesh and Material components on top. See the
[Components Reference](components.md).

## Parenting

Drag an entity onto another in the **Hierarchy** to make it a child. Children
move, rotate and scale with their parent.

- A child's **Transform is local**, meaning relative to its parent. A child at
  position `0, 1, 0` sits one unit above its parent, wherever the parent is.
- When you re-parent in the Hierarchy, Echelon keeps the object where it is on
  screen by recalculating its local transform.
- Deleting a parent also deletes its children.
- Use **Unparent** (right-click), or drag the entity onto empty Hierarchy
  space, to move it back to the root.

> A parent with **non-uniform scale** (e.g. `2, 1, 1`) and a **rotated child**
> can't be represented exactly by position/rotation/scale. Re-parenting into
> such a setup may slightly change the child's shape.

## Saving and opening scenes

- **Ctrl+S** or **File → Save Scene** writes the current scene to its file
  under `Scenes/`.
- To open another scene, drag its `.ehscene` file from the Content Browser into
  the viewport. You can't do this during Play Mode.
- If the scene file is a link to a file outside the project, the first save in a
  run shows the real path and asks you to confirm.
- Leaving the editor, switching project or opening another scene asks whether to
  save first. Nothing is saved automatically.

## The scene file

Scenes are YAML. Saving rewrites the file, but it is meant to be readable and
safe to edit by hand while the editor is closed:

```yaml
Scene: Default Scene
Entities:
  - IDComponent:
      ID: 11111111-1111-4111-8111-111111111111
    TagComponent:
      Tag: Ground
    TransformComponent:
      Position: [0, 0, 0]
      Rotation: [0, 0, 0]      # Euler angles in degrees (pitch, yaw, roll)
      Scale: [30, 1, 30]
    RelationshipComponent:
      Parent: ~                # ~ = no parent, otherwise the parent's ID
      Children: []
    MeshComponent:
      MeshSource: Plane
    MaterialComponent:
      MaterialSource: Materials/Ground.ehmaterial
```

If you write entities by hand, give each a **unique** ID. Any UUID string
works except all zeros. An entity with a duplicate or invalid ID gets a new one
when the scene loads.

`Parent` decides the hierarchy; `Children` only sets the order. Links that don't
match, form a loop or go deeper than 1024 levels are repaired on load.
