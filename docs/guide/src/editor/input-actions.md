# Input Actions

An action is a name a game reads, such as `Move` or `Jump`, with the keys, buttons and sticks that
drive it. The project's actions are in `Assets/Input.ehinput`, read by the editor and
[the runner](../shipping/runner.md). Scripts read them by name, so changing a key needs no code.

```angelscript
void OnUpdate(float dt) {
    vec2 move = Input::Axis2("Move");                     // +x right, +y up
    entity.transform.position += vec3(move.x, 0, -move.y) * speed * dt;
    if (Input::Pressed("Jump")) Debug::Log("jump");
}
```

A new project has these:

| Action | Type | Keyboard and mouse | Controller |
| ------ | ---- | ------------------ | ---------- |
| `Move` | 2D axis | W A S D | Left stick |
| `Look` | 2D axis | Mouse movement | Right stick |
| `Jump` | Button | Space | A |
| `Fire` | Button | Left mouse button | Right trigger |

A project made before 0.2.1 has no file: it gets one when you add the first action in the panel.

## The Input panel

Open it with **View > Input**, or double-click `Assets/Input.ehinput` in the Content Browser.

- **+ Action** adds an action; its row has the name, the type and **Delete Action**.
- **+ Binding** adds a binding. Click the input on a binding to change it; **x** removes it.
- The other columns are the [binding settings](#binding-settings). The panel sets `Sensitivity` to
  0.002 when a binding becomes mouse movement and back to 1 when it stops being it.

To bind, press a key or a controller button, or push a stick or trigger. For a mouse button, click
outside the box. Mouse movement, the wheel, `Escape` and whatever else you cannot press there are in
the list in the box. `Esc` or **Cancel** leaves the binding as it was. While the box waits, editor
shortcuts and the camera keys do nothing, so `F1` and `Alt` can be bound.

Every finished change is saved at once; there is nothing else to save, and no undo. It also applies to
a running game. A type that one of the bindings cannot have (`Mouse` on a button) is greyed out:
delete that binding first.

## The file

You can also edit the file with a text editor. It is reloaded when you save it, during Play too, and
the panel shows the new content. A key held at that moment counts as held, not pressed. The panel
does not keep comments when it writes.

```yaml
Version: 1
Actions:
  - Name: Move
    Type: Axis2                      # Button, Axis1 or Axis2
    Bindings:
      - {Input: W, As: Up}
      - {Input: S, As: Down}
      - {Input: GamepadLeftStick}
  - Name: Zoom
    Type: Axis1
    Bindings:
      - {Input: Wheel}
      - {Input: Q, As: Negative}
      - {Input: E}
  - Name: Charge
    Type: Button
    Bindings:
      - {Input: MouseRight, Trigger: Hold, Time: 0.6}
```

A file with a mistake logs one error with the line, and the actions that were loaded before stay.
If none were, reading any action is a script error. The panel shows the error and does not
write over such a file. A file can have 256 actions, with 64 bindings each.

### Inputs

| `Input` | |
| ------- | - |
| Keys | The names of `Key::` in [scripts](../scripting/api.md#input): `W`, `D1`, `Space`, `LeftShift`, ... |
| `MouseLeft`, `MouseRight`, `MouseMiddle`, `Mouse4` to `Mouse8` | Mouse buttons |
| `Mouse`, `MouseX`, `MouseY` | Mouse movement |
| `Wheel`, `WheelX` | Scroll wheel, up and down; sideways |
| `GamepadA`, `GamepadB`, `GamepadX`, `GamepadY`, `GamepadBack`, `GamepadStart`, `GamepadGuide` | Controller buttons, Xbox layout |
| `GamepadLeftBumper`, `GamepadRightBumper`, `GamepadLeftThumb`, `GamepadRightThumb` | Bumpers, and pressing a stick |
| `GamepadDpadUp`, `GamepadDpadDown`, `GamepadDpadLeft`, `GamepadDpadRight` | D-pad |
| `GamepadLeftStick`, `GamepadRightStick` | A whole stick, two axes |
| `GamepadLeftStickX`, `GamepadLeftStickY`, `GamepadRightStickX`, `GamepadRightStickY` | One axis of a stick, up and right positive |
| `GamepadLeftTrigger`, `GamepadRightTrigger` | 0 to 1 |

One binding is one input: there are no key combinations.

### Binding settings

| Key | Meaning |
| --- | ------- |
| `As` | Which way the input pushes an axis. `Axis1`: `Positive` (default) or `Negative`. `Axis2`: `Up`, `Down`, `Left` or `Right`, needed for everything but `Mouse` and the two sticks. On a button, only a single stick axis takes `Positive` or `Negative` (a trigger does not) |
| `DeadZone` | Sticks and triggers: below this an axis reads 0 (default 0.15, below 1). Round for a whole stick |
| `Sensitivity` | Multiplies an axis value (default 1, at most 1000000) |
| `Invert` | `true` reverses an axis, or which way a stick axis presses a button. Not for a trigger on a button |
| `Trigger` | Buttons only: `Press` (default), `Hold` or `DoubleTap` |
| `Time` | Seconds for `Hold` (default 0.4) and `DoubleTap` (default 0.3) |

`DeadZone` and `Sensitivity` do not change a button: a stick or trigger is pressed from 0.5.
Mouse movement and the wheel can't be bound to a button.

- `Press` counts at once. `Hold` counts when the input has been down for `Time`. `DoubleTap` counts at
  the second press, if it comes within `Time` of the first.
- `Hold` and `DoubleTap` time presses only: a key that was already down when the game got input does
  not count. Their clock stops while the game is paused.
- With several bindings, the action is pressed when the first goes down and released when the last
  goes up.

## Axis values

Axis values are **per second** for every device, so one line with `dt` works for all:

```angelscript
yaw -= Input::Axis2("Look").x * turnSpeed * dt;
```

- A stick gives -1 to 1. Keys and sticks add up, limited to length 1, so diagonals are no faster.
- Mouse movement (pixels) and wheel steps are divided by the frame's time, so multiplying by `dt`
  gives back exactly how far they moved. They are not limited. The default `Look` binding has
  `Sensitivity: 0.002`, which brings the mouse near a stick's range; raise it to turn faster.
- **Up is +y** for keys, sticks and mouse.

Read `Pressed`, `Released` and axes driven by the mouse or wheel in `OnUpdate`: a frame may run no
fixed update, or several. `Held`, sticks and keys are fine in both.

## Controllers

Controllers are numbered 0 to 3. Without a number a query reads everything: keyboard, mouse and every
controller. With one, only that controller:

```angelscript
if (Input::IsGamepadConnected(1) && Input::Pressed("Jump", 1)) Debug::Log("player two jumps");
```

A controller that is plugged in takes the lowest free number. Unplugging it releases what it held.

## Limits

No action maps (the list is always on), key combinations, rumble, or rebinding by the player.
