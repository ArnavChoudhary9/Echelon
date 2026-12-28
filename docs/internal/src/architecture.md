# Architecture Map

```text
EchelonEditor (exe) ──links──▶ libEchelon (engine core, shared lib)
     or your app                   │
                                   │  Renderer service: dlopen / LoadLibrary (RTLD_LOCAL), one per run
                  ┌────────────────┼──────────────────────┐
                  ▼                ▼                      ▼
             libRay, libToon   libCompute        built-in VirtualRenderer
             (+ RendererBase,  (RendererAPI      (when no plugin can be used)
                static)         directly)
```

Each plugin links libEchelon and installs into `<exe>/Renderers/<Name>/`
(library, `Shaders/`, `Templates/`). How to write one is in the User Guide,
*Writing a Renderer*.

## Who owns what

| Module | Owns | Must NOT own |
| ------ | ---- | ------------ |
| **Echelon** (`Echelon/`) | App loop, layers, events, EventBus, logging, console commands, instrumentation; GraphicsAPI HAL + the GPU device + OpenGL backend + glad + GLFW; ECS/Scene/Project; `ComputeShader` (compute without a renderer); the `Renderer` service and virtual renderer; AssetManager + all importers; assets as **pure data** (`ShaderAsset`, `Material`, `Mesh`, `Texture`); the **schema** of the pass graph (`RenderPipelineDesc`, `.ehpipeline` importer); Dear ImGui (core + GLFW/GL3 backends); Slang (only `ShaderImporter.cpp` includes `<slang.h>`) | Shader ABI, pass-graph runtime, material→GPU translation |
| **RendererBase** (`RendererBase/`) | Optional static library a plugin builds on (`UseRendererBase()`): `BaseRenderer`, pass-graph **runtime** (`RenderPassGraph`), scene draw-list (`RenderGraph`), material→GPU cache (`MaterialCache`), fullscreen/compute passes, picking (`Shaders/EntityID.slang`), `Shaders/Base.slang` (frame, object, lights) + CPU mirror `ShaderConstants.hpp` | How anything is lit or post-processed |
| **Ray** (`Renderers/Ray/`) | On the base: `Shaders/Ray.slang` (re-exports `Base`) + CPU mirror `ABI/RayConstants.hpp`; PBR, shadows, IBL, bloom/tonemap | Any Slang linkage, any GLFW/glad of its own |
| **Toon** (`Renderers/Toon/`) | On the base, no overrides: one cel shader, its material type and presets | |
| **Compute** (`Renderers/Compute/`) | `RendererAPI` directly: one ray-casting compute shader and `Pick`; ignores materials and pipelines | Anything from `RendererBase/` |
| **EchelonEditor** (`EchelonEditor/`) | Panels, editor camera, play-mode scene copy, icons/layout resources | Anything a game would need at runtime |

## The renderer contract

`Echelon/Renderer/RendererAPI.hpp` is the only interface between engine and
renderer. The engine creates the GPU device (`GraphicsAPI::Init`) and hands it to
the renderer; assets upload through the same device, so they need no renderer.
One call does the drawing: `Render(scene, view, output)`. The renderer turns the
`Scene` into draw commands and calls the engine's GraphicsAPI to execute them.
*How* data flows between passes and *how* the scene becomes draws is its choice.

The `Renderer` service owns the **output** texture. Its size is the size to draw
at, and the app loop copies it onto the window unless the app shows it itself
(the editor does), so a renderer never sees the window. Apps and the editor call
`Renderer::Get().Render(scene, view)`, not the plugin.

One renderer per run, chosen at startup. If the plugin is missing, refused or fails
its `Init`, the service uses the built-in `VirtualRenderer`, which only clears the
output, and `Renderer::GetProblem()` says why. So `GetActive()` is never null while the
app runs. Only a missing GPU device ends the app.

`Pick(x, y)` is optional: which entity does the last picture show at this pixel?
It belongs to the renderer because a picture need not be made of straight rays.

`RenderMaterialPreview(material, output)` is optional too: a lit sphere for the Content
Browser. `BaseRenderer` implements it, so Ray and Toon have it.

## Data flow per frame

```text
Window::PollEvents → LayerStack OnEvent (top-down)
GraphicsAPI::BeginFrame
AssetManager::Update        (hot reload; compiled out in Dist)
Layer::OnUpdate (bottom-up) → Renderer::Render → RendererAPI::Render(scene, view, output)
                               └─ e.g. Ray: BaseRenderer draw list → BeforePasses (shadows) → pass graph (forward → bloom → tonemap)
GraphicsAPI::DrawToWindow   (clears FBO 0, copies the output onto it; clear only in the editor)
ImGui: all OnImGUIBegin → all OnImGUIRender → all OnImGUIEnd → EndFrame (draws on top, in FBO 0)
GraphicsAPI::EndFrame → Window::SwapBuffers
```

## Where to look first

| Question | File |
| -------- | ---- |
| How does startup / shutdown order work? | `Echelon/Application/Application.cpp` |
| How is a shader reflected into material params? | `Echelon/Asset/Importers/Shader/ShaderImporter.cpp` |
| What must a renderer implement? | `Echelon/Renderer/RendererAPI.hpp`; loading: `RendererService.cpp`, `RendererLoader.cpp` |
| How is the pass graph ordered and executed? | `RendererBase/RenderPassGraph.cpp` |
| How does an entity find its mesh and material? | `Echelon/Scene/SceneAssets.cpp` |
| How does a scene become draw calls? | `RendererBase/RenderGraph.cpp`, `RendererBase/BaseRenderer.cpp` `ExecuteDrawList` |
| How are system vs material bindings split? | `RendererBase/ShaderInputs.hpp` (what a renderer registers is "system") |
| How do log lines reach the Console, and where are commands registered? | `Echelon/Logger/LogBuffer.hpp`, `Echelon/Console/Console.hpp` |
| How do editor panels talk to each other? | `EchelonEditor/EditorContext.hpp` (state) + EventBus (commands) |

A knowledge graph of the codebase is in `graphify-out/` (run `/graphify` to
rebuild). The most connected abstractions are `Ref`, `BaseRenderer`,
`EditorLayer`, `Camera`, `RenderPassGraph`, `EditorContext` and `FileWatcher`.
