# Board

*Last reviewed: 2026-12-21, after the bug-fix batch merged into `dev`.*

Move cards between columns as work progresses. Keep each card to one line;
link to a note or file when more context is needed.

## 🐞 Bugs / Known Issues

| Card | Where | Notes |
| ---- | ----- | ----- |
| Play Mode spins every mesh except one tagged `Ground` | `EchelonEditor/EditorLayer.hpp` `OnUpdate()` | Placeholder; replace when a gameplay runtime exists |
| Default `imgui.ini` layout is unusable at the default 1280×720 window | `EchelonEditor/Resources/imgui.ini`, `EchelonEditor.cpp` | Viewport collapses to a ~40 px strip and the Hierarchy collapses; fine when maximized. Either open maximized / larger, or reseed the layout at 1280×720 |
| OBJ meshes without normals get `(0,0,1)` for every vertex | `Asset/Importers/OBJ/OBJImporter.cpp` | Should compute face/smooth normals |
| `.mtl` files ignored | OBJ importer | Was "`.obj and .mtl`" in the old TODO |
| Texture colour space chosen by file-name heuristic only | `Asset/Importers/Texture/TextureImporter.cpp` | Needs a per-asset `.meta` override |

## 🔍 Docs needing verification

- *(none)*

## 📋 Backlog

**Engine**
- Use the per-project `Builds/` and `Resources/` folders (created on every project; kept on purpose for future build output / packed resources)
- Scripting layer (Lua or Python) with hot reload, `onStart/onUpdate/onEvent` (PRD Phase 1, still missing)
- Gameplay runtime for Play Mode (component update systems)
- Physics (Bullet / PhysX)
- Audio (OpenAL / FMOD)
- Custom asset build: packing + compression for shipping
- Logger for renderer plugins (renderer currently logs through the core logger)
- RefCount / GC toggle (PRD Phase 4)

**Rendering**
- Compile multiple renderers in one build (today only the `--renderer` one is built)
- Vulkan back end (GraphicsAPI is ready for it; only OpenGL exists)
- More than one shadow caster per light type
- Draw the sky as the background (IBL sky is lighting-only)
- Path tracing, instancing (PRD Phase 3)
- Fix material: the old TODO card just said "fixing material". Needs a clearer description

**Editor**
- New Project / Open Project dialogs (today: pass a path on the command line)
- New Scene / Open Scene menu items (today: drag `.ehscene` into the viewport)
- Transform gizmos in the viewport
- Undo / redo
- Multi-select
- Deleting entities with the `Delete` key

**Tooling**
- Build system overhaul. The old TODO said "new build system", but premake was kept on 2026-08-25; decide whether this card is still wanted
- Windows build verification (scripts exist, untested)
- Automated tests (none exist)
- Commit `.meta` files for `DefaultProject` assets

## 🚧 In Progress

*Nothing in flight. The working tree is clean, and the last work was the renderer/engine
decoupling (2026-08-25).*

## ✅ Done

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
