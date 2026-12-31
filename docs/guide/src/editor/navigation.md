# Moving Around and Shortcuts

## Flying the editor camera

The editor camera only moves while **camera mode** is active:

- **Hold Left Alt**, or
- press **`F1`** to toggle **free
  camera**, which keeps camera mode on without holding Alt. The *Free Camera*
  checkbox in the Stats panel does the same thing.

While camera mode is active:

| Input                    | Action |
| ------------------------ | ------ |
| Left mouse drag          | Look around |
| Middle mouse drag        | Pan |
| Mouse wheel              | Move forward / back (with the mouse over the viewport) |
| `W` `A` `S` `D`          | Fly forward / left / back / right |
| `E` / `Q`                | Fly up / down |
| Hold `Shift`             | Move 4× faster |

The fly keys do nothing while you're typing in a text field, even with free
camera on.

When camera mode is **off**, a left click in the viewport **selects** the
object under the cursor. (While a game is paused there is no editor camera to
drive, so clicking selects even with free camera left on.)

## Moving, rotating and scaling

The selected entity has handles at its own origin. Pick which with a key or the
buttons in the viewport's top-left corner, then drag a handle:

| Key | Button | Handle |
| --- | ------ | ------ |
| `G` | Move   | arrows (one axis) and squares (two) |
| `R` | Rotate | rings |
| `S` | Scale  | knobs; always along the entity's own axes |

The keys work with the mouse over the viewport or the viewport focused, and not
while you drive the camera, type, have a menu or dialog open, or hold `Ctrl`.

- **World / Local** switches between the world's axes and the entity's own.
- **Snapping:** hold `Ctrl` while dragging, or switch **Snap** on. **...** sets
  the steps (at first 0.5 units, 15° and 0.1 of the size the drag started with).
  World/Local, Snap and the steps are remembered.
- **Cancel:** `Esc` or a right click during a drag puts the entity back. There
  is no undo after you let go.

There are no handles while the camera is being driven, while a game runs, or for
an entity (or a parent) with a scale of 0. A child of an unevenly scaled parent
can only be rotated approximately, as a transform cannot hold the skew.

## Keyboard shortcuts

| Shortcut        | Where              | Action |
| --------------- | ------------------ | ------ |
| `Ctrl+S`        | anywhere*          | Save the current scene |
| `Ctrl+O`        | anywhere*          | Open a project |
| `Ctrl+Shift+N`  | anywhere*          | Create a new project |
| `Ctrl+P`        | anywhere*          | Toggle Play / Stop |
| `F1`            | anywhere           | Toggle free camera |
| `G` `R` `S`     | viewport           | [Move, rotate, scale handles](#moving-rotating-and-scaling) |
| `Esc`           | exit dialog        | Cancel exit |
| `Esc`           | dragging a handle  | Cancel the drag |

\* Except while you're typing in the [Console](console.md)'s command line or
search box. `Ctrl+S`, `Ctrl+O` and `Ctrl+Shift+N` are also off while a running game
has the input (Play, not paused, viewport focused); `Ctrl+P` and `F1` still work then.
All of them are off while the [Input panel](input-actions.md#the-input-panel) waits for a key.
The command line has [its own keys](console.md#commands).

## Panel layout

Panels dock anywhere. Drag a tab to move it, and drag the splitters to resize.
The layout is stored in `~/.config/Echelon/imgui.ini`. Delete that file to
get the default layout back, or copy it between machines to share a layout.
