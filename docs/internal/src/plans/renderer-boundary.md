# Plan: Renderer Boundary

*Status: **all six phases done** on `pre-dev` (2026-12-28), waiting for the user's test. Board cards: ARCH-1, ARCH-2.*

The engine does not know how anything is drawn. It hands a scene to whatever renderer is
plugged in and gets an image back. Everyday renderers build on an optional base and add
shaders plus a little C++. A completely different renderer (non-Euclidean, path traced,
compute only) implements the interface directly and owes nothing to the base.

## Decisions (agreed with the user, 2026-12-27)

| Topic | Decision |
| ----- | -------- |
| Two ways to write a renderer | On the **base renderer** (shaders, passes, a little C++), or a full C++ DLL that only implements the interface |
| No renderer | The engine runs without one: a built-in **virtual renderer** draws nothing |
| Shader inputs | The engine defines none. Each renderer (or the base) defines its own |
| Shaders and materials | Belong to one renderer. Not shared, no per-renderer versions, no conversion |
| Compute shaders | Shared: usable inside any renderer and directly from the engine, without a renderer |
| Material from another renderer | Drawn pink, with one log line |
| How a material says whose it is | A `Renderer: <name>` key (user, 2026-12-28). Files without it count as Ray's and are not rewritten |
| Projects | Save the renderer they were made for |
| Changing the renderer | **Only at startup.** One renderer per run, no hot reload, no switching while running. The choice is saved in the project and takes effect through a restart of the editor |
| Output picture | The engine owns the texture, the renderer fills it |
| Viewport without a renderer | Empty background with "No renderer loaded" and the reason |
| Standalone games | Out of scope, planned later. The editor is the target; what works today for other apps is kept, not extended |
| Order | This plan first, then the emissive material bugs (MAT-1) |

Technical choices made while planning (not discussed in detail, easy to change):

- **Picking** is an optional interface call, "what is at this pixel?". The base answers it with
  the existing id pass. A CPU ray test was rejected: straight rays are wrong in a
  non-Euclidean renderer.
- **Renderer libraries are never unmapped** once loaded. Objects made by plugin code
  (`shared_ptr` deleters, vtables) may outlive the instance, and `libRay.so` already stays
  mapped after `dlclose` today (measured).
- **The engine provides the output texture** and puts it on the window itself, so a renderer
  never sees the window or framebuffer 0.

## What is wrong today

**The interface asks for too much**
- `Draw` / `DrawIndexed` are only called by Ray itself; nothing calls `GetDefaultShaderName`
- `BeginFrame`, `BeginScene`, `RenderScene`, `EndScene`, `EndFrame` are only ever called together
- Ray ignores the `ClearValue` it gets and fills one of five `RenderStats` fields
- Each renderer creates the GPU device, the swapchain and vsync itself

**The engine offers too little**
- Assets upload through `RendererAPI*`, so nothing can reach the GPU without an active renderer,
  a renderer must upload its own shaders by hand during `Init`, and a swap re-uploads everything
- Nothing has ever swapped a renderer. `EditorLayer::OnAttach` sets the offscreen viewport and the
  id pass once, on the first renderer, so a swap would lose both
- All shaders ship in one `<exe>/Shaders`, so two renderers cannot both have a `PBR.slang`
- Finding an entity's mesh and material happens in `Ray/Render/RenderGraph.cpp`, so every new
  renderer would have to rewrite it
- The app exits when no renderer loads

**Ray leaks out of Ray**
- `AssetManager.cpp` registers `PBR.ehmaterialtype` and holds a C++ copy of it
- `ContentBrowserPanel.hpp` creates materials from that template
- `EntityID.slang` (editor) does `import Ray`

**Build and loading**
- One renderer per build; the editor does not depend on it, the likely cause of the empty
  `libRay.so` under `make -j`
- No version check: a plugin built against an older `RendererAPI.hpp` crashes instead of being refused
- `Shutdown()` runs again when the loader unloads, also on renderers that never ran `Init`

## Target

```text
Engine (libEchelon)      scene, assets, GPU device, compute, window output, virtual renderer
   │  RendererAPI        scene + view + output texture in, picture out; optional extras
   ├── Renderer plugin on the base   = RendererBase (static lib) + shaders + a little C++   (Ray, Toon)
   └── Renderer plugin without it    = implements RendererAPI directly                      (compute sample)
```

```text
<exe>/Renderers/Ray/
    libRay.so
    Shaders/      Ray.slang, PBR.slang, PBR.ehmaterialtype, ...
    Templates/    pipeline presets, the default material
```

The interface after phase 2:

```cpp
struct RenderView { glm::mat4 View, Projection; glm::vec4 ClearColor; };

class RendererAPI {
    virtual bool Init(const Ref<Device>& device) = 0;
    virtual void Shutdown() = 0;
    // Fill `output`; its size is the size to draw at, and it may be another texture next frame.
    virtual void Render(const Ref<Scene>& scene, const RenderView& view, const Ref<Texture>& output) = 0;
    virtual RendererInfo GetInfo() const = 0;

    // Optional, with defaults
    virtual std::optional<entt::entity> Pick(uint32_t x, uint32_t y);  // nullopt: unsupported, entt::null: background
    virtual RenderStats GetStats() const;
};
```

Apps and the editor call `Renderer::Get().Render(scene, view)`, never the plugin.

## Phase 1: the engine owns the GPU device

**Goal:** assets reach the GPU without a renderer; a renderer is handed a device instead of
making one. Nothing looks or behaves differently.

### 1A `refactor/engine-device`

1. `GraphicsAPI` gets `static bool Init()`, `static void Shutdown()`, `static GraphicsAPI* Get()`
   and `static Ref<Device> GetDevice()` (null before `Init`, so headless tests keep working).
   `Init` creates the default backend, its loader and the device.
2. `Application` calls `GraphicsAPI::Init()` after the window and before the renderer. If it
   fails, startup stops the way a missing renderer does. `Shutdown` runs last, after the renderer,
   on both the normal and the failed-startup path.
3. `Asset::UploadGPU(RendererAPI*)` becomes `UploadGPU(Device&)` in `Mesh`, `ShaderAsset` and
   `TextureAsset`. Those headers stop including `RendererAPI.hpp`.
4. `AssetManager` uploads through `GraphicsAPI::GetDevice()`. Assets loaded before the window
   exists (the start scene's) are uploaded once when the device appears. On a renderer change it
   only bumps the epoch; GPU resources stay.
5. `RendererAPI::Init(void* windowHandle, …)` becomes `Init(const Ref<Device>&, …)`. `GetDevice`,
   `SetVSync` and `IsVSync` leave the interface.
6. VSync belongs to the `Window`. The console command and the editor use it. The renderer service
   drops its copy, and Ray drops its swapchain.
7. Ray uses the given device; its internals take a `Device` where they only wanted one from
   `RendererAPI*`. The "not active during my own Init" upload workaround goes. `Shutdown` also
   drops the draw list, which kept old pipelines alive.
8. Tests: an asset uploads with only a device; a renderer change bumps the epoch and keeps GPU
   resources.

Not in this phase: the frame calls, the offscreen viewport, `Swapchain` itself (unused afterwards,
but a Vulkan back end will need it).

### 1B `feat/multi-renderer-build`: brought forward from phase 3, build files only

1. `--renderers=Ray,Other` replaces `--renderer=NAME`, like `--graphics-backends`: comma-separated,
   the first is the runtime default. An entry may be a path to a folder outside the repo.
2. `RendererProject(name)` in `Dependencies.lua` holds everything a plugin's `premake5.lua`
   repeats, so a new renderer's build file is one or two lines. Ray uses it.
3. The app depends on every renderer, so `make -j` cannot copy a half-written library. All renderer
   libraries are copied next to the app; shaders and presets still come from the default one until
   phase 3.
4. Plugins build with `-fno-gnu-unique` (GCC). Otherwise inline statics of two plugins merge
   into one process-wide object, even with `RTLD_LOCAL`.

### 1C `fix/plugin-loader`

1. `ECHELON_RENDERER_ABI_VERSION` in `RendererAPI.hpp`, raised on any interface change. The loader
   reads the plugin's version **before** creating anything, and refuses a mismatch with a clear message.
2. `ECHELON_EXPORT_RENDERER(Class)` emits all exports; `RayExports.cpp` becomes one line.
3. `Shutdown()` is called only by whoever ran a successful `Init`, not by the loader.
4. Libraries are never unmapped (`RTLD_NODELETE`; no `FreeLibrary` once an instance was created).
5. A failed load logs the system's reason (`dlerror` / `GetLastError`).

**1B.4 and 1C.4 go together:** without the unique symbols `dlclose` would start unmapping for real.

**Phase 1 is done when**
- Debug and Release build; all tests pass; `make -j` gives a working `libRay.so`
- The default scene looks the same as before, compared by screenshot, with no new log errors
- Hot reload of a shader, a material and a texture still works; so do picking, `vsync` and Play/Stop
- The user has tested `pre-dev`

**Result (2026-12-27):** merged. 158 tests pass in Debug and Release, the editor is pixel-identical to
before, and `make -j4` works. Left for phase 3: after editing only a renderer or a shader, the copy next
to the editor stays old until the editor links again.

## Phase 2: a small interface and a virtual renderer

**Goal:** the interface above, one renderer per run, and an editor that runs with no plugin.

### 2A `refactor/render-interface`

1. One `Render(scene, view, output)` replaces the five frame calls, `Draw`, `DrawIndexed`,
   `GetDefaultShaderName`, `ClearValue`, `OnResize` and the empty stats fields. The service resolves
   what it needs, then calls the plugin.
2. The service owns the output (`RGBA8`, `Color | Storage | Sampled`), resizes it in
   `Renderer::OnResize` and returns it from `GetOutput()`. Its size is the only source of truth.
3. The app loop clears the window and copies the output onto it before ImGui draws, unless the app
   turns that off (the editor does). `SetViewportTarget`, `GetViewportTexture` and the special case
   in `ImGuiManager::EndFrame` go.
4. Ray's `$backbuffer` is the given texture. Other attachments of that pass (depth, extra colors,
   multisampling) keep working.
5. `Pick(x, y)`. Ray draws the id pass when asked, not every frame. `EntityID.slang` and the pass move
   from the editor to Ray; `SetAuxiliaryPipeline` and `ReadTargetPixel` go.

### 2B `refactor/asset-resolve`, beside 2A

Finding an entity's mesh and material (handle, then source, once per epoch) moves from Ray's
`RenderGraph` to the engine. The engine does it for the whole scene before every `Render`, so
renderers get a ready scene, and the Inspector shows "resolved" without a renderer too.

### 2C `feat/virtual-renderer`, after 2A and 2B

1. The service holds one plugin or the built-in virtual renderer, which clears the output. The
   registry, `SetActive`, `LoadRenderer`, `UnloadRenderer`, the fallback to a previous renderer, the
   change listeners and `AssetManager::OnRendererChanged` go.
2. Plugin missing, refused, or failing `Init`: destroy it, log the error, keep the reason, use the
   virtual renderer. Only a missing GPU device still ends the app. ImGui needs the device, not a renderer.
3. The viewport writes "No renderer loaded" and the reason over the picture, so dropping scenes and
   meshes on it still works.

**Done when**
- Ray looks the same in every baseline: default scene, the None and Basic presets, a `$backbuffer`
  pass with depth, and one with 4 samples
- Picking an object and the background, viewport resize, Play/Stop and hot reload work
- With `libRay.so` missing, of a wrong version, or failing `Init`: the message shows, the project
  opens, the Inspector works, the scene saves, the editor exits cleanly
- The guide's sample app still draws to its window (one run)

**Result (2026-12-28):** merged. Everything in the list above was checked, by an author and a separate tester
per part. A renderer now implements four functions (`Init`, `Shutdown`, `Render`, `GetInfo`); two throwaway
renderers written from the header alone work, one of them compute only. Interface version 3. Testing found and
fixed, before merging: a multisampled overlay that erased the picture under it, two lost depth tests, a cleared
material that stayed pink when set again, and a plugin throwing a non-standard exception that ended the app.

Good to know for phase 3:
- After changing only Ray, `make` leaves the old `libRay.so` next to the editor until the editor links again.
  The folder layout must fix this.
- A half-copied plugin library crashes inside `dlopen` (bus error), so it can't be refused.
- Headless tests can load a real plugin through a link next to the test program; Ray's `Init` fails there
  because there is no device (`RendererTests.cpp`).
- Known limits of overlay passes are on the board under REN-3.

## Phase 3: folders and choosing a renderer

**Result (2026-12-28):** merged, each part checked by its author and a separate tester; 195 tests, baselines
pixel-identical. Interface version 5. As built:
- A renderer is `<exe>/Renderers/<Name>/` (library, `Shaders/`, `Templates/`), installed on every `make`.
  `premake5 clean` keeps dropped-in folders.
- `.ehproj` has an optional `Renderer:` line. Opening never writes it. **File > Renderer** writes it and restarts.
  Switching rewrites the file, so hand-written comments and layout are lost.
- A material's `Renderer:` key: missing or empty counts as `Ray`; a list or map belongs to nobody and is never
  saved over. A renderer's default material is `Templates/DefaultMaterial.ehmaterial`.
- Testing found and fixed, before merging: a foreign material could be saved over when its renderer was not
  installed, and a template created late was no longer picked up.

**Goal:** install a renderer by dropping in a folder; choose one per project.

1. Layout `<exe>/Renderers/<Name>/`, found by scanning. A bare or `shader:` name resolves in the
   loaded renderer's folder. Places to change: `AssetManager::GetHandle` and
   `ResolveAssetFile`, the `ShaderImporter` search path, `RayRenderer::LoadShaderAsset`,
   `ProjectManager` presets, premake copies, the `clean` action.
2. `ResolveAssetFile` stays as strict as it is (security-tested): the project's `Assets` and
   the renderer folders, nothing else.
3. `.ehproj` stores the renderer the project was last used with, and it is loaded at startup. Missing
   in older projects means the build default; not installed means the virtual renderer and an error.
   The New Project dialog asks for it.
4. A menu in the editor picks another installed renderer: save the project, then restart the editor
   (`Application::RequestRelaunch`, as switching projects does). The `renderer` command lists them.
5. `PBR.ehmaterialtype`, its C++ copy and `DefaultMaterial` leave the engine. *New Material* starts
   from the loaded renderer's default material. Existing projects must keep loading unchanged.
6. A material whose shader does not belong to the loaded renderer draws pink, with one log line.

Order: 1 and 2 first; then 3–4 and 5–6 can run side by side.

**Done when** choosing a renderer survives closing and reopening the project, and going to another
renderer and back leaves the picture and the project files unchanged.

## Phase 4: split Ray into the base and Ray

**Result (2026-12-28):** merged; baselines pixel-identical, a separate tester wrote a toon renderer on the base in 49
lines with no workarounds. A plugin opts in with `UseRendererBase()`; overridable steps are `CreateResources`,
`ReleaseResources`, `RebuildPipelines` and `BeforePasses`. Renderers now live in `Renderers/<Name>/` (user,
2026-12-28: the repo may ship several). Ray's compute passes stay on their own path: they bind by number and may
leave bindings empty, `ComputeShader` binds by name and requires all.

**Goal:** writing an everyday renderer means writing only what is different.

1. New `RendererBase/`, a static library linked into each plugin that wants it: pass graph runtime,
   draw list, material cache, fullscreen and compute passes, id pass, `import Base` (frame, object,
   lights).
2. Overridable steps, only the ones Ray and the toon sample really need: extra shader inputs, work
   before the pass graph (shadows), extra per-frame data.
3. Ray keeps PBR, shadows, IBL, bloom and tonemap. `Ray.slang` re-exports `Base`, so project shaders
   with `import Ray` keep compiling.

This is the riskiest phase: Ray's code is the most tangled here. It moves in small steps, each
compared by screenshot.

**Done when** Ray looks the same and the base has no PBR, shadow or IBL code.

**Result (2026-12-28):** `RendererBase/` holds `BaseRenderer`; a plugin opts in with `UseRendererBase()`.
A subclass registers its shader inputs in `m_Inputs` and may override `CreateResources`,
`ReleaseResources` (then call `Shutdown()` in its destructor), `RebuildPipelines` and `BeforePasses`.
Baselines pixel-identical.

The base's compute passes stay off `ComputeShader`: passes bind by the pipeline's binding numbers and
run whatever is left unbound, while the helper binds by name and refuses a shader with anything unbound
or uniforms it can't bind, so a project compute pass that runs today could stop running.

A pipeline naming a broken shader: that pass draws nothing and the error is logged once (again
after an asset reload), so the viewport is black if it wrote the picture. A pipeline naming a shader file
that doesn't exist (usually another renderer's) is replaced by the built-in forward pass until it does
(2026-12-28). Fixing or creating the file picks it up.

## Phase 5: compute without a renderer

**Result (2026-12-28):** merged, "Done when" met and checked by a separate tester. `Compute/ComputeShader` refuses
shaders it can't bind fully: shared binding numbers, loose or entry-point uniforms, `ParameterBlock`, resource
arrays. A storage texture's format is not checked. GPU test: `ECHELON_GPU_TESTS=1 EchelonTests -tc="Compute*"`
(opens a window). **Deliberately not done:** the Ray part of item 1. The base's compute passes bind by number and
may leave bindings empty; the helper binds by name and requires all, so working project passes could stop working.

**Goal:** particles, physics or terrain can use compute shaders with no renderer involved.

1. An engine helper: load a `.slang` compute shader, bind buffers and textures, dispatch, read back.
   Ray's compute passes use the same code.
2. A shader that needs renderer inputs is refused with a clear message.
3. GPU buffer readback, if the back end lacks it. Memory barriers belong to the helper.

Limit: OpenGL gets its context from the window, so this needs a window even with the virtual renderer.

**Done when** a test program fills a buffer on the GPU and reads the right numbers back with the
virtual renderer active.

## Phase 6: two sample renderers and the guide

**Result (2026-12-28):** merged; a separate tester passed Toon, Compute, the guide and the end goal as a whole
(Ray → Toon → Compute → Ray leaves the picture and the project files unchanged apart from the `Renderer:` line).
`Renderers/Toon` is on the base, `Renderers/Compute` implements the interface directly; both are built by default.
When a project's pipeline names a shader file the renderer lacks, the base draws with its built-in forward pass.

1. **Toon** on the base, and a **compute-only** renderer without it. They prove the boundary
   and are the folders to copy.
2. User Guide page "Writing a renderer"; update the architecture map and the pages that describe
   today's interface.

**Done when** each sample builds from its own folder outside the repo, and each of the three can be
chosen for a project.

## After this

MAT-1 (emissive materials), then REN-1 (emissive surfaces light nearby objects).

## How we work

- One branch per part, off `pre-dev`, in its own worktree. Implementer → separate tester → commit → merge
  into `pre-dev`. The user tests `pre-dev`, then merges to `dev`.
- Builds and editor runs go through the guard script, one at a time.
- Before each phase: baseline screenshots. After each merge: compare.
- After each phase: a report to the user, and this page updated.

## Not planned

Standalone game builds, live reload, shared or converted materials, a stable C ABI (plugins must be built with the same
compiler and engine version), running without any window.
