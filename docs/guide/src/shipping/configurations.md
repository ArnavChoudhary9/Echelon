# Build Configurations and Options

## Configurations

| Config  | Optimised | Logging | Profiling | Hot reload | Use it for |
| ------- | --------- | ------- | --------- | ---------- | ---------- |
| Debug   | no        | yes     | yes       | yes        | Day-to-day work, debugging |
| Release | yes (-O2) | yes     | yes       | yes        | Testing performance |
| Dist    | yes (full)| **no**  | **no**    | **no**     | What you ship to players |

The build scripts build Debug and/or Release. For Dist:

```bash
Vendor/premake5 gmake
make config=dist
```

Output goes to `bin/Dist-<os>-x86_64/`.

## Shipping a build

Copy the whole application output folder (for example
`bin/Dist-linux-x86_64/MyGame/`) **together with your project folder**, and
launch the executable with the project path as its first argument. The folder
already contains the engine library, the renderer plugin, the Slang runtime and
the built-in shaders.

> Echelon has no asset packing or compression yet. Your project ships as the
> same loose files you edit.

## premake options

Pass these when generating project files (`Vendor/premake5 gmake ...`):

| Option | Default | Meaning |
| ------ | ------- | ------- |
| `--project=NAME` | `EchelonEditor` | Which application folder to build (see [Building Your Own Application](../programming/application.md)) |
| `--renderer=NAME` | `Ray` | Which renderer plugin to build, ship and load by default |
| `--graphics-backends=LIST` | `OpenGL` | Graphics back ends to compile; the first is the default. Only `OpenGL` is implemented |

After changing options, or after adding or removing source files, re-run
premake before `make`.

## Using a different renderer

A renderer is a shared library in a top-level folder named after it, with its
own `premake5.lua` whose `targetname` equals the folder name. It must export
`CreateRenderer` and `DestroyRenderer`. `Ray/` is the reference to copy.

```bash
Vendor/premake5 gmake --renderer=MyRenderer
make config=release
```

Only the selected renderer is compiled and copied next to the application. If
it fails to load at runtime, the engine logs an error and keeps the last working
renderer.

## Refreshing the Slang SDK

`scripts/setup.py` downloads the pinned Slang version once. To force a fresh
download:

```bash
python3 scripts/setup.py --force
```
