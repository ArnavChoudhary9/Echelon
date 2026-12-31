# Writing Scripts

Game logic goes in [AngelScript](https://www.angelcode.com/angelscript/) files (`.as`) under
`Assets/`. A script is a class; put it on an entity and it runs in [Play Mode](../editor/play-mode.md)
and in [the runner](../shipping/runner.md).

> **Only open projects you trust.** Scripts are not sandboxed. They have no functions for files,
> the network or other programs, but there are known ways for a script to **crash or hang the
> editor**, and there may be worse ones. You don't have to press Play: selecting an entity compiles
> and constructs its scripts, to show their fields.

## Your first script

1. In the Content Browser, **+ New → Script**. It is created in `Assets/Scripts/`.
2. Double-click it to open it in your text editor.
3. Select an entity, **Add Component → Script**, **Add Script** (or drag the `.as` onto the
   Inspector). An entity can have several.
4. Press **Play**.

```angelscript
class Spin {
    float speed = 90.0f;   // degrees a second

    void OnUpdate(float dt) {
        entity.transform.rotation.y += speed * dt;
    }
}
```

`entity` is the entity the script is on. Each entity gets its own object of the class, with its own
variables.

The class that runs is the file's only class that can be constructed. A file may hold helper
classes too: then the one named like the file runs (`Spin` in `Spin.as`). It needs a constructor
with no arguments, or none at all.

## Callbacks

| Method | When it is called |
| ------ | ----------------- |
| `void OnStart()` | Once, at the start of the first tick the script is alive |
| `void OnUpdate(float dt)` | Every frame. `dt` is in seconds, never above 0.1 |
| `void OnFixedUpdate()` | 60 times a second; at most 5 in one frame, the rest are dropped |
| `void OnEvent(const string &in name, Entity sender, float value)` | For every [event](#events) |
| `void OnDestroy()` | When the entity is destroyed, and at Stop, if `OnStart` ran |

All are optional. A method with one of these names and another signature is not called, and the
Console says so.

One frame runs in this order: clones made last frame are constructed, `OnStart`, the fixed updates,
due timers, `OnUpdate`, events, then destroys. Scripts run in the order of the entities in the
scene file.

## Fields in the Inspector

Public variables of type `bool`, `int`, `uint`, `float`, `double`, `string`, `vec2`, `vec3`,
`vec4`, `Entity`, `Mesh` and `Material` show as fields. Drag an entity from the Hierarchy onto an
`Entity` field; drag or pick a mesh or material for the others. Only values you change are saved in
the scene (their names are highlighted); **x** goes back to the script's default. Declare a
variable `private` to keep it out.

A script that does not compile, or is missing, shows why in place of its fields, and keeps its
saved values. Fields are read-only during Play. A constructor that needs a light or a camera shows
an error there, although it works in Play: the Inspector constructs it on a blank stand-in entity.

## Events

Scripts don't call each other's methods. They send named events:

```angelscript
class Trap {
    Entity player;   // set it in the Inspector

    void OnUpdate(float) {
        if (player.valid && distance(player.transform.position, entity.transform.position) < 1)
            SendEvent("Trapped", 10);   // the value is optional
    }
}
```

Another script, on any entity:

```angelscript
class Health {
    float health = 100;

    void OnEvent(const string &in name, Entity sender, float value) {
        if (name == "Trapped" && sender.valid) health -= value;
    }
}
```

Events are **broadcast**: every script with `OnEvent` hears them, the sender's own included; check
`sender` or the name. They are delivered after every `OnUpdate` of the frame. What `OnEvent` sends
arrives in the next frame.

## Timers

A timer names a `void` method of the same script that takes no arguments:

```angelscript
class Blink {
    void OnStart() {
        InvokeRepeating("Toggle", 1.0f, 0.5f);   // after 1 s, then every 0.5 s
        Invoke("Enough", 5.0f);                  // once
    }
    void Toggle() { entity.light.enabled = !entity.light.enabled; }
    void Enough() { CancelInvoke("Toggle"); }     // CancelInvoke() cancels them all
}
```

Timers count Play time, so they wait while Play is paused. A repeating one runs at most once a
frame. A script can have 64 waiting.

## Changing a script while it runs

Save the file during Play and the running scripts switch to the new code:

- Public variables of the field types above keep their current values, and timers go on. A
  variable you retype starts at its new default.
- Private variables, global variables and public variables of other types start over. Constructors
  run again; **`OnStart` and `OnDestroy` don't.**
- So what `OnStart` puts in a private variable is gone afterwards: make it public, or look it up
  again when it is invalid. An `OnStart` that failed is not rerun.
- If the new code does not compile (or a constructor fails), the Console shows the file and line and
  the old code keeps running.
- A script that never compiled starts, with `OnStart`, once you fix it.
- A new script file made during Play is picked up at the next Play.

## Errors

A script that does not compile stays off; Play starts anyway and the Console shows the file and
line. An error in a running script (a division by zero, an entity that no longer exists, a call
that runs longer than 0.1 s, recursion 256 calls deep) pauses Play and logs the file and line.
**Resume** calls the script again, so it may pause again. In [the runner](../shipping/runner.md)
there is no pause: the failed script is logged once and switched off.

On Linux, double-clicking a script opens it with the application set for plain text files (needs
`xdg-mime` and `gtk-launch`).
