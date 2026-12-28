> Audit report, read at `6ad80ca` (before the compute change merged, so some line numbers may have moved). Reading only, nothing reproduced.

# Release hardening audit: editor, core, tests, release readiness

pre-dev `6ad80ca`, 2026-12-28. Read-only: nothing built or run, pre-dev untouched.
Extra checks: a `-fsyntax-only` compile of the Linux sources with `ECHELON_DIST` passed (not linked);
premake `--os=windows` / `--os=macosx` generated on a scratchpad copy; `readelf` on the existing binaries.
"Confirmed" = confirmed by reading (or the check named). Nothing was reproduced at runtime.

**Ranking depends on two decisions:** whether this release ships binaries (findings 2 and 3), and whether it
claims Windows or macOS support (findings 1 and 6). Source-only and Linux-only, 1, 6 and 3 are not blockers.

## Blockers

**1. Windows and macOS cannot link** (confirmed: generated makefiles) · S
`Vendor/premake5.lua:57-78` (yaml-cpp), `:151-165` (glad): `filter "system:linux"` around `pic "On"` is never
closed, so `targetdir`, `files`, `includedirs` and defines apply to Linux only. On other systems the two
libraries get no source files and the wrong output folder.
Trigger: any Windows or macOS build. Fix: add `filter {}` after `pic "On"`, as the ImGUI project does (`:108`).
Worse than the board's "Windows build is untested". More problems may follow once it links.

**2. No third-party notices or licences ship** (confirmed) · S
The only licence in the repo root is Echelon's MIT. The output folder has none at all
(`EchelonEditor/premake5.lua:52-61`), yet it ships Slang (and its glslang/SPIRV-Tools libraries), Open Sans
(Apache-2.0, per the font's name table; no licence file even in the source tree), and statically links GLFW,
ImGui, yaml-cpp, EnTT, glm, spdlog, stduuid, tinyobjloader, stb, nfd, glad.
`DefaultProject/Assets/Images/1.jpg` (a photograph) and the editor icons have no recorded source or licence:
check you may redistribute them.
Fix: `THIRD_PARTY_NOTICES` plus a font licence, copied next to the editor by postbuild.

**3. A copied editor folder does not start on Linux** (confirmed with `readelf`) · S · *blocker if binaries ship*
The board's SHIP-1 line is about standalone games, but the editor folder is affected too: `EchelonEditor` has
`RUNPATH $ORIGIN/../Echelon` and no `$ORIGIN`, so a zipped editor fails on another machine.
Fix: add `-Wl,-rpath,'$$ORIGIN'` to the application's link (plugins use the already loaded library).

## Should fix

**4. A trailing slash on a new project folder aborts the editor** (confirmed; not reproduced) · S
`Echelon/Project/Project.cpp:213-235`: `fs::absolute("x/")` keeps the slash, so `filename()` is empty. The
project is named `DefaultProject` instead of `x`, and its root keeps the slash, so
`ContentBrowserPanel.hpp:131` calls `SmallButton("")`. ImGui asserts on an empty ID at a window root
(`Vendor/ImGUI/imgui.cpp:12237`), and asserts are on in Release (finding 7).
Trigger: `./EchelonEditor ~/Games/MyGame/` (what shell tab-completion types) on an empty or new folder; also `./`.
It aborts once, when the Content Browser is drawn. The next launch loads the created `.ehproj` through
`parent_path()` (no slash) and opens normally, but the wrong project name stays.
Fix: `path = fs::absolute(requested).lexically_normal()`, drop a trailing separator; label fallback in the browser.

**5. No OpenGL version check or context request** (missing check confirmed; crash suspected) · S
`Platform/Backends/GLFW/GLFWWindow.cpp:44` sets no version or profile hints; `OpenGLGraphicsAPI.cpp:47-66` logs
the version and carries on. `OpenGLShader.cpp:74` calls `glSpecializeShader` (4.6) unguarded.
Trigger: an older GPU, a VM, or any driver below 4.6: likely a segfault at the first shader, with no message.
Fix: `InitGlad` returns false below 4.6 with that reason; `Application` already turns this into
"Startup failed", exit 1. (Do not switch to a core profile as part of this: it could change rendering.)

**6. macOS is advertised but cannot work** (confirmed) · S (docs)
`scripts/build.sh:55` prefers `Vendor/premake5` whenever executable; it is a tracked Linux binary (mode 100755),
so the build stops there although `README.md:78` says the system premake is used. Past that: finding 1, and
macOS stops at OpenGL 4.1 while the engine needs 4.6.
Fix: drop macOS from README and the guide (or mark unsupported). Mark Windows "untested / broken" until 1 is verified.

**7. Release and Dist keep asserts on** (confirmed: no `NDEBUG` in any makefile; assert text is in the Release lib) · S
`premake5.lua:136-150`. An ImGui, EnTT or glm assert aborts a user's editor and loses unsaved work.
Fix: `defines { "NDEBUG" }` for Release and Dist. Keep them on in Debug. Check no `assert()` has a side effect.

**8. Any exception during a frame kills the editor, unsaved work and all** (confirmed) · S
`Application/EntryPoint.cpp:31`: only startup is inside `try`. One source: the throwing `fs::exists` in
`ContentBrowserPanel.hpp:87` (+ New in a folder you may not stat); `bad_alloc` is another.
Fix: catch around `Run()` and at least save the scene to a recovery file (never over the original).

**9. `.fbx` and `.gltf` look supported but are not** (confirmed) · S
`ContentBrowserPanel.hpp:249,330` labels them MESH and allows drag; `InspectorPanel.hpp:453` lists them in the
mesh picker. Only the OBJ importer is registered.
Trigger: drop a `.gltf` on the viewport: an entity appears with nothing to see. Fix: offer `.obj` only.

**10. Ctrl+S overwrites a scene that changed on disk** (confirmed) · S
`Project/Project.cpp:381-408` writes unconditionally; scenes are not hot-reloaded (`AssetManager.cpp`, `ImportAsset`).
Trigger: `git pull` or a hand edit while the editor is open, then Ctrl+S or "Save & Exit": those changes are gone.
Fix: remember the file's write time on load/save; if it differs, back the file up (`BackupFile` exists) and say so.

**11. New Project defaults into the build folder** (confirmed) · S
`ProjectManager.hpp:358-360` uses the current project's parent. From the sample project that is
`bin/<config>/EchelonEditor/`, which is gitignored and gone after `rm -rf bin` or a fresh checkout.
Fix: default to the home folder when the current project is inside the executable's folder.

**12. The editor renders as fast as the GPU allows** (confirmed) · S
`EditorLayer.hpp:75` turns VSync off and `Application::Run` has no frame cap: a full GPU and loud fans on an
idle scene. Fix: VSync on by default (the `vsync` console command still turns it off).

**13. Any argument creates a project** (confirmed) · S
`Application/Application.cpp:230-232`. `./EchelonEditor --help` or `--version` makes a folder of that name with a
project in it. Fix: handle the two flags; refuse other arguments starting with `-`.

**14. There is no version number** (confirmed: no version string, no git tag, none in saved files) · S
Users cannot say what they run, and a later format change cannot tell old scene, project or material files apart.
Unknown keys and components are dropped on the next save, so a newer scene opened in an older build loses data.
Fix: one version constant (log, window title, `--version`), a tag, and `Version:` in the files now.

**15. README is not enough for a fresh clone** (confirmed) · S
`README.md:37` has `<repo-url>`; no section says how to run the editor (run it from its own folder, or the sample
project is not found); no OpenGL 4.6 requirement; no platform status; output layout lists `Renderers` twice.
It also lists Visual Studio 2022 as enough, while `build.bat` only generates gmake files and runs `make`.

## Nice

**16. A dropped model should get `DefaultMaterial`** (confirmed) · S
`EditorLayer.hpp:463-477` gives the new Material component an empty source unless a same-named `.ehmaterial`
sits beside the mesh. Pink for an empty material is intended (recorded decision); but a first-time user who just
drops a model sees pink and takes it for an error. Fix: default the source to `DefaultMaterial` on drop.

**17. `build.bat` reports success after a failed build** (confirmed) · S
`scripts/build.bat:45-62`: premake and `make` results are ignored; "Build complete!", exit 0.

**18. The shipped folder carries whatever the developer left in it** (confirmed) · S
`EchelonEditor/premake5.lua` seeds `DefaultProject` and `imgui.ini` only if absent, and logs and
`profile_*.json` (up to about 100 MB each, on in Release, `premake5.lua:138`) are written there.
"Copy the folder" ships all of it, and `build.sh` has no `--dist` option. Fix: a package step from a clean folder.

**19. No Save Scene As or New Scene in the UI** (confirmed) · S
The board's EDIT-3 covers New and Open only. Today a second scene needs copying files by hand, though
`Project::SaveSceneAs` (`Project.cpp:410`) already exists.

**20. Risky editor code with no test** (confirmed: no reference in `EchelonTests/`) · M
`EditorLayer` save/discard/switch prompts and `DeepCopyScene` (a new component is silently missing in Play);
`ProjectManager::CreateProject`/`Validate` (must restore the active project); `RecentProjects`; `LoadOrCreate`
with a trailing slash or `.`. Core load/save is well covered.

## CI
There is no `.github`; already on the board as CI-1 (P2). Findings 1 and 17 argue for raising it: a Windows job
would have caught finding 1.

## Opening an untrusted project (verdict: reasonable, the known holes remain)
Read and found in place: the start scene and asset paths are confined to the project (linked `.ehscene` files
allowed); symlinked `.meta` files are refused; image size is capped; `Renderer:` only selects an installed folder,
so a project cannot load its own native library. The remaining holes are the board's SEC-1 cards. This is a
reading of those checks, not an attack test; shaders from a project still run on the GPU.

## Not checked
Nothing was reproduced at runtime; Dist was only syntax-checked, not linked. Not read, or only searched:
`RenderPipelineImporter.cpp`, `MaterialTemplateImporter.cpp`, most of `ECS/Components.hpp`, Slang `#include`
escape (on board), a real fresh clone, renderer and graphics back-end internals.
