# Board

*Last reviewed: 2026-12-28: release hardening comes next.*

**P0** user-reported bug · **P1** next · **P2** after that · **P3** later.
Size: **S** hours, **M** a few days, **L** a week or more (rough).
"Needs" lists hard dependencies only; the graph is drawn from it.
*(suggested)* marks cards nobody asked for yet.

## 🎯 Priority queue

| ID | P | Size | Card | Needs | Main files |
| -- | - | ---- | ---- | ----- | ---------- |
| ARCH-2 | P0 | S | **Renderer boundary:** built; waiting for the user's test and merge ([plan](plans/renderer-boundary.md)) | — | `Echelon/Renderer/`, `Echelon/Asset/`, `RendererBase/`, `Renderers/`, premake |
| MAT-1 | P0 | S–M | **Material editing:** fix the emissive cards below | ARCH-2 | `InspectorPanel.hpp`, `EditorLayer.hpp`, `MaterialImporter.cpp`, `PBR.ehmaterialtype` |
| CON-1 | P1 | S | **Readable console:** a sink with a format we control, for the terminal and the Console tab | — | `Echelon/Logger/`, `ConsolePanel.hpp` |
| RUN-1 | P1 | M | **Play/Pause + gameplay runtime:** component update systems; define what Pause and Step do | MAT-1 | `EditorLayer.hpp`, `Scene/`, `ECS/` |
| RUN-2 | P1 | L | **AngelScript:** script components, hot reload, console output, REPL, script commands | RUN-1 | new scripting module, `Components.hpp`, `InspectorPanel.hpp` |
| REN-1 | P1 | M–L | **Emissive surfaces light nearby objects,** staying PBR. Suggested: screen-space GI as a compute pass | MAT-1 | `Renderers/Ray/`, `RendererBase/` |
| REN-2 | P2 | L | **Ray tracing renderer** (path tracing), separate from the PBR one. Start in OpenGL compute | ARCH-2 | new folder in `Renderers/` |
| EDIT-1 | P2 | M | **Unsaved-change tracking, then undo/redo:** prompts appear only when something changed | MAT-1 | `EditorLayer.hpp`, `InspectorPanel.hpp`, `HierarchyPanel.hpp` |
| SEC-1 | P2 | S–M | **Security:** the three cards below | — | see below |
| CI-1 | P1 | S | *(suggested)* GitHub Actions: build and run `EchelonTests` on every push | — | `.github/` |
| TEST-1 | P2 | M | *(suggested)* Screenshot comparison test, so renderer changes are checked. Do before REN-1 if possible | — | `EchelonTests/` |
| EDIT-2 | P3 | M | Transform gizmos, multi-select, `Delete` key | EDIT-1 | viewport, hierarchy |
| RUN-3 | P3 | L | Physics (Bullet / PhysX) | RUN-1 | new module |
| RUN-4 | P3 | M | Audio (OpenAL / FMOD) | RUN-1 | new module |
| GFX-1 | P3 | L | Vulkan back end (only OpenGL exists). Needed for hardware ray tracing, not for compute | ARCH-2 | `Platform/Backends/` |
| SHIP-1 | P3 | L | Shipping build: pack and compress assets, using each project's `Builds/` and `Resources/` folders | RUN-2 | tooling |

## 🚦 Release hardening (source-only, Linux-only)

From the [release review](reviews/release-2026-12-28.md), 2026-12-28. REL-1 to REL-7, REL-16 and MAT-1 come before the release.

| ID | P | Size | Card | Main files |
| -- | - | ---- | ---- | ---------- |
| REL-1 | P0 | S | Check for OpenGL 4.6 and say so instead of crashing | `GLFWWindow.cpp`, `OpenGLGraphicsAPI.cpp` |
| REL-2 | P0 | S | Don't lose work on a crash: catch around `Run()`, `NDEBUG` in Release, `RendererLoader::ExecutableDir` throwing after a rebuild | `EntryPoint.cpp`, `premake5.lua`, `RendererLoader.cpp` |
| REL-3 | P0 | S | Entry-point `uniform` in a project compute shader aborts the editor on AMD (upload happens before the helper can refuse) | `AssetManager.cpp`, `ComputeShader.cpp` |
| REL-4 | P0 | S | Trailing slash on a new project path; `--help` creates a project | `Project.cpp`, `Application.cpp` |
| REL-5 | P0 | M | A broken project shader is recompiled per object on every draw-list rebuild | `MaterialCache.cpp`, `AssetManager.cpp` |
| REL-6 | P0 | S | Third-party notices and font licence; record where `1.jpg` and the icons come from | repo root |
| REL-7 | P0 | S | README and guide: Linux only, OpenGL 4.6, run steps, drop macOS | `README.md`, `docs/guide/` |
| REL-16 | P0 | S | Build from a fresh clone using only the README; an interrupted Slang setup counts as installed | `scripts/`, `README.md` |
| REL-8 | P1 | S | Basic pipeline shows un-gamma'd PBR | `PBR.slang`, `Basic.ehpipeline` |
| REL-9 | P1 | S | Ctrl+S overwrites a scene changed on disk | `Project.cpp` |
| REL-10 | P1 | S | Profile trace written every frame in Release; VSync off, no frame cap | `premake5.lua`, `EditorLayer.hpp` |
| REL-11 | P1 | S | Version number, and `Version:` in saved files | engine, importers |
| REL-12 | P1 | S | Unknown `format:`/`type:` in a pipeline is silently replaced; incomplete framebuffer not reported | `RenderPipelineImporter.cpp`, `OpenGLFramebuffer.cpp` |
| REL-13 | P1 | M | Directional shadow bounds assume unit-sized meshes | `RayRenderer.cpp` |
| REL-14 | P2 | S | `.fbx`/`.gltf` offered but unsupported; dropped model is pink; New Project defaults into `bin/` | `ContentBrowserPanel.hpp`, `EditorLayer.hpp`, `ProjectManager.hpp` |
| REL-15 | P2 | S | Cube-map seams; normal map without UVs; alpha makes the viewport see-through | `RayRenderer.cpp`, `PBR.slang` |
| REL-17 | P3 | M | Smaller audit findings: [renderer](reviews/audit-renderer.md) 10, 12–18, 20; [editor](reviews/audit-editor.md) 18 (packaging), 20 (untested code) | — |

## 🐞 Bugs, security and polish

**MAT-1: material editing**
- Emissive materials do nothing beyond their own glow and bloom (user report). Lighting others is REN-1; check also that `u_Emissive` is multiplied by the `Emissive` colour (default black) and needs `UseEmissiveMap`
- Emissive override is lost: set it, save, and it resets (user report). Suspected, not reproduced: Ctrl+S saves only the scene, materials need **Save Material**
- Unsaved material edits are lost on exit; the prompt only covers the scene
- Materials are shared assets, so edits made during Play survive Stop
- Old card "fixing material": folded in here

**SEC-1: security**
- A project's `.slang` can probably `#include`/`import` files outside the project (`ShaderImporter.cpp`, not tested)
- A project can link to a `.ehscene` elsewhere on disk, then open and save over it (`Project.cpp` `IsScenePathAllowed`; cost of allowing linked scene folders)
- Breadcrumb `..` in a linked `Scenes/` folder browses outside the project (`ContentBrowserPanel.hpp`)
- A refused huge PNG still peaks near 1 GB; no total cap across many large textures (`TextureImporter.cpp`)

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

**SHIP-1: standalone games (P3, planned later by the user)**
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
ARCH-2 (your test + merge) ─► REL-1..4 ─► MAT-1, REL-5 ─► CI-1, REL-16, REL-6, REL-7, REL-11 ─► release

After the release:  MAT-1 ─┬─► RUN-1 ─┬─► RUN-2 ──► SHIP-1
                           │          ├─► RUN-3
                           │          └─► RUN-4
                           ├─► EDIT-1 ──► EDIT-2
                           └─► REN-1
                    REN-2, GFX-1, CON-1 (► CON-2), TEST-1: no blockers
```

## 🔀 Suggested parallel plan

One lane owns each file at a time; `EditorLayer.hpp`, `Application.cpp`, `AssetManager.cpp` and `premake5.lua` are where
lanes collide. Two or three lanes at most, since builds run one at a time.

| Wave | Engine lane | Editor lane | Release lane |
| ---- | ----------- | ----------- | ------------ |
| 1 | REL-1, REL-3 | REL-4 | REL-6, REL-7 |
| 2 | REL-2 | MAT-1 | CI-1, REL-16 |
| 3 | REL-5 | REL-9 | REL-11 |
| 4 | REL-8, REL-12 | REL-14 | REL-10 |
| 5 | REL-13, REL-15 | — | tag the release |

## ❓ Needs a decision

- "Material override": editing the shared `.ehmaterial` (what exists), or per-entity overrides (a new feature)?
- Drop "build system overhaul"? premake was kept on 2026-08-25
- Drop "RefCount / GC toggle" (PRD Phase 4)? No current need for it

## 🔍 Docs needing verification

- *(none)*

## 🚧 In Progress

- **ARCH-2 renderer boundary:** all six phases are on `pre-dev`, waiting for the user's test and the merge into `dev`

## ✅ Done

- **2026-12-28 ARCH-2 phases 4–6** (on `pre-dev`, not in `dev` yet):
  - `RendererBase/` holds what renderers share; Ray keeps only PBR, shadows, IBL, bloom and tonemap
  - Renderers live in `Renderers/`: Ray, Toon (on the base) and Compute (compute shaders only)
  - Guide page "Writing a renderer"

- **2026-12-28 ARCH-2 phase 3 and the compute helper** (on `pre-dev`, not in `dev` yet):
  - Renderers install into `Renderers/<Name>/`; a project remembers its renderer; File > Renderer switches by restart
  - Materials belong to a renderer (`Renderer:` key); another renderer's draws pink and is left untouched
  - PBR left the engine
  - `ComputeShader`: compute without a renderer, with buffer readback

- **2026-12-28 ARCH-2 phases 1 and 2** (on `pre-dev`, not in `dev` yet):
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
