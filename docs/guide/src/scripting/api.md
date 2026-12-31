# Script API

Everything scripts can use. See [Language Rules](language-rules.md) for what the language itself
refuses.

## Entities

`entity` is the script's own entity. An `Entity` variable is a reference to an entity: ask
`.valid` before using one that may be gone.

| Member | Meaning |
| ------ | ------- |
| `valid` | The entity exists |
| `transform` | Its [transform](#transform) |
| `light`, `camera` | Its [light or camera](#light-and-camera) |
| `mesh`, `material` | Its [mesh and material](#meshes-and-materials); can be assigned |
| `Entity Clone()` | A copy, children included |
| `void Destroy()` | Destroy it and its children, at the end of the frame |
| `==`, `!=` | The same entity. A destroyed one equals itself, never a newer one or `Entity()` |

`Entity Find(const string &in name)` returns the oldest entity of that name, so an original comes
before its clones, or an invalid one. `Entity()` is invalid. A script can't read an entity's name,
parent or children.

`Clone` returns a usable entity at once; its scripts start in the next frame, with the clone's
`OnStart`. It copies the current values of public fields of the Inspector types; other variables
start over. It misses the events of the frame it was made in. A clone of a Primary camera is
Primary too. To spawn things, keep a template entity somewhere the camera doesn't see; its own
scripts run too. At most 1000 entities are cloned in a frame, and cloning stops at 10000 entities
in the scene.

`Clone`, `Destroy`, `SendEvent` and the timers work only in callbacks, not in constructors or
global initialisers.

## Transform

`position`, `rotation` (degrees) and `scale` are `vec3`, **local** to the parent.
`worldPosition`, `forward`, `right` and `up` are read only and in world space. Forward is −Z, the
way cameras and lights look.

```angelscript
entity.transform.position.x += 2 * Time::deltaTime;
entity.transform.position = entity.transform.position + entity.transform.forward * Time::deltaTime;
```

## Events and timers

| Function | Meaning |
| -------- | ------- |
| `void SendEvent(const string &in name, float value = 0)` | Every `OnEvent` hears it. At most 1000 a frame, and 20000 `OnEvent` calls |
| `void Invoke(const string &in method, float delay)` | Call `void method()` once |
| `void InvokeRepeating(const string &in method, float delay, float interval)` | `interval` above 0 |
| `void CancelInvoke(const string &in method)`, `void CancelInvoke()` | Cancel this script's timers |

## Time

`Time::deltaTime` (seconds; 1/60 in `OnFixedUpdate`) and `Time::time` (seconds of Play, pauses left
out).

## Input

[Input actions](../editor/input-actions.md) are read by name. The optional second argument is a
controller number, 0 to 3; without it keyboard, mouse and every controller are read.

| Name | Meaning |
| ---- | ------- |
| `Input::Pressed("Jump")`, `Input::Held("Jump")`, `Input::Released("Jump")` | A Button action: went down in this frame, is down, went up |
| `Input::Axis("Zoom")` | A 1D axis action, `float`, per second |
| `Input::Axis2("Move")` | A 2D axis action, `vec2`, +y up, per second |

An unknown name is a script error, and so is asking an action for another type than it has, or a
controller number other than 0 to 3 (-1 is the same as leaving it out).

The raw keys and mouse:

| Name | Meaning |
| ---- | ------- |
| `Input::GetKey(Key::W)` | The key is held. Also takes a raw key code (`int`) |
| `Input::GetMouseButton(Mouse::Left)` | `Left`, `Right`, `Middle`, or a raw button number |
| `Input::GetKeyDown(Key::W)`, `Input::GetKeyUp(Key::W)` | The key went down, or up, in this frame |
| `Input::GetMouseButtonDown(Mouse::Left)`, `Input::GetMouseButtonUp(Mouse::Left)` | The same for a mouse button |
| `Input::mousePosition` | `vec2`, pixels from the top-left corner of the game's picture, +y down |
| `Input::scroll` | `vec2`, wheel steps in this frame; `y` is positive away from you |
| `Input::IsGamepadConnected(0)` | Whether there is a controller with that number, 0 to 3 |
| `Input::mouseDelta` | `vec2`, pixels moved since the last frame, +y down |
| `Cursor::locked`, `Cursor::visible` | Lock the pointer for mouse look, or hide it |

`Key` has `A`–`Z`, `D0`–`D9`, `KP0`–`KP9`, `F1`–`F25`, `Space`, `Apostrophe`, `Comma`, `Minus`,
`Period`, `Slash`, `Semicolon`, `Equal`, `LeftBracket`, `Backslash`, `RightBracket`, `GraveAccent`,
`Escape`, `Enter`, `Tab`, `Backspace`, `Insert`, `Delete`, `Right`, `Left`, `Down`, `Up`, `PageUp`,
`PageDown`, `Home`, `End`, `CapsLock`, `ScrollLock`, `NumLock`, `PrintScreen`, `Pause`, `Menu`,
`World1`, `World2`, `KPDecimal`, `KPDivide`, `KPMultiply`, `KPSubtract`,
`KPAdd`, `KPEnter`, `KPEqual`, and `Left`/`Right` `Shift`, `Control`, `Alt`, `Super`
(`Key::LeftShift`).

- A tap shorter than a frame still gives `GetKeyDown` and `GetKeyUp`, while `GetKey` stays false.
  Holding a key down is one press, however the keyboard repeats it.
- Read `GetKeyDown`, `GetKeyUp`, the mouse button ones and `scroll` in `OnUpdate`: a frame may run no
  fixed update, or several. Held keys are fine in both.
- When input goes away (another panel or window, a popup, Pause), held keys and buttons read as up,
  and `GetKeyUp` reports it once. A key still held when input comes back is held, not pressed.
  `mousePosition` keeps its last value meanwhile (zero before the game first has input).
- A stepped frame (the Step button) sees no presses or releases made during the pause.
- Controllers are numbered as they are found: a new one takes the lowest free number. Only devices
  the system knows as gamepads count. Their buttons and sticks are read through actions.
- Scripts get input only while the viewport has focus (**after Play from the toolbar, click it**).
  The runner: whenever its window has focus.
- Read `Input::mouseDelta` in `OnUpdate`: fixed updates repeat it, and a frame without one loses it.
- **Esc**, Pause, Stop and leaving the window release the cursor. After Esc or leaving the window,
  click the viewport to lock it again. `Cursor::visible = false` hides the pointer over the whole
  window, not only the viewport.

## Light and camera

Both need the component on the entity, or using it is a script error; ask `.valid` first if unsure.

| `entity.light` | Range |
| -------------- | ----- |
| `color` (`vec3`) | 0–1 each |
| `intensity`, `range` | 0–1000, 0–10000 |
| `innerAngle`, `outerAngle` | 0–89 |
| `enabled`, `castsShadows` | `bool` |

| `entity.camera` | Meaning |
| --------------- | ------- |
| `fov`, `orthographicSize` | 1–179 degrees; above 0 |
| `nearClip`, `farClip` | Of the projection in use |
| `orthographic`, `primary` | `bool` |

Numbers are clamped one by one (near against far is not checked), and a NaN or infinity is ignored.
(Writing one component, `color.x = ...`, is not checked.) Write `light.intensity = light.intensity + 1`;
`+=` does not compile on these.

## Meshes and materials

`Mesh` and `Material` are references to assets, with `valid` and `==`. Get them from
`entity.mesh` / `entity.material` or an Inspector field. Assigning one needs the component on the
entity already, and a valid asset.

| `Material` member | |
| ----------------- | - |
| `float GetFloat(name)`, `int GetInt(name)`, `vec4 GetVector(name)` | |
| `void SetFloat(name, value)`, `void SetInt(name, value)`, `void SetVector(name, vec2/vec3/vec4)` | |
| `bool transparent` | |

The name and type must be the material template's. **A material is shared:** a change shows on
every entity that uses it. In the editor, Stop takes it back and saving never keeps it. Writes work
only in callbacks. Textures can't be reached. A material made for another renderer is not valid.

```angelscript
class Warm {
    void OnStart() {
        Material material = entity.material;
        if (material.valid) material.SetVector("BaseColor", vec4(1, 0.4f, 0.1f, 1));
    }
}
```

## Logging

`Debug::Log(string)`, `Debug::LogWarning(string)`, `Debug::LogError(string)` write to the
[Console](../editor/console.md) with the file and line. The runner prints them in the terminal.

## Maths and strings

- `vec2`, `vec3`, `vec4` with `x`, `y`, `z`, `w`: `+`, `-`, `==`, `* float`, `/ float`, `+=`,
  `-=`, `*=` (by a float). No vector × vector and no `/=`.
- `length(v)`, `distance(a, b)`, `normalize(v)` (a zero vector stays zero).
- `sin`, `cos`, `tan`, `asin`, `acos`, `atan`, `atan2`, `sinh`, `cosh`, `tanh` (radians), `sqrt`,
  `pow`, `log`, `log10`, `abs`, `floor`, `ceil`, `fraction`, `closeTo`, `fpToIEEE`,
  `fpFromIEEE`. There is **no `min`, `max`, `clamp`, random number or pi**.
- `string`: `length()`, `isEmpty()`, `substr`, the `findFirst`/`findLast` family,
  `insert`, `erase`, `resize`, `[]`, `+` with numbers and bools, `formatInt`, `formatUInt`,
  `formatFloat`, `format`, `parseInt`, `parseUInt`, `parseFloat`. Write `s.length()`.
- There are **no arrays or dictionaries**.
