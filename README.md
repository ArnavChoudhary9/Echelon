# Echelon

A modular C++ game engine with a plugin-based renderer. A renderer (Ray, Toon, Compute or your own) is a separately compiled shared library loaded at startup, so a project can change renderer without rebuilding the engine.

## Architecture

```text
EchelonEditor  ──links──▶  Echelon (libEchelon.so / .dll / .dylib)
                                │
                          Renderer service (singleton)
                                │ dlopen / LoadLibrary  (RTLD_LOCAL, per-plugin)
                                ▼
                       Ray (libRay.so / Ray.dll / libRay.dylib)
                           RayRenderer (engine GraphicsAPI → OpenGL)
```

The engine core (`Echelon`) owns the GPU device and the OpenGL backend + glad; renderer plugins link only against `Echelon`. The engine loads the default renderer at startup through a global `Renderer` singleton and exposes it to user code via `Renderer::Get()`. One renderer is used per run; it cannot be changed while the engine is running. After building, the post-build step copies the engine and the selected renderers next to the editor binary so they are found at launch without any `LD_LIBRARY_PATH` or `PATH` changes.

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
git clone <repo-url> Echelon
cd Echelon
git submodule update --init --recursive
```

The build scripts run `scripts/setup.py` automatically to download the correct Slang SDK for
your OS/architecture the first time you build (needs network access; re-runs are no-ops). You
can also fetch it by hand at any time: `python3 scripts/setup.py` (`--force` to refetch).

## Prerequisites

### Prerequisites — Windows

| Tool                              | Notes                          |
| --------------------------------- | ------------------------------ |
| Visual Studio 2022 or MinGW-w64   | C++20 compiler                 |
| GNU Make (via MinGW or Chocolatey)| `choco install make`           |
| Python 3                          | Fetches the Slang SDK          |

`Vendor/premake5.exe` is included; no separate install needed.

### Prerequisites — Linux

| Tool                  | Install                                                                              |
| --------------------- | ------------------------------------------------------------------------------------ |
| GCC 12+ or Clang 14+  | `sudo apt install build-essential`                                                   |
| GNU Make              | Included with `build-essential`                                                      |
| Python 3              | `sudo apt install python3` (fetches the Slang SDK)                                   |
| X11 dev headers       | `sudo apt install libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev` |
| OpenGL dev headers    | `sudo apt install libgl-dev`                                                         |

`Vendor/premake5` (Linux x86-64 binary) is included; no separate install needed.

### Prerequisites — macOS

| Tool                        | Install                     |
| --------------------------- | --------------------------- |
| Xcode Command Line Tools    | `xcode-select --install`    |
| premake5                    | `brew install premake`      |
| Python 3                    | Preinstalled / `brew install python` |

No vendored macOS premake binary is included; the system-installed one is used.

## Building

The build scripts can be run from anywhere — they `cd` to the project root themselves, fetch
the Slang SDK (`scripts/setup.py`), generate project files, and build.

### Build — Windows

```bat
scripts\build.bat [OPTIONS]
```

### Build — Linux / macOS

```bash
chmod +x scripts/build.sh
scripts/build.sh [OPTIONS]
```

### Build options

| Flag               | Description                        |
| ------------------ | ---------------------------------- |
| `-d`, `--debug`    | Build Debug configuration only     |
| `-r`, `--release`  | Build Release configuration only   |
| `-h`, `--help`     | Show help and exit                 |

Passing no flags builds both Debug and Release.

### Examples

```bash
# Build both configurations
scripts/build.sh

# Debug only
scripts/build.sh --debug

# Release only
scripts/build.sh --release
```

## Output layout

After a successful build the binaries land under `bin/`:

```text
bin/<config>-<os>-x86_64/
├── EchelonEditor/
│   ├── EchelonEditor          (or .exe)
│   ├── libEchelon.so          (or .dll / .dylib)       ← copied by post-build
│   ├── libslang-*.so          (Slang runtime)          ← copied by post-build
│   ├── Renderers/Ray/         one folder per renderer in --renderers (also Toon/, Compute/)
│   │   ├── libRay.so          (or Ray.dll / libRay.dylib)
│   │   ├── Shaders/           renderer .slang + PBR.ehmaterialtype
│   │   └── Templates/         render-pipeline presets
│   ├── DefaultProject/        starter project (seeded only if absent)
│   ├── EditorResources/       icons + fonts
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
├── scripts/            build.sh / build.bat (cross-platform) + setup.py (fetches Slang)
├── docs/               guide/ (User Guide) + internal/ (Internals book), both mdBook
├── Echelon/            Engine core (shared library)
│   ├── Application/
│   ├── GraphicsAPI/    Abstract GPU abstraction layer
│   ├── Platform/       GLFW window + input backends
│   ├── Renderer/       RendererLoader (dlopen/LoadLibrary)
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
version 3: see [LICENSE](LICENSE). Third-party libraries in `Vendor/` keep their own licences.

## Tests

After building, run `./bin/Debug-linux-x86_64/EchelonTests/EchelonTests`.
