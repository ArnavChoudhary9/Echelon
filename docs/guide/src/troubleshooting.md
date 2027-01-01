# Troubleshooting

Always check the [Console](editor/console.md) first, or
`~/.local/state/Echelon/ECHELON-EchelonEditor.log` if the editor doesn't open.

### The editor exits with "OpenGL 4.6 is needed"

The driver offers an older version, which the message names. Update the graphics
driver, or start the editor on a GPU that supports OpenGL 4.6.

### The viewport is tiny or missing

The default layout needs a window of about 1920×1080 or larger, the size the
editor opens at. On a smaller screen, maximize the editor window, drag
the panel splitters, or delete `~/.config/Echelon/imgui.ini` to reset the
layout.

### The viewport says "No renderer loaded"

If it says the renderer is not installed, the project asks for one you don't have:
pick another under **File → Renderer**.

The renderer library in `Renderers/<Name>/` may be missing or out of date, for
example after an interrupted build. The text below the message says why; so do the
[Console](editor/console.md) and its `renderer` command. You can still edit and save
your project. To get the picture back, run `make` again, or copy
`bin/<config>/<Name>/lib<Name>.so` into `bin/<config>/EchelonEditor/Renderers/<Name>/` by hand, then
restart the editor. Do the same if the editor crashes with a bus error right at startup: a library
that was only half copied can't be refused, loading it already crashes.

### Everything is black on an NVIDIA GPU, but works on AMD/Intel

Usually a custom shader:

- Fullscreen shaders must take `float3 Position : POSITION` as input (see
  [Writing Shaders](rendering/shaders.md#fullscreen-shaders)).
- Compute shaders must declare an explicit format on storage images
  (`[[vk::image_format("rgba16f")]]`).

### Browse… or Open Project… shows an error instead of a file picker

The system file picker couldn't start. For **Open Project…** the error is in
the [Console](editor/console.md), which comes to the front; for **Browse…** it's
the red line in the New Project dialog. On Linux the picker comes from
*xdg-desktop-portal*; minimal window managers may not run one (install
`xdg-desktop-portal-gtk` or `-kde`). Meanwhile, type the path into the
Location field, or open a project from a terminal with
`./EchelonEditor /path/to/project`.

### An object is magenta / pink

Either it has **no material** (no Material component, or an empty one), its
material was made for another renderer, or its material's shader failed to compile or couldn't be found. The log names
the shader and the Slang error. Fix and save; it hot-reloads.

### An object is invisible or inside-out

- The mesh's faces may be wound clockwise. Back faces are culled, so re-export
  with counter-clockwise front faces, or use a template with `Cull: None`.
- The Mesh field may say **unresolved**: check the path, which is relative to
  `Assets/`.

### My changes were lost

Echelon only saves the scene and changed materials when you press **Ctrl+S** or
choose a **Save** button in a prompt.
**Ctrl+S** does nothing while you're typing in the Console; click outside its
text field first.
Changes made during Play Mode are always discarded on Stop. If the process is
killed (`kill -9`, closing the terminal, a segmentation fault), nothing is saved.

If the editor stops on an internal error, it keeps a copy of the unsaved work in
`~/.local/state/Echelon/Recovery/` and offers to **Restore** or **Discard** it
the next time you open that project. Restoring changes no file until you save.

### Material edits don't stick

**Ctrl+S** or **Save Material** writes them to the `.ehmaterial` file. The
built-in `DefaultMaterial` is read-only: create your own with **+ New**.

### A texture looks washed out, or a normal map lights wrongly

Colour vs. data is decided by file name. See
[Textures](assets/textures.md#colour-vs-data-textures).

### Slang download fails during the build

`scripts/setup.py` needs network access the first time. If you're offline,
download the Slang release archive elsewhere and run
`python3 scripts/setup.py --archive /path/to/slang-archive`.
