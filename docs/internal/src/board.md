# Board

*Last reviewed: 2026-12-21 (branch `dev` @ `d483542`). New-project issues below were reproduced by launching the editor on a fresh project.*

Move cards between columns as work progresses. Keep each card to one line;
link to a note or file when more context is needed.

## 🐞 Bugs / Known Issues

| Card | Where | Notes |
| ---- | ----- | ----- |
| UI pass clears the backbuffer, so standalone (non-editor) apps can't render straight to the window | `Echelon/ImGui/ImGuiManager.cpp` `EndFrame()` | Unconditional `glClear` of FBO 0 before `RenderDrawData`. The editor is unaffected (scene goes offscreen). Found by reading the code, not yet reproduced. Workaround documented in the User Guide. Fix: only clear when an overlay renders, or let the app opt out |
| Default `imgui.ini` layout is unusable at the default 1280×720 window | `EchelonEditor/Resources/imgui.ini`, `EchelonEditor.cpp` | Viewport collapses to a ~40 px strip and the Hierarchy collapses; fine when maximized. Either open maximized / larger, or reseed the layout at 1280×720 |
| Play Mode spins every mesh except one tagged `Ground` | `EchelonEditor/EditorLayer.hpp` `OnUpdate()` | Placeholder; replace when a gameplay runtime exists |
| README uses `premake5 gmake2`, build scripts use `gmake` | `README.md`, `scripts/build.sh` | Pick one |
| New projects open with a broken demo layout | `EchelonEditor/EditorLayer.hpp` `PopulateDemoSceneIfEmpty()` | Any scene **without a camera** gets demo entities whose materials (`Materials/Gold.ehmaterial`, `Meshes/Monkey.obj`…) only exist in DefaultProject → "Source not found" errors + Flat-shaded objects. Seed only a camera + light, or only for DefaultProject |
| New projects have no `Pipelines/Forward.ehpipeline` | `Project::Create`, `RayRenderer` fallback | Fallback is one pass (no HDR/tonemap) and logs an `[error]`. Seed the standard pipeline on create |
| `Builds/` and `Resources/` folders created in every project but unused | `Echelon/Project/Project.cpp` `EnsureDirectories()` | Either use them or stop creating them |
| Meshes with no Material component use the Flat (normal-colour) shader | `Ray` default pipeline | Surprising for users; consider defaulting to the PBR `DefaultMaterial` |
| OBJ meshes without normals get `(0,0,1)` for every vertex | `Asset/Importers/OBJ/OBJImporter.cpp` | Should compute face/smooth normals |
| `.mtl` files ignored | OBJ importer | Was "`.obj and .mtl`" in the old TODO |
| Texture colour space chosen by file-name heuristic only | `Asset/Importers/Texture/TextureImporter.cpp` | Needs a per-asset `.meta` override |

## 🔍 Docs needing verification

- User Guide → *Building Your Own Application*: the `MyGame` sample and the offscreen-render workaround have **not been compiled or run** (building it via `--project` regenerates the workspace Makefiles). Verify, then delete this card.

## 📋 Backlog

**Engine**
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
