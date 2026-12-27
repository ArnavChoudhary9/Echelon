# Architecture Map

```text
EchelonEditor (exe) ──links──▶ libEchelon (engine core, shared lib)
     or your app                   │
                                   │  Renderer service: dlopen / LoadLibrary (RTLD_LOCAL)
                                   ▼
                            libRay (renderer plugin) ──links──▶ libEchelon only
```

## Who owns what

| Module | Owns | Must NOT own |
| ------ | ---- | ------------ |
| **Echelon** (`Echelon/`) | App loop, layers, events, EventBus, logging, console commands, instrumentation; GraphicsAPI HAL + the GPU device + OpenGL backend + glad + GLFW; ECS/Scene/Project; AssetManager + all importers; assets as **pure data** (`ShaderAsset`, `Material`, `Mesh`, `Texture`); the **schema** of the pass graph (`RenderPipelineDesc`, `.ehpipeline` importer); Dear ImGui (core + GLFW/GL3 backends); Slang (only `ShaderImporter.cpp` includes `<slang.h>`) | Shader ABI, pass-graph runtime, material→GPU translation |
| **Ray** (`Ray/`) | Shader ABI (`Shaders/Ray.slang` + CPU mirror `ABI/RayConstants.hpp`); pass-graph **runtime** (`Render/RenderPassGraph`); scene draw-list (`Render/RenderGraph`); material→GPU cache (`Material/RayMaterialCache`); shadows, IBL, bloom/tonemap shaders | Any Slang linkage, any GLFW/glad of its own |
| **EchelonEditor** (`EchelonEditor/`) | Panels, editor camera, picking (`Shaders/EntityID.slang`, injected via `SetAuxiliaryPipeline`), play-mode scene copy, icons/layout resources | Anything a game would need at runtime |

## The renderer contract

`Echelon/Renderer/RendererAPI.hpp` is the only interface between engine and
renderer. The engine creates the GPU device (`GraphicsAPI::Init`) and hands it to
the renderer; assets upload through the same device, so they need no renderer.
A renderer is given a `Scene`, turns it into draw commands, and
calls the engine's GraphicsAPI to execute them. *How* data flows between
passes and *how* the scene becomes draws is the renderer's choice.

The pass-graph **schema** stays in core on purpose: the editor (and future
mods) inject extra passes with `RendererAPI::SetAuxiliaryPipeline()`. The
editor's picking pass works this way, so there is no picking-specific code
in the renderer.

## Data flow per frame

```text
Window::PollEvents → LayerStack OnEvent (top-down)
GraphicsAPI::BeginFrame
AssetManager::Update        (hot reload; compiled out in Dist)
Layer::OnUpdate (bottom-up) → renderer BeginFrame/BeginScene/RenderScene/EndScene/EndFrame
                               └─ RayRenderer: shadows → pass graph (forward → bloom → tonemap → aux)
ImGui: all OnImGUIBegin → all OnImGUIRender → all OnImGUIEnd → EndFrame (composites onto FBO 0)
GraphicsAPI::EndFrame → Window::SwapBuffers
```

## Where to look first

| Question | File |
| -------- | ---- |
| How does startup / shutdown order work? | `Echelon/Application/Application.cpp` |
| How is a shader reflected into material params? | `Echelon/Asset/Importers/Shader/ShaderImporter.cpp` |
| How is the pass graph ordered and executed? | `Ray/Render/RenderPassGraph.cpp` |
| How does an entity find its mesh and material? | `Echelon/Scene/SceneAssets.cpp` |
| How does a scene become draw calls? | `Ray/Render/RenderGraph.cpp`, `Ray/RayRenderer.cpp` `ExecuteDrawList` |
| How are system vs material bindings split? | `Ray/ABI/RayConstants.hpp` (`IsSystemUniformName` / `IsSystemSamplerName`) |
| How do log lines reach the Console, and where are commands registered? | `Echelon/Logger/LogBuffer.hpp`, `Echelon/Console/Console.hpp` |
| How do editor panels talk to each other? | `EchelonEditor/EditorContext.hpp` (state) + EventBus (commands) |

A knowledge graph of the codebase is in `graphify-out/` (run `/graphify` to
rebuild). The most connected abstractions are `Ref`, `RayRenderer`,
`EditorLayer`, `Camera`, `RenderPassGraph`, `EditorContext` and `FileWatcher`.
