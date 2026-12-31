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
object under the cursor.

## Keyboard shortcuts

| Shortcut        | Where              | Action |
| --------------- | ------------------ | ------ |
| `Ctrl+S`        | anywhere*          | Save the current scene |
| `Ctrl+O`        | anywhere*          | Open a project |
| `Ctrl+Shift+N`  | anywhere*          | Create a new project |
| `Ctrl+P`        | anywhere*          | Toggle Play / Stop |
| `F1`            | anywhere           | Toggle free camera |
| `Esc`           | exit dialog        | Cancel exit |

\* Except while you're typing in the [Console](console.md)'s command line or
search box. `Ctrl+S`, `Ctrl+O` and `Ctrl+Shift+N` are also off while a running game
has the input (Play, not paused, viewport focused); `Ctrl+P` and `F1` still work then.
All of them are off while the [Input panel](input-actions.md#the-input-panel) waits for a key.
The command line has [its own keys](console.md#commands).

## Panel layout

Panels dock anywhere. Drag a tab to move it, and drag the splitters to resize.
The layout is stored in `~/.config/Echelon/imgui.ini`. Delete that file to
get the default layout back, or copy it between machines to share a layout.
