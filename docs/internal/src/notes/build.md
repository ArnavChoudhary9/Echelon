# Build & Linking

## Slang is fetched, not committed

`scripts/setup.py` (stdlib only) downloads the pinned `SLANG_VERSION` for the
host OS/arch into `Vendor/slang/{include,lib,runtime}` (+ `bin/` on Windows).
`lib/` holds link-time libs and symlinks; `runtime/` holds only the real shared
libs to ship. It is idempotent (it checks `slang-tag-version.h`), and `--force`
re-fetches. The archive (downloaded or `--archive`) must match the platform's
hash in `SLANG_SHA256`. To bump Slang, edit `SLANG_VERSION` and those hashes.

**Only `Echelon` links Slang.** `readelf -d libRay.so` must not list libslang;
an `ldd` hit is transitive through libEchelon.

## One ImGui context across the exe/plugin boundary

ImGui must exist exactly once, in libEchelon:

- The vendor `ImGUI` static lib (core only) is **whole-archived** into
  libEchelon (`-Wl,--whole-archive` on Linux, `-force_load` on macOS) so every
  symbol is re-exported.
- The GLFW and OpenGL3 backends are compiled directly into libEchelon so they
  bind its single GLFW and glad instance.
- The editor uses ImGui **headers only**. Linking the archive again would create
  a second `GImGui` and break the UI.
- The submodule must be on the `docking` branch (pinned in `.gitmodules`).

## The `make -j` race: a zero-byte `libRay.so`

The editor's post-build copies `libRay.so` next to the executable. Under
`make -j` it can run while Ray is still linking, which ships a 0-byte library
→ "Failed to load DLL" / PANIC at startup. Build serially (the scripts do), or
re-copy `bin/<cfg>/Ray/libRay.so` by hand.

## Post-build copies are glob-driven

`Dependencies.lua` provides `CopyGlob`, `SlangRuntimeCopy` and `CopyShaders`.
They use `os.matchfiles` at generation time and emit `{COPYFILE}`/`{MKDIR}`,
so new shaders, runtime libs or resources need no build edits. **However, the
globs are evaluated when premake runs**, so after adding a shader you must
re-run premake. The same applies after moving source files between projects.

Only the shared-library file names and the **no-clobber** seeds
(`DefaultProject/`, `imgui.ini`) differ per OS. "No-clobber" means the build dir's
copy of `DefaultProject` is never refreshed from source. Delete it to reseed.

## Dist strips more than logging

`ECHELON_DIST` compiles out logging macros, instrumentation
(`ECHELON_PROFILE` defaults to 0) **and** the file watcher / hot reload.
The console registry and `LogBuffer` stay in; see
[Debug console](editor.md#dist).

## `__FILE__` is trimmed to repo-relative paths

The log macros record `__FILE__`, which the Console shows as `file:line`. The
`-fmacro-prefix-map` options in the root `premake5.lua` rewrite it to
`Echelon/Scene/Scene.cpp` style. The **last** matching map wins, so their order
matters; the final `/=/` one leaves absolute (system header) paths alone. The
flag is GCC/Clang only and is filtered to the gmake actions, so Visual Studio
builds record the full, untrimmed path.

## Graphics backend selection

`--graphics-backends=A,B` compiles each listed backend
(`ECHELON_GRAPHICS_BACKEND_<NAME>`). The first becomes
`ECHELON_DEFAULT_GRAPHICS_BACKEND_<NAME>`. `GraphicsAPI.cpp` has a hard
`#error` if none is set.

## Vendored D-Bus headers (file dialogs)

`Vendor/nfd` (nativefiledialog-extended, submodule) is built as a static lib
with its **portal** backend on Linux. That needs `<dbus/dbus.h>` at compile
time only, so the public headers from dbus-1.14.10 are committed in
`Vendor/dbus/include` with a hand-written `dbus-arch-deps.h`; the engine links
`-l:libdbus-1.so.3` (the runtime soname, because the unversioned dev symlink
may be absent). `NFD_PORTAL` must be defined for **both** the nfd lib and the
engine: it changes struct layouts in `nfd.h`.

## Warnings

A clean Debug build has 4 warnings, all inside the vendored
`tinyobjloader` header (`-Winvalid-constexpr`, unused functions). Project
code builds warning-free under `-Wall -Wextra -Wpedantic`.

## Tests

`EchelonTests/` is a headless doctest binary (no window or GL). It builds with the rest of the workspace:

```sh
make config=debug EchelonTests
./bin/Debug-linux-x86_64/EchelonTests/EchelonTests
```

Premake globs the sources, so re-run it after adding a test file.
