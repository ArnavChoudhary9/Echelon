# Board

*Last reviewed: 2026-12-22, after the debug console was merged into `dev` and `main`.*

Move cards between columns as work progresses. Keep each card to one line;
link to a note or file when more context is needed.

## 🐞 Bugs / Known Issues

| Card | Where | Notes |
| ---- | ----- | ----- |
| Play Mode spins every mesh except one tagged `Ground` | `EchelonEditor/EditorLayer.hpp` `OnUpdate()` | Placeholder; replace when a gameplay runtime exists |
| OBJ meshes without normals get `(0,0,1)` for every vertex | `Asset/Importers/OBJ/OBJImporter.cpp` | Should compute face/smooth normals |
| `.mtl` files ignored | OBJ importer | Was "`.obj and .mtl`" in the old TODO |
| Texture colour space chosen by file-name heuristic only | `Asset/Importers/Texture/TextureImporter.cpp` | Needs a per-asset `.meta` override |
| **HIGH** A start scene that fails to load is replaced by an empty one; saving overwrites the original | `Application.cpp`, `Project.cpp` | Back it up first |
| **HIGH, security** `StartScene` may point outside the project; saving overwrites that file | `Project.cpp` `Load()` | Refuse paths outside the root |
| **HIGH** Saves truncate the file first and never check the write; Save & Exit ignores a failed save | `SceneSerializer`, `Project`, `.meta` and material saves, `EditorLayer.hpp` | Write a temp file, check, rename |
| **HIGH, security** A pipeline declaring `editor_entityid` as RGBA32F overflows the stack on a viewport click | `OpenGLFramebuffer.cpp` `ReadPixel`, `RenderPassGraph.cpp` | Honour `outSize`; reject duplicate resources |
| **HIGH** Dropping a scene on the viewport discards unsaved changes without asking | `ViewportPanel.hpp`, `EditorLayer.hpp` | Reuse the save prompt |
| Plain-text `.ehproj`/`.ehscene`, a bare `Game.ehproj` argument, a read-only project or working folder, or a missing renderer crash startup | `Project.cpp`, `SceneSerializer.cpp`, `Application.cpp`, `EntryPoint.cpp` | Uncaught exceptions / null renderer |
| New Project then Cancel leaves the new project active | `ProjectManager.hpp` | Restore the previous one |
| **Security** Scene/material asset paths can leave the project; stray `.meta` files, also for folders | `AssetManager.cpp` `GetHandle()` | Regular file inside Assets/Shaders only |
| Copied asset + `.meta` share one handle; empty or damaged `.meta` breaks the asset | `AssetManager.cpp`, `AssetMetadata.cpp` | New handle, written back |
| **Security** Tiny images can decode to gigabytes; pipeline sizes, samples, scale, bindings and group counts are unchecked | `TextureImporter.cpp`, `RenderPipelineImporter.cpp` | Cap and range-check |
| Broken parent/child links or duplicate IDs in a scene crash on Delete | `SceneSerializer.cpp`, `Scene.cpp` | Rebuild `Children` from `Parent` |
| Unknown light type reads past an array; the unused camera projection's settings are lost | `Components.hpp` |  |
| Zero or tiny parent scale ruins the transform on reparent; every save flips entity order | `Scene.cpp`, `TransformUtils.hpp`, `SceneSerializer.cpp` |  |
| Changing a mesh in the Inspector does nothing until the scene reloads | `InspectorPanel.hpp` | Clear `RuntimeMesh` |
| Save Material can write to the old path or outside the project; material edits are lost on exit without a prompt; int parameters show wrong values | `InspectorPanel.hpp` |  |
| Closing the window while Switch Project is open makes the editor look frozen | `EditorLayer.hpp` |  |
| **Security** The Slang download has no hash check | `scripts/setup.py` | Pin SHA-256 |
| Profile files grow about 1.3 GB/hour in Debug; `premake5 clean` deletes the working DefaultProject | `Instrumentation.hpp`, `premake5.lua` |  |
| File watchers: Windows reuses a pending buffer; macOS loses a file after an atomic save; Linux loses a recreated folder; relative project paths lose reloads | `Platform/Backends/*/*FileWatcher.cpp` | Windows/macOS found by reading only |
| Renderer: same-named passes share a shader; link failures aren't pink; a pipeline broken at startup isn't retried | `RayRenderer.cpp`, `OpenGLShader.cpp` |  |

## 🔍 Docs needing verification

- *(none)*

## 📋 Backlog

**Engine**
- Use the per-project `Builds/` and `Resources/` folders (created on every project; kept on purpose for future build output / packed resources)
- AngelScript runtime: embed the engine, script components (`onStart/onUpdate/onEvent`), hot reload, Play Mode systems (PRD Phase 1, still missing)
- Script output into the console: a `Script` logger with the `LogBuffer` sink, `print()`/`log()` bindings, errors carry the script's `file:line` ([hooks](notes/editor.md#where-angelscript-plugs-in))
- Script REPL: `Console::SetFallback` runs typed lines through the AngelScript evaluator
- Scripts register commands: bind `Console::Register` for scripts
- CVars: a typed registry (`r.vsync 0`) readable from code and scripts, saved per project
- Gameplay runtime for Play Mode (component update systems)
- Physics (Bullet / PhysX)
- Audio (OpenAL / FMOD)
- Custom asset build: packing + compression for shipping
- RefCount / GC toggle (PRD Phase 4)

**Rendering**
- Compile multiple renderers in one build (today only the `--renderer` one is built)
- Vulkan back end (GraphicsAPI is ready for it; only OpenGL exists)
- More than one shadow caster per light type
- Draw the sky as the background (IBL sky is lighting-only)
- Path tracing, instancing (PRD Phase 3)
- Fix material: the old TODO card just said "fixing material". Needs a clearer description

**Editor**
- Jump to source: double-click a Console entry with a `File` to open it in an external editor (`$EDITOR`/VS Code)
- Console: once it holds 5000 lines and more arrive, a scrolled-up view slides; offset the scroll by the dropped rows (`Panels/ConsolePanel.hpp` `PollLog()`)
- Console history isn't shared safely between two open editors: each rewrites `console_history` from its own copy, so the last one to save wins (`ConsoleHistory.hpp`)
- Startup project hub (new/open/recent) when launched without a project
- New Scene / Open Scene menu items (today: drag `.ehscene` into the viewport)
- Transform gizmos in the viewport
- Undo / redo
- Multi-select
- Deleting entities with the `Delete` key

**Tooling**
- Build system overhaul. The old TODO said "new build system", but premake was kept on 2026-08-25; decide whether this card is still wanted
- Windows build verification (scripts exist, untested)
- Visual Studio builds record full, untrimmed file paths in log entries ([why](notes/build.md#__file__-is-trimmed-to-repo-relative-paths))
- Windows/macOS `OS` backends: `GetUserConfigDir` + `Relaunch` are stubs (`Platform/Backends/{Windows,MacOS}/*OS.cpp`); NFD itself already supports both
- Basic pipeline is defined twice (inline in `Project.cpp` and `Ray/Templates/Pipelines/Basic.ehpipeline`): keep in sync or dedupe
- `RenderPassGraph::IsValid()` still means "has ≥1 pass" though zero-pass pipelines are now valid; unused, fix or remove
- Automated tests (none exist): an `EchelonTests` premake project (doctest, one vendored header) on its own branch; start by making the debug console's throwaway checks permanent
- Commit `.meta` files for `DefaultProject` assets

## 🚧 In Progress

- Automated tests, OBJ normals and the audit fixes above (found by reading the code, 2026-12-22): unverified work on local branches; `pre-dev` has the `EchelonTests` scaffold and the 1920×1080 editor window

## ✅ Done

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
- Data-driven pass graph (`.ehpipeline`): graphics/fullscreen/compute passes, topological ordering, injectable auxiliary passes
- Renderer plugins: runtime load/unload/hot-swap with fallback
- Editor: docking UI, offscreen viewport, GPU picking, hierarchy (drag reparent), inspector (schema-driven material editing), content browser (drag & drop, create material/template), toolbar (play/pause/stop/restart/step), stats, save-on-exit modal
- Build: premake workspace, `scripts/build.sh|bat`, per-OS Slang SDK fetch (`scripts/setup.py`), glob-driven post-build copies
- Docs: User Guide + this Internals book (mdBook)
