# Language Rules

Scripts are AngelScript 2.39.0, with these differences.

## What doesn't compile

Several of these crash or corrupt memory in AngelScript itself, so Echelon refuses them:

- **destructors** (`~A`);
- **parameters by `&`**: `T&`, `const T&`, `&inout`, in lambdas and funcdefs too. Use
  `const T &in`, a value, or a handle `T@`;
- **`&out` parameters**;
- **returned references** (`Transform& f(Entity e)`);
- **`opAssign` and copy constructors** (a constructor taking only its own class). So a class with a
  constructor that takes arguments is copied with `c = x;`, not `C c(x);`;
- **`mixin`** and **`shared` classes**;
- the string functions **`scan`** and **`regexFind`** (no method of yours can have those names);
- code **nested** deeper than 256, counting brackets, the operators of a statement and every `else`
  of a chain.

## Gotchas

- Enum values need their scope, your own enums too: `Key::W`, not `W`.
- One file is one module: no `#include`, and two files can't share a type.
- You can't declare properties (`property`, or `get_x`/`set_x` used as `x`).
- `+=` and the like don't work on a property: `position = position + v`, `intensity = intensity + 1`.
  `position.x += v` works.
- There is no `Light()` or `Camera()`; don't name a script class `Light`, `Camera`, `Mesh` or
  `Material`.
- A wrong signature on a callback means it is never called (the Console warns).
- Global variables are allowed, start over at every Play and every reload, and are shared by all
  entities running that file.

- A refused funcdef or interface method is reported at line 0.
- A global variable that fails to initialise is named, but not the reason.
- A very old `Entity` variable can match a new entity, after its slot has been reused 4096 times.

## Known holes

The rules above close the crashes found so far. **They are not a sandbox.** Among what is left:

- A function of yours that returns `Light` or `Camera` by value, with a number of the result passed
  to `parseFloat` and friends (`parseFloat("1", F().intensity)`), corrupts memory.
- Compiling has no time limit, and some declarations take minutes.
- The 0.1 s limit can't interrupt one long built-in call, and nothing limits memory (`s += s` in a
  loop).

So only open projects you trust.
