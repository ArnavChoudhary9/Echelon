# Build & Linking

## Slang is fetched, not committed

`scripts/setup.py` (stdlib only) downloads the pinned `SLANG_VERSION` for the
host OS/arch into `Vendor/slang/{include,lib,runtime}` (+ `bin/` on Windows).
`lib/` holds link-time libs and symlinks; `runtime/` holds only the real shared
libs to ship. It is idempotent (it checks `slang-tag-version.h`, which is
copied last so an interrupted run doesn't count), and `--force` re-fetches. The archive (downloaded or `--archive`) must match the platform's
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

## Renderer plugins

`--renderers=A,B` fills the global `renderers` list (`name`, absolute `dir`; the
first is the runtime default). Two helpers in `Dependencies.lua` use it:

- `RendererProject(name)` is a plugin's whole `premake5.lua`. The folder may be
  outside the repo: only its `Makefile` is written there, output goes to our `bin/`.
- `UseRendererBase()`, after `RendererProject`, builds the plugin on `RendererBase/`
  (static, one copy per plugin). `UseRenderers` then installs `RendererBase/Shaders/`
  into that renderer's `Shaders/`; the renderer's own file of the same name wins.
- `UseRenderers(destDir)` is what an application calls. It **depends on** every
  plugin, installs each into `<destDir>/Renderers/<Name>/` and defines `ECHELON_DEFAULT_RENDERER`. Without
  the dependency, `make -j` could copy `libRay.so` while Ray was still linking: a
  0-byte library and "No renderer loaded" at startup.

Things to know:

- Builds made before 2026-12-27 need `make -C Renderers/Ray config=<cfg> clean` once, or Ray's
  objects keep the old compiler flags.
- Renderer folders are filled by the application's **pre-build** commands, which
  run on every `make`, so editing only a plugin or a shader updates them. Each file
  is copied only if it differs (`cmp`), and the library is removed first: an editor
  may have it mapped. A file deleted from the source stays installed. Other
  post-build copies still run only when the application links.
- Objects don't depend on the Makefile, so a changed `--renderers` needs
  `make -C EchelonEditor config=<cfg> clean` before `make`.
- Plugins build with `-fno-gnu-unique`. GCC marks inline statics and template
  statics "unique", which merges them across plugins even with `RTLD_LOCAL` and
  keeps a library mapped after `dlclose`. Clang has neither the problem nor the flag.

## Post-build copies are glob-driven

`Dependencies.lua` provides `CopyGlob`, `SlangRuntimeCopy` and `UseRenderers`.
They use `os.matchfiles` at generation time and emit `{COPYFILE}`/`{MKDIR}`,
so new shaders, runtime libs or resources need no build edits. **However, the
globs are evaluated when premake runs**, so after adding a shader you must
re-run premake. The same applies after moving source files between projects.

Only the shared-library file names and the **no-clobber** seeds
(`DefaultProject/`, `imgui.ini`) differ per OS. "No-clobber" means the build dir's
copy of `DefaultProject` is never refreshed from source. Delete it to reseed.

## `assert` is off in Release and Dist

Both define `NDEBUG`, vendored libraries included, so never put a needed side effect in an
`assert`. Release builds made before 2026-12-29 need `make config=release clean` once.

## The AppImage

`scripts/package.sh` compiles Release in an AlmaLinux 9 container and packs the result.

- **Only the current commit goes in**, with the submodule commits it names: the script uses `git archive`,
  so ignored, untracked and uncommitted files stay out (it warns about them). The container downloads
  the Slang SDK afresh and `setup.py` checks its hash; the copy in your `Vendor/slang` is never used.
- **The floor is glibc 2.34 and GLIBCXX 3.4.29**, set by the prebuilt Slang libraries. The script
  fails if any shipped file needs a newer glibc. `Vendor/premake5` is the official 5.0.0 "glibc 2.35"
  build, which in fact needs 2.34; the "2.39" and "2.43" downloads would not run in the container.
- **Nothing from the system is bundled.** GLFW and ImGui `dlopen` libGL and the X11 libraries, so
  the engine doesn't link them. `libdbus-1`, `libstdc++` and `libgcc_s` are linked and come from the
  system: every desktop has them, and an older bundled `libstdc++` would break the graphics driver.
- `AppRun` is a symlink to the editor: `$ORIGIN` and `/proc/self/exe` find everything else.
- There is no appimagetool: a type-2 AppImage is the (pinned) runtime followed by a squashfs.
- After changing a vendored library or the runtime, update `THIRD_PARTY_NOTICES.md`.

## Dist strips more than logging

`ECHELON_DIST` compiles out logging macros, instrumentation
(`ECHELON_PROFILE` defaults to 0) **and** the file watcher / hot reload.
The console registry and `LogBuffer` stay in; see
[Debug console](editor.md#dist).

## `__FILE__` is trimmed to repo-relative paths

The log macros record `__FILE__`, which the Console shows as `file:line`. The
`-fmacro-prefix-map` options in the root `premake5.lua` rewrite it to
`Echelon/Scene/Scene.cpp` style. The **last** matching map wins, so their order
matters; `/=/` leaves absolute (system header) paths alone. The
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

GCC 12 can't compile that header at all (it calls a non-`constexpr` function from a `constexpr`
one, an error before GCC 13), so building needs GCC 13.

## Tests

`EchelonTests/` is a headless doctest binary (no window or GL). It builds with the rest of the workspace:

```sh
make config=debug EchelonTests
./bin/Debug-linux-x86_64/EchelonTests/EchelonTests
```

Premake globs the sources, so re-run it after adding a test file.
