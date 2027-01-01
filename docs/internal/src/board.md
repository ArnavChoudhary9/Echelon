# Board

*Last reviewed: 2027-01-01: v0.2.1 planned.*

**Next: v0.2.1, input, console and gizmos ([plan](plans/v0.2.1.md)):** INPUT-1, CON-1 and GIZMO-1. Then v0.2.2: PREFAB-1 and RUN-5; v0.2.3: SHIP-1 and SCENE-1.

**P0** user-reported bug · **P1** next · **P2** after that · **P3** later.
Size: **S** hours, **M** a few days, **L** a week or more (rough).
"Needs" lists hard dependencies only; the graph is drawn from it.
*(suggested)* marks cards nobody asked for yet.

## 🎯 Priority queue

| ID | P | Size | Card | Needs | Main files |
| -- | - | ---- | ---- | ----- | ---------- |
| CON-1 | P1 | S | **v0.2.1 Readable console:** grey timestamps on the right, icons and colours, lines between entries, source of each, a details area ([plan](plans/v0.2.1.md)) | RUN-2 | `Echelon/Logger/`, `ConsolePanel.hpp` |
| INPUT-1 | P1 | M | **v0.2.1 Input system:** keyboard, mouse and gamepads, named actions, an editor panel ([plan](plans/v0.2.1.md)) | RUN-2 | `Platform/Input.hpp`, script API |
| GIZMO-1 | P1 | M–L | **v0.2.1 Gizmos:** move, rotate and scale in the viewport; icons and shapes for lights and cameras. Editor only ([plan](plans/v0.2.1.md)) | — | viewport, `EditorLayer.hpp` |
| SHIP-1 | P1 | L | **v0.2.3 Game build:** pack a project into a folder that runs without the editor ([plan](plans/v0.2.3.md)) | RUN-2 | build tooling, `Asset/`, runner |
| SCENE-1 | P1 | M | **v0.2.3 Scene switching** from scripts ([plan](plans/v0.2.3.md)) | RUN-2 | `Scene/`, `Script/` |
| REN-1 | P1 | M–L | **Emissive surfaces light nearby objects,** staying PBR. Suggested: screen-space GI as a compute pass | — | `Renderers/Ray/`, `RendererBase/` |
| PREFAB-1 | P2 | M | **v0.2.2 Prefabs:** save an entity tree as an asset; scripts spawn it | RUN-2 | `Scene/`, `Asset/` |
| RUN-5 | P2 | M | **v0.2.2 Coroutines** in scripts, plus whatever v0.2.0 leaves unfinished | RUN-2 | scripting module |
| CLEAN-1 | P2 | M | **v0.2.2 Whole-codebase cleanup**, a release gate ([plan](plans/v0.2.2.md)) | RUN-2 | everything |
| SEC-2 | P2 | M | **v0.2.2 Script hardening:** a script can still crash or hang the editor (no compile time limit, no memory cap, AngelScript bugs; report them upstream) | RUN-2 | `Echelon/Script/` |
| REN-2 | P2 | L | **Ray tracing renderer** (path tracing), separate from the PBR one. Start in OpenGL compute | — | new folder in `Renderers/` |
| EDIT-1 | P2 | M | **Unsaved-change tracking, then undo/redo:** prompts appear only when something changed | — | `EditorLayer.hpp`, `InspectorPanel.hpp`, `HierarchyPanel.hpp` |
| TEST-1 | P2 | M | *(suggested)* Screenshot comparison test, so renderer changes are checked. Do before REN-1 if possible | — | `EchelonTests/` |
| EDIT-2 | P3 | M | Multi-select, `Delete` key | EDIT-1 | viewport, hierarchy |
| RUN-3 | P3 | L | Physics (Bullet / PhysX) | RUN-1 | new module |
| RUN-4 | P3 | M | Audio (OpenAL / FMOD) | RUN-1 | new module |
| GFX-1 | P3 | L | Vulkan back end (only OpenGL exists). Needed for hardware ray tracing, not for compute | — | `Platform/Backends/` |

## 🐞 Bugs, security and polish

**Found during v0.2.1**
- *v0.2.2:* scale handles misbehave through a perspective camera lined up with the entity, where the plane ImGuizmo intersects for an axis holds the camera (`GetScaleType`, `HandleScale`). Level in height, off to one side: an X drag barely scales (1.02 instead of 1.7) and Y can't be grabbed. Dead centre: a drag from empty viewport scales X (and clicks there pick nothing). Same x, higher or lower: X can't be grabbed. Uniform scale (the centre) works; a click alone no longer changes anything
- *v0.2.2:* deleting an entity reorders the other rows in the Hierarchy (it follows the registry's order, not creation order; the saved file keeps its order)
- *v0.2.2:* Toon lights a spot inside out when the inner angle is above the outer one (typed into the Inspector or from a file): `smoothstep` runs backwards, lighting everything outside the inner angle. Equal angles divide by zero there (found by reading `Toon.slang`; Ray gives a hard edge)
- *v0.2.2:* lights ignore the transform's Z rotation (`UploadLights`, Compute), so the Z ring, or turning a downward light about world Z, does nothing to where it shines
- *v0.2.2:* the Console shows Japanese and other CJK text as `???`: the UI font has no such glyphs (copying gives the right text)
- *v0.2.2:* the Console tooltip of a very long message covers the whole window height
- *v0.2.2:* a key held while switching away from the window and back may read as a second press on X11, or as up on Wayland (found by reading GLFW, not run)
- *v0.2.2:* an asset file replaced by a link out of the project while it is loaded is followed on hot reload: `ReloadAsset` does not check the path again (all asset types; a link moved over `Input.ehinput` was followed in a test)

**Found during v0.2.0**
- *v0.2.2:* with no usable state directory (`HOME` and `XDG_STATE_HOME` unset) logs are written into the current folder, which may be the project (`OS::GetUserStateDir`)
- *v0.2.3:* the runner shows an empty window and exits 0 when the project's renderer is missing; it should fail
- *v0.2.2:* any asset reload, a script save included, seems to recompile the render pass graph (not confirmed)
- *v0.2.2:* opening a script waits for `xdg-mime` on the UI thread, so a hung helper freezes the editor (`LinuxOS.cpp`; found by reading)
- *v0.2.2:* editing a field whose type changed replaces the old saved value without saying one existed (found by reading)
- *v0.2.2:* tests fail when `TMPDIR` contains `..` (seen once, not diagnosed; probably path handling)
- *v0.2.2:* a mistyped project path on the command line creates a new project there instead of reporting it (`Application::InitializeProject`; found by reading)
- *v0.2.2:* `OS::OpenInTextEditor` fails without a log line when `pipe2` fails, though `OS.hpp` says failures are logged (found by reading)

**v0.1.1 leftovers (P3)**
- Emissive surfaces light only themselves (REN-1)
- With two editors open, one can be offered, and discard, the other's restored recovery file
- Old `.kept` and stale recovery folders are never cleaned up
- A linked `.ehproj`'s renderer cannot be changed
- Images above about 20 megapixels (most 24 MP photos) show the plain icon instead of a preview
- A file replaced by one of the same size and modification time keeps its old preview
- Preview textures are not freed until shutdown
- Long material names are cut off in the Content Browser
- A project shader used by the Basic pipeline has to gamma-encode its own output
- A restart (renderer switch, New or Open Project) drops the AppImage flag `--appimage-extract-and-run`; `APPIMAGE_EXTRACT_AND_RUN=1` should survive it (untested)
- Under Toon the sample project logs that `Bloom.slang` was not found

**CON-2: console extras (P3, after CON-1)**
- Jump to source: double-click an entry with a `File` to open it in an external editor
- Past 5000 lines, a scrolled-up view slides (`ConsolePanel.hpp` `PollLog()`)
- Two open editors overwrite each other's command history (`ConsoleHistory.hpp`)

**EDIT-3: editor polish (P3)**
- Save Scene As in the menu (`Project::SaveSceneAs` already exists)
- New Scene / Open Scene menu items (today: drag `.ehscene` into the viewport)
- Startup project hub when launched without a project
- `imgui.ini`, logs and `./DefaultProject` resolve against the current folder
- Closing the window over the New Project dialog discards what was typed
- Inspector Transform Z field is cut off when the panel is narrow

**ASSET-1: import quality (P3)**
- `.mtl` files ignored
- Texture colour space is guessed from the file name; needs a per-asset `.meta` override
- Some concave polygons are triangulated badly (vendored tinyobjloader)

**REN-3: rendering extras (P3)**
- More than one shadow caster per light type
- Draw the sky as the background (IBL sky is lighting-only)
- The baked sky light always uses the default sun direction: `PrecomputeIBL` runs in `Init`, before any scene is drawn. Fixing it changes how existing scenes look
- Instancing
- Overlay passes that draw in front of everything: after an MSAA `$backbuffer` pass when they have an extra colour output (depth is never resolved), and after a `$backbuffer` pass that reads the scene's depth, e.g. fog (`RenderPassGraph::CreateFramebuffers` only looks at the previous pass)

**REN-4: renderer and compute loose ends (P3)**
- New Project preselects a renderer that is installed but broken (found by reading)
- A list or map as `.ehproj` `Renderer:` is ignored without a message
- A malformed template logs an error on every Inspector frame
- `premake5 clean` aside, changing `--renderers` needs the editor's objects cleaned, or the old default stays
- An outside renderer path containing a space fails to compile (`-fmacro-prefix-map` is unquoted)
- Compute: a storage texture's format is not checked against the shader
- Editing only an imported module (`Ray.slang`, `Base.slang`) does not reload the shaders that import it
- Fullscreen passes get no `g_Frame`, `g_Lights` or renderer inputs (compute passes that import `Base`/`Ray` are now refused); `BeforePasses` can't see the camera or output size
- A refused compute pass is logged again after any asset save; the guide says "once"
- An `RWTexture` input without `storage: true` gets an error that doesn't suggest the flag
- A pipeline input at a binding the shader doesn't declare is silently ignored
- `ComputeShader` doesn't log a failure again after it has recovered once
- Descriptor sets are cached, so a replaced pass input keeps the old one until a reload (found by reading)
- `TimeParams` is always zero
- The Compute renderer's `Trace.slang` does not hot reload
- `premake5 clean` leaves the Makefile of a renderer that is no longer in `--renderers`
- A renderer with no default material (Compute) logs errors when a scene names `DefaultMaterial`
- Stale comments in `BaseRenderer.cpp` (`import Echelon`, vertex-buffer-less fullscreen pass)

**PERF-1: large scenes (P3)**
- 10k idle mesh entities take about 105 ms per frame in Release; the asset lookup is only 0.02 ms of it
- Deleting a root with 10k descendants takes 7–10 s in Debug (`FindEntityByUUID` is a linear search). *(suggested)* a UUID→entity map, which undo and scripts would also use

**SHIP-1: standalone games (v0.2.3)**
- A copied output folder does not start on Linux: `libEchelon.so` is found through `../Echelon`, so the folder alone fails, against what "Shipping a build" says

**PLAT-1: Windows and macOS (P3, needs those machines)**
- Windows build is untested
- Windows watcher reuses a pending buffer and breaks above 63 folders (found by reading)
- macOS: a file stops hot-reloading after an atomic save, which the engine's saves use (found by reading)
- Windows/macOS `GetUserConfigDir` and `Relaunch` are stubs
- Visual Studio builds log full file paths ([why](notes/build.md#__file__-is-trimmed-to-repo-relative-paths))

**TIDY-1: small cleanups (P3)**
- The Console cuts long lines at the panel's width; the full text needs hovering or "Copy line"
- A file that was missing when it was first loaded is not watched: creating it only helps after another asset reloads
- `EventBus::Get()` is one object in the app and another in a renderer plugin, though its comment says process-wide. Nothing uses it from a plugin yet
- Basic pipeline is defined twice (`Project.cpp` and `Basic.ehpipeline`)
- `RenderPassGraph::IsValid()` is unused and out of date
- Commit `.meta` files for `DefaultProject` assets
- CVars: a typed registry (`r.vsync 0`) usable from code and scripts, saved per project

**Known limits (fix when they bite)**
- Linux: a folder renamed away and recreated is no longer watched
- An entity with zero scale can't be reparented or unparented
- An asset copied with `cp -p` while the editor is closed can take the original's handle
- A power cut right after a save can still lose it (no `fsync`)
- Mesa segfaults linking a shader with a very large vertex output (driver)

## 🕸️ Dependency graph

```text
RUN-1 ─┬─► RUN-2 ─┬─► CON-1 ──► CON-2
       ├─► RUN-3  ├─► INPUT-1
       └─► RUN-4  ├─► PREFAB-1
                  ├─► RUN-5
                  ├─► CLEAN-1
                  ├─► SCENE-1
                  └─► SHIP-1
EDIT-1 ──► EDIT-2
GIZMO-1, REN-1, REN-2, GFX-1, TEST-1: no blockers
```

## ❓ Needs a decision

- Drop "build system overhaul"? premake was kept on 2026-08-25
- Drop "RefCount / GC toggle" (PRD Phase 4)? No current need for it

## 🔍 Docs needing verification

- *(none)*

## 🚧 In Progress

- *(none)*

## ✅ Done

- **2027-01-01 v0.2.0 released** (runtime and scripting): RUN-1 play runtime and `EchelonRunner`; RUN-2 AngelScript
  components, Inspector fields, hot reload, sample and guide ([plan](plans/v0.2.0.md))
- **2026-12-30 v0.1.1 released** (hardening):
  - REL-1 to REL-17, MAT-1, SEC-1, CI-1
  - AppImage for Linux; CI builds it and runs the tests on every push
  - New file-type icons, cached image and material previews, five editor themes
  - Play shows the scene as authored (the demo spin is gone)
- [Release review](reviews/release-2026-12-28.md) that the REL cards came from

- **2026-12-28 v0.1.0 released** (`dev` and `main`), licence changed from MIT to AGPL-3.0. REL cards below are known issues in it
- **2026-12-28 ARCH-2 phases 4–6** (in v0.1.0):
  - `RendererBase/` holds what renderers share; Ray keeps only PBR, shadows, IBL, bloom and tonemap
  - Renderers live in `Renderers/`: Ray, Toon (on the base) and Compute (compute shaders only)
  - Guide page "Writing a renderer"

- **2026-12-28 ARCH-2 phase 3 and the compute helper** (in v0.1.0):
  - Renderers install into `Renderers/<Name>/`; a project remembers its renderer; File > Renderer switches by restart
  - Materials belong to a renderer (`Renderer:` key); another renderer's draws pink and is left untouched
  - PBR left the engine
  - `ComputeShader`: compute without a renderer, with buffer readback

- **2026-12-28 ARCH-2 phases 1 and 2** (in v0.1.0):
  - The engine owns the GPU device and the output picture; a renderer is four functions and never sees the window
  - One renderer per run, chosen at startup; plugins built for another interface version are refused
  - The editor runs without a renderer and says why in the viewport
  - The engine finds each entity's mesh and material; picking is answered by the renderer, on demand
  - `--renderers=A,B` builds several renderers, a plugin's build file is one line, `make -j` is safe
- **2026-12-27 ARCH-1 module review:** findings are in the [renderer boundary plan](plans/renderer-boundary.md#what-is-wrong-today)
- **2026-12-22 tests, bug and security fixes** (tested by the user, merged into `dev` and `main`):
  - `EchelonTests` (doctest): console, logs, projects, scenes, pipelines, OBJ import and each fix below
  - Saves are atomic; unreadable scenes and projects are backed up, never overwritten; bad projects no longer crash startup
  - Asset and start-scene paths stay inside the project (linked `.ehscene` allowed); image and pipeline sizes capped; Slang download hash-checked
  - Scene hierarchy validated; OBJ normals computed; renderer and editor crash fixes; prompt on scene drop; window opens at 1920×1080

- **2026-12-22 debug console** (tested by the user, merged into `dev` and `main`; [plan](plans/debug-console.md), [notes](notes/editor.md#debug-console)):
  - `feat/log-capture`: `LogBuffer` ring buffer + spdlog sink; `ECHELON_LOG_*` record `file:line`; Ray logs through its own `RAY` logger
  - `feat/console-commands`: `Console` command registry (tokenizer, completion, script fallback, `Print` for replies); built-ins `help`, `log_level`, `vsync`, `renderer`, `stats`
  - `feat/console-panel`: Console tab beside the Content Browser: level/source/search filters, collapse, copy, unseen counts, `clear`, saved command history
  - `feat/console-errors`: project-manager errors go to the Console or inline in the New Project dialog; `MessageModal` removed
  - `docs/console`: Console page in the User Guide, internals notes, AngelScript as the planned scripting language

- **2026-12-21 project manager** (merged into `dev`):
  - `feat/platform-dialogs`: `Platform/FileDialog` (pick folder / open / save) on nativefiledialog-extended (portal backend, vendored D-Bus headers, no -devel package); `Platform/OS` (user config dir, relaunch after clean shutdown)
  - `feat/pipeline-presets`: None/Basic/HDR templates shipped beside the exe; `Project::Create(dir, name, template)`; zero-pass pipelines render black instead of silently falling back
  - `feat/project-manager-ui`: File → New Project / Open Project / Open Recent, switch = save prompt + relaunch

- **2026-12-21 bug-fix batch** (branches merged into `dev`):
  - `fix/empty-scene`: camera-less scenes are no longer filled with demo entities; empty scenes are fine
  - `fix/play-no-camera`: Play Mode without a Primary camera shows a black viewport + hint
  - `fix/missing-material-pink`: meshes with no/empty material render pink (was the Flat normal-colour shader)
  - `fix/ui-clear`: ImGui only clears FBO 0 when the scene renders offscreen, so standalone apps keep their image (verified with a throwaway app)
  - `feat/basic-pipeline`: new projects get a bare `Pipelines/Forward.ehpipeline`; a missing pipeline logs INFO, not ERROR
  - README `gmake2` → `gmake`

- Core: application loop, layer/overlay stack, input events, any-type `EventBus`, logging (spdlog sinks), Chrome-trace instrumentation
- Platform: GLFW window + input, OS-native file watcher (Linux/Windows/macOS/generic)
- Graphics HAL: device, buffers, textures (2D/cube/array), framebuffers (MSAA + resolve, cube-face attach, integer targets + readback), pipelines, compute
- ECS: EnTT scenes; ID/Tag/Transform/Relationship/Mesh/Material/Camera/Light components; **hierarchical (local) transforms**
- Projects: `.ehproj`, start scene, self-healing create/recover
- Assets: UUID handles + `.meta`, hot reload, importers for OBJ, images (stb), Slang shaders (reflection), materials, material templates, render pipelines, scenes
- Ray renderer plugin: PBR (Cook-Torrance), shadows (dir/spot 2D + point cube, PCF), IBL (procedural sky → irradiance/prefilter/BRDF LUT), bloom, ACES tonemap, 4× MSAA, transparency sorting, draw-list batching
- Data-driven pass graph (`.ehpipeline`): graphics/fullscreen/compute passes, topological ordering
- Renderer plugins: one per run, loaded at startup, with a built-in virtual renderer when none can be used
- Editor: docking UI, offscreen viewport, GPU picking, hierarchy (drag reparent), inspector (schema-driven material editing), content browser (drag & drop, create material/template), toolbar (play/pause/stop/restart/step), stats, save-on-exit modal
- Build: premake workspace, `scripts/build.sh|bat`, per-OS Slang SDK fetch (`scripts/setup.py`), glob-driven post-build copies
- Docs: User Guide + this Internals book (mdBook)
