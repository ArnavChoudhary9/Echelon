# A Tour of the Editor

![Editor overview](../images/editor-overview.png)

The editor is a set of dockable panels. Drag a panel's tab to re-dock it.
Reopen a closed panel from the **View** menu.

## Menu bar

| Menu | Item | What it does |
| ---- | ---- | ------------ |
| File | Save Scene (`Ctrl+S`) | Writes the current scene to its `.ehscene` file |
| File | Exit | Asks whether to save, then quits |
| View | Hierarchy / Inspector / Stats / Content Browser / Console / Input / Toolbar | Show or hide a panel |
| View | Theme | Change the editor's look (Graphite at first; Classic is the original one). It applies at once and is remembered in `~/.config/Echelon/editor.yaml` |

Closing the window with the title-bar **X** shows the same *Save & Exit /
Exit without Saving / Cancel* dialog. Echelon **never saves silently**, so press
`Ctrl+S` when you want your changes kept.

## Toolbar

The row of buttons above the viewport controls [Play Mode](../editor/play-mode.md):
**Play**, **Pause**, **Stop**, **Restart** and **Step** (advance one frame while
paused).

## Viewport

The viewport shows the scene through the **editor camera**.

- **Left-click** an object to select it.
- Hold **Left Alt** (or toggle free-camera with `F1`) to fly the camera.
  See [Moving Around and Shortcuts](../editor/navigation.md).
- **Drag a mesh** from the Content Browser into the viewport to add it to the
  scene.
- **Drag a `.ehscene`** into the viewport to open that scene.

## Hierarchy

The **Hierarchy** lists every entity in the scene as a tree.

- Click an entity to select it.
- Drag one entity onto another to make it a **child**. Drag it to empty space
  to move it back to the root.
- Right-click empty space and choose **Create Empty Entity**.
- Right-click an entity for **Create Empty Child**, **Unparent**,
  **Create Empty Entity** and **Delete**.

## Inspector

The **Inspector** shows the selected entity's components and lets you edit them.

- Edit the entity's name in the text field at the top.
- **Add Component** adds a Camera, Light, Mesh or Material.
- The **...** button on a component header opens **Remove Component**.
- Asset fields (mesh, material, textures) accept drag-and-drop from the
  Content Browser. The arrow button next to a field lists every matching asset.

See [Components Reference](../editor/components.md) for every field.

## Stats

The **Stats** panel shows frame rate and frame time, draw calls, the current
mode (Edit / Play / Paused), viewport size, and the editor camera position. It
also has the **Free Camera (no Alt)** checkbox.

## Content Browser

The **Content Browser** is a file browser rooted at your project folder.

- Double-click a folder to open it. Use **◀ ▶ ^** to go back, forward and up,
  or click a breadcrumb.
- Images show a thumbnail, and materials a lit sphere drawn by the project's
  renderer from the **saved** file. Hover any file for its full name and type.
- **+ New → Script** writes a new [script](../editor/components.md#scripts) under `Assets/Scripts/`.
- Double-click a script to open it in your system's text editor.
- **+ New → Material** creates a copy of the renderer's default material in the current folder.
- **+ New → Material Template** creates a copy of the default material's
  template that you can customise.
- Drag files out of the browser:

| Drag this…          | …onto this                        | Result |
| ------------------- | --------------------------------- | ------ |
| `.obj` mesh         | Viewport                          | New entity with that mesh |
| `.obj` mesh         | Inspector → Mesh field            | Swap the mesh |
| `.ehmaterial`       | Inspector → Material field        | Swap the material |
| image (`.png`, …)   | Inspector → material texture slot | Assign the texture |
| `.ehscene`          | Viewport                          | Open that scene |
| `.as` script        | Inspector                         | Add the script to the entity |
| entity (Hierarchy)  | Inspector → script field          | Set an `Entity` reference |
| `.obj`, `.ehmaterial` | Inspector → script field        | Set a `Mesh` or `Material` reference |

## Console

The **Console**, a tab beside the Content Browser, shows log messages from the
engine, the renderer and the editor, and runs typed commands. Its title counts
warnings and errors you haven't seen yet. See [Console](../editor/console.md).
