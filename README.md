# Echelon

A modular C++ game engine with a plugin-based renderer. A renderer (Ray, Toon, Compute or your own) is a separately compiled shared library loaded at startup, so a project can change renderer without rebuilding the engine.

**Platform: Linux only** (x86-64), with a GPU and driver that support **OpenGL 4.6**. Windows and macOS do not work yet.

![The Echelon editor](docs/guide/src/images/editor-overview.png)

## Features

- **Editor:** docking panels, scene hierarchy, inspector, content browser with image and material previews,
  viewport picking, move/rotate/scale handles, light and camera icons, play mode, console, project manager, five
  themes (*View > Theme*).
- **Input:** named actions for keyboard, mouse and controllers, edited in an Input panel.
- **Renderers are plugins:** Ray (PBR, shadows, image-based lighting, bloom), Toon and Compute are included, and
  each project remembers its own (*File > Renderer*).
- **Scripting:** game logic in AngelScript, with Inspector fields and hot reload while the game runs, and a small
  runner that plays a project without the editor (built from source; not in the AppImage). The sample project is a
  little game.
- **Assets:** OBJ models, images, Slang shaders, materials and data-driven render pipelines, with hot reload.
- **Safe saves:** saves are atomic, and after a crash the editor offers to restore your unsaved work.

Echelon is early: there is no physics or audio yet, and file formats may still change.

**Only open projects you trust.** Their scripts are not sandboxed and can crash or hang the editor, even without
pressing Play. See [Writing Scripts](docs/guide/src/scripting/writing-scripts.md).

## Download and run

Download `Echelon-<version>-x86_64.AppImage` from the [releases page](https://github.com/ArnavChoudhary9/Echelon/releases), then:

```bash
chmod +x Echelon-*-x86_64.AppImage
./Echelon-*-x86_64.AppImage
```

It is one file, nothing is installed, and FUSE libraries are not needed. It runs on distributions with glibc 2.34
or newer (Ubuntu 22.04, Debian 12, Fedora 35, RHEL 9 and later). If it can't mount itself (in a container, for
example), set `APPIMAGE_EXTRACT_AND_RUN=1`
before starting it (untested).

With no arguments it opens your most recent project, or your own copy of the sample project in
`~/.local/share/Echelon/DefaultProject`. Pass a folder to open a project there, or to create one. See
[Launching the Editor](docs/guide/src/getting-started/launching.md).

## Architecture

```text
EchelonEditor  ──links──▶  Echelon (libEchelon.so)
                                │
                          Renderer service (singleton)
                                │ dlopen  (RTLD_LOCAL, per-plugin)
                                ▼
                       Ray (libRay.so)
                           RayRenderer (engine GraphicsAPI → OpenGL)
```

The engine core (`Echelon`) owns the GPU device and the OpenGL backend + glad; renderer plugins link only against `Echelon`. The engine loads the default renderer at startup through a global `Renderer` singleton and exposes it to user code via `Renderer::Get()`. One renderer is used per run; it cannot be changed while the engine is running. After building, the post-build step copies the engine and the selected renderers next to the editor binary so they are found at launch without any `LD_LIBRARY_PATH` changes.

### Selecting renderers

`Ray` (the default), `Toon` and `Compute` are built by default. `--renderers` takes a comma-separated list of renderer folders to build and ship; the first is the runtime default. An entry is a folder name in `Renderers/` or a path to a folder outside the repo, whose `premake5.lua` calls `RendererProject("<folder name>")`:

```bash
python3 scripts/setup.py            # fetch Slang once (build scripts do this for you)
Vendor/premake5 gmake --renderers=Ray,../MyRenderers/Mine
make config=release
```

The first name is baked in as the runtime default (`ECHELON_DEFAULT_RENDERER`), and only the listed libraries are compiled and copied. See [configurations.md](docs/guide/src/shipping/configurations.md#using-a-different-renderer) for writing one. If the renderer library is missing or incompatible at runtime, the engine logs an error and runs without one: the viewport stays empty and says why.

## Getting the source

The vendored libraries are git submodules, and the Slang shader SDK is fetched per-platform
at build time (it is **not** committed):

```bash
git clone https://github.com/ArnavChoudhary9/Echelon.git
cd Echelon
git submodule update --init --depth 1
```

The build scripts run `scripts/setup.py` automatically to download the correct Slang SDK for
your architecture the first time you build (needs network access; re-runs are no-ops). You
can also fetch it by hand at any time: `python3 scripts/setup.py` (`--force` to refetch).

## Prerequisites

GCC 13 or newer, GNU Make, Python 3, git, and the X11 and OpenGL headers.

```bash
# Ubuntu 24.04, Debian 13 or newer
sudo apt install build-essential python3 git libdbus-1-3 libgl-dev \
    libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev

# Fedora
sudo dnf install gcc-c++ make python3 git dbus-libs mesa-libGL-devel \
    libX11-devel libXrandr-devel libXinerama-devel libXcursor-devel libXi-devel
```

`Vendor/premake5` (Linux x86-64 binary) is included; no separate install needed.

## Building

The build scripts can be run from anywhere — they `cd` to the project root themselves, fetch
the Slang SDK (`scripts/setup.py`), generate project files, and build.

```bash
scripts/build.sh [OPTIONS]
```

### Build options

| Flag               | Description                        |
| ------------------ | ---------------------------------- |
| `-d`, `--debug`    | Build Debug configuration only     |
| `-r`, `--release`  | Build Release configuration only   |
| `-h`, `--help`     | Show help and exit                 |

Passing no flags builds both Debug and Release.

`make` uses one CPU core unless told otherwise: `MAKEFLAGS=-j4 scripts/build.sh` is much faster (allow about
1 GB of RAM per job).

Run the editor:

```bash
cd bin/Release-linux-x86_64/EchelonEditor && ./EchelonEditor
```

### Examples

```bash
# Build both configurations
scripts/build.sh

# Debug only
scripts/build.sh --debug

# Release only
scripts/build.sh --release
```

### Building the AppImage

`scripts/package.sh` (needs `podman`) compiles Release in a container with an old glibc and writes
`dist/Echelon-<version>-x86_64.AppImage`. It packages the current commit, so commit your changes first.

## Tests

After building, run `./bin/Debug-linux-x86_64/EchelonTests/EchelonTests` as a normal user (a few permission tests
cannot work as root). GPU tests are skipped unless `ECHELON_GPU_TESTS=1` is set; they need a display.

## Output layout

After a successful build the binaries land under `bin/`:

```text
bin/<config>-linux-x86_64/
├── EchelonEditor/
│   ├── EchelonEditor
│   ├── libEchelon.so                                   ← copied by post-build
│   ├── libslang-*.so          (Slang runtime)          ← copied by post-build
│   ├── Renderers/Ray/         one folder per renderer in --renderers (also Toon/, Compute/)
│   │   ├── libRay.so
│   │   ├── Shaders/           renderer .slang + PBR.ehmaterialtype
│   │   └── Templates/         render-pipeline presets
│   ├── DefaultProject/        starter project (seeded only if absent)
│   ├── EditorResources/       icons + fonts
│   ├── LICENSE, THIRD_PARTY_NOTICES.md
│   └── imgui.ini              default layout (seeded only if absent)
└── Echelon/
    └── libEchelon.so
```

The build copies ensure the editor finds the shared libraries, shaders, and Slang runtime
without any environment variable changes. The copy logic lives in reusable helpers in
`Dependencies.lua` (`SlangRuntimeCopy`, `CopyGlob`, `UseRenderers`), so it is not duplicated
per platform and picks up new files by glob.

## Documentation

- **User Guide**: how to build, use and program the engine: `mdbook serve docs/guide`
- **Internals book**: PRD, Kanban board, best practices, engineering notes: `mdbook serve docs/internal`

Install mdBook with `cargo install mdbook` (or your package manager).

## Project structure

```text
Echelon/
├── scripts/            build.sh, setup.py (fetches Slang), package.sh (AppImage)
├── docs/               guide/ (User Guide) + internal/ (Internals book), both mdBook
├── Echelon/            Engine core (shared library)
│   ├── Application/
│   ├── GraphicsAPI/    Abstract GPU abstraction layer
│   ├── Platform/       GLFW window + input backends
│   ├── Renderer/       RendererLoader (dlopen)
│   └── Scene/
├── EchelonEditor/      Editor host application
├── RendererBase/       Optional base a renderer can build on (static library)
├── Renderers/          Renderer plugins: Ray/ is the default PBR one
├── Vendor/             Third-party libraries (submodules)
│   ├── entt/  glad/  GLFW/  glm/  spdlog/  yaml/  …
│   └── slang/          Slang SDK — fetched by scripts/setup.py (not committed)
├── Dependencies.lua    Shared dep definitions + postbuild copy helpers
└── premake5.lua        Workspace definition
```

## License

Copyright (C) 2025 Arnav Choudhary. Echelon is free software under the GNU Affero General Public License,
version 3: see [LICENSE](LICENSE). Third-party work keeps its own licences: see
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
