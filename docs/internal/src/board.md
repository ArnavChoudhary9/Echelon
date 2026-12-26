# Board

*Last reviewed: 2026-12-26, after the user tested `pre-dev`.*

Move cards between columns as work progresses. Keep each card to one line;
link to a note or file when more context is needed.

## 🐞 Bugs / Known Issues

| Card | Where | Notes |
| ---- | ----- | ----- |
| Play Mode spins every mesh except one tagged `Ground` | `EchelonEditor/EditorLayer.hpp` `OnUpdate()` | Placeholder; replace when a gameplay runtime exists |
| `.mtl` files ignored | OBJ importer | Was "`.obj and .mtl`" in the old TODO |
| Texture colour space chosen by file-name heuristic only | `Asset/Importers/Texture/TextureImporter.cpp` | Needs a per-asset `.meta` override |
| Unsaved material edits are lost on exit; the prompt only covers the scene | `EditorLayer.hpp`, `InspectorPanel.hpp` | |
| macOS: a file stops hot-reloading after an atomic save, which the engine's own saves now use | `Platform/Backends/MacOS/MacOSFileWatcher.cpp` | Reopen on rename/delete; found by reading only |
| Windows: the watcher reuses a pending buffer and breaks above 63 folders | `Platform/Backends/Windows/WindowsFileWatcher.cpp` | Found by reading only |
| Linux: a folder renamed away and recreated is no longer watched | `LinuxFileWatcher.cpp` | |
| **Security** A project's `.slang` can probably `#include`/`import` files outside the project | `ShaderImporter.cpp` | Not tested |
| Breadcrumb `..` in a linked `Scenes/` folder browses outside the project | `ContentBrowserPanel.hpp` | |
| `imgui.ini`, logs and `./DefaultProject` resolve against the current folder, so starting elsewhere loses the layout | `Application.cpp`, `EditorLayer.hpp` | |
| Closing the window over the New Project dialog discards what was typed | `EditorLayer.hpp` | |
| Mesa segfaults linking a shader with a very large vertex output (`float4 v[100]`) | driver, via `OpenGLShader.cpp` | Seen once; not from engine changes |
| **Security** A project can link to a `.ehscene` elsewhere on disk, then open and save over it | `Project.cpp` `IsScenePathAllowed` | Cost of allowing linked scene folders |
| A refused huge PNG still peaks near 1 GB; no total cap across many large textures | `TextureImporter.cpp` | |
| Deleting a root with 10k descendants takes 7–10 s in Debug | `Scene.cpp` `FindEntityByUUID` | Linear search |
| A broken fullscreen or compute shader logs an error every frame | `RayRenderer.cpp` | |
| An entity with zero scale can't be reparented or unparented | `Scene.cpp` | Change the scale first |
| Inspector Transform Z field is cut off when the panel is narrow | `InspectorPanel.hpp` | |
| Some concave polygons are triangulated badly | vendored tinyobjloader | |
| An asset copied with `cp -p` while the editor is closed can take the original's handle | `AssetManager.cpp` | Equal timestamps |
| A power cut right after a save can still lose it | `FileUtils.cpp` `WriteFileAtomic` | No `fsync` |

| Emissive materials do nothing beyond their own glow and bloom (user report) | `Ray/Shaders/PBR.slang` | Check first: `u_Emissive` is multiplied by the `Emissive` colour (default black) and needs `UseEmissiveMap` |
| Emissive override is lost: set it, save, and it resets (user report) | `InspectorPanel.hpp`, `MaterialImporter.cpp` | Not reproduced; cause unknown |

## 🔍 Docs needing verification

- *(none)*

## 📋 Backlog

**Next up (user's list, 2026-12-26; not started)**
- Fix the two emissive bugs above
- Emissive surfaces light nearby objects: something semi-ray-traced that stays PBR, in the Ray renderer (today they only bloom)
- A separate ray tracing renderer, alongside the PBR one (needs a check of the renderer boundary first, below)
- Console sink with a format we control: today output is hard to read (terminal uses spdlog's default pattern; review the Console tab too)
- Review how interoperable the modules are, especially renderers: what a second renderer would have to implement, and what still assumes Ray or OpenGL
- Review Play/Pause. Today Play runs a deep copy of the scene, discarded on Stop; Pause only halts the placeholder spin and Step runs one frame. Materials are shared assets, so edits made during Play are not discarded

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
- Commit `.meta` files for `DefaultProject` assets

## 🚧 In Progress

*Nothing in flight. The last round (tests and audit fixes) is on `pre-dev`, tested by the user, not yet merged into `dev`.*

## ✅ Done

- **2026-12-22 tests, bug and security fixes** (on `pre-dev`, tested by the user):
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
- Data-driven pass graph (`.ehpipeline`): graphics/fullscreen/compute passes, topological ordering, injectable auxiliary passes
- Renderer plugins: runtime load/unload/hot-swap with fallback
- Editor: docking UI, offscreen viewport, GPU picking, hierarchy (drag reparent), inspector (schema-driven material editing), content browser (drag & drop, create material/template), toolbar (play/pause/stop/restart/step), stats, save-on-exit modal
- Build: premake workspace, `scripts/build.sh|bat`, per-OS Slang SDK fetch (`scripts/setup.py`), glob-driven post-build copies
- Docs: User Guide + this Internals book (mdBook)
