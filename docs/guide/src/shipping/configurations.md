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

Output goes to `bin/Dist-linux-x86_64/`.

## Shipping a build

Copy the whole application output folder (for example
`bin/Dist-linux-x86_64/MyGame/`) **together with your project folder**, and
launch the executable with the project path as its first argument. The folder
already contains the engine library, the renderer plugins, the Slang runtime and
the built-in shaders.

Keep `LICENSE` and `THIRD_PARTY_NOTICES.md` from that folder with the build: the
licences of Echelon and of the libraries in it require it.

`scripts/package.sh` packs the **editor** as an AppImage (it needs `podman`). It
does not package your game.

> Echelon has no asset packing or compression yet. Your project ships as the
> same loose files you edit.

## premake options

Pass these when generating project files (`Vendor/premake5 gmake ...`):

| Option | Default | Meaning |
| ------ | ------- | ------- |
| `--project=NAME` | `EchelonEditor` | Which application folder to build (see [Building Your Own Application](../programming/application.md)) |
| `--renderers=LIST` | `Ray,Toon,Compute` | Comma-separated renderer plugins to build and ship: folder names, or paths to folders outside the repo. The first is loaded when a project names none |
| `--graphics-backends=LIST` | `OpenGL` | Graphics back ends to compile; the first is the default. Only `OpenGL` is implemented |

After changing options, or after adding or removing source files, re-run
premake before `make`. `make` doesn't notice changed options by itself: after
changing `--renderers`, also clean the application (for example
`make -C EchelonEditor config=release clean`; your projects stay). A renderer you
removed from the list stays installed: delete its folder in `Renderers/` before
shipping.

## Using a different renderer

A renderer is a shared library in a folder named after it, either in the repo's
`Renderers/` folder or anywhere else.

```bash
Vendor/premake5 gmake --renderers=MyRenderer,Ray          # a folder in the repo
Vendor/premake5 gmake --renderers=Ray,../Renderers/Mine   # a folder outside it
make config=release
```

Every listed renderer is compiled and installed into `Renderers/<Name>/` next to
the application. The first one is loaded when a project names none. See
[Writing a Renderer](../rendering/writing-a-renderer.md).

## Refreshing the Slang SDK

`scripts/setup.py` downloads the pinned Slang version once. To force a fresh
download:

```bash
python3 scripts/setup.py --force
```
