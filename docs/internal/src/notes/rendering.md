# Rendering & GPU Portability

## NVIDIA: attributeless fullscreen draws produce no fragments

Fullscreen passes originally drew 3 vertices from `SV_VertexID` with an empty
VAO. That works on Mesa/AMD and draws **nothing** on NVIDIA's GL driver, so the
whole screen went black because tonemap/IBL output nothing.

**Rule:** every fullscreen vertex shader takes `float3 Position : POSITION`, and
`BaseRenderer` binds `m_FullscreenVBO` (3 verts: `(-1,-1) (3,-1) (-1,3)`) before
`Draw(3)`. This applies to Tonemap, the IBL shaders (`IblCommon.IblFullscreenVS`,
Sky, IrradianceConv, Prefilter, BrdfLUT) and any project fullscreen shader.

## NVIDIA: `imageStore` into a format-Unknown image is a silent no-op

`RWTexture2D<float4>` without a format qualifier writes garbage/nothing on
NVIDIA. **Rule:** storage images carry `[[vk::image_format("rgba16f")]]`
matching the resource. Tonemap also NaN-guards its bloom sample.

## NVIDIA: a new texture holds old video memory

Mesa hands out zeroed textures; NVIDIA does not. A compute pass that is not run
never writes its image, so later passes showed whatever was in that memory
before (a previous bloom, after a hot reload). `OpenGLTexture` clears every
texture with `Storage` usage when it creates it.

## How these were diagnosed

`apitrace trace` on the NVIDIA GPU (`__NV_PRIME_RENDER_OFFLOAD=1
__GLX_VENDOR_LIBRARY_NAME=nvidia`), then `apitrace dump-images -m` to
inspect FBO attachments. apitrace's backbuffer snapshot is unreliable for this
app. A temporary `glReadPixels`→PPM in `OpenGLGraphicsAPI::EndFrame` was the
dependable capture.

## Shadows and IBL live outside the pass graph

The number of shadow casters changes every frame, and IBL is computed once. So
`RayRenderer::RenderShadowMaps()` runs in the base's `BeforePasses()` step, and
`PrecomputeIBL()` runs once in `CreateResources()`. Neither appears in
`.ehpipeline`. There is **one caster per light type** (first eligible dir/spot/point).
The point shadow is a depth cube storing *world distance / far* in R32F, which
is why point-light bias is in world units (~0.05).

## Pass graph: single writer per resource

`RenderPassGraph` sorts passes topologically (Kahn) from read/write sets, so a
resource may have only **one producer**. A compute pass's `storage: true`
input counts as an *output*: it becomes a standalone storage texture and gives
later readers a real dependency edge. This is why `BloomTint` writes a new
`bloomGraded` instead of editing `bloom` in place.

## MSAA

`samples: N` builds a multisampled render FBO (renderbuffers) plus a
single-sample resolve FBO. `EndRenderPass` auto-resolves with
`glBlitFramebuffer`. MSAA **depth** is a renderbuffer and can't be sampled
later. `$backbuffer` itself is single-sample: such a pass resolves into it.

## `$backbuffer` is the engine's output texture

`RenderPassGraph::SetOutput` attaches it to every pass that names it and rebuilds
those framebuffers when it gets another texture. A later pass **shares the previous
one's framebuffer**: with `load: load` it needs that pass's depth buffer and its
samples from before the resolve. It gets its own when

- it has a second colour output, or the previous pass's first colour is not `$backbuffer`;
- it has a depth output and the previous pass has none;
- it reads an attachment of that framebuffer (sampling a bound target is undefined).

With its own framebuffer and `load: load` it draws with 1 sample, straight into the
output: new multisample buffers would not hold the picture so far. If it declares no
depth, or depth with `load: load`, the previous framebuffer's depth texture is attached,
unless it reads from that framebuffer. **Known limit:** after an MSAA pass there is no such
texture (its depth is a renderbuffer that is never resolved). The pass is then not depth
tested, or with `load: load` it is tested against undefined depth.

## Slang doesn't strip unused system bindings

Every shader that does `import Ray` reflects *all* system UBOs and samplers
(~6 each), even ones it never reads. This is harmless: what a renderer registers
in `ShaderInputs` (`m_Inputs`) is excluded from the material block, and
`BindSystemConstants` binds it by name. Don't "optimise" by assuming unused
system blocks vanish. A compute pass gets none of them, so one that does
`import Ray` is refused.

## Fullscreen inputs bind at the *authored* binding

`ExecuteFullscreenPass` binds each `.ehpipeline` input at its `binding:`
value, not at reflection order, because Slang may reorder samplers. Shaders
should declare `[[vk::binding(N, 0)]]` explicitly.

## Back-face culling and winding

Culling is enabled only on scene-mesh pipelines (CCW = front). The primitives
were once wound inconsistently: the cube was CCW-out, while the plane and sphere
were inward. Nobody noticed until culling made the ground disappear. All
primitives (and `Monkey.obj`) are now CCW-out. Shadow, Flat/Error and fullscreen
pipelines keep `CullMode::None`.

## A pipeline can fail after it compiled

Passes that write `$backbuffer` get their framebuffers at the first `SetOutput`, so an
incomplete one shows only then. `BaseRenderer::Render` recompiles in that case, which
falls back to the built-in pass until an asset changes.

## Missing material = pink

`RenderGraph::Rebuild` uses the renderer's error pipeline (`Error.slang`,
magenta) both for meshes with no/empty `MaterialComponent` and for materials
that fail to resolve. `Flat.slang` is now only the fallback if `Error.slang`
itself fails to load.

## The ImGui pass and FBO 0

Only the app loop touches the window: after `OnUpdate`, `GraphicsAPI::DrawToWindow`
clears FBO 0 and copies the renderer's output onto it (`Renderer::SetWindowOutput`
turns the copy off, as the editor does). `ImGuiManager::EndFrame` then draws the UI
on top and never clears. Anything a layer draws into FBO 0 during `OnUpdate` is lost.

## Transparent materials

The transparent variant of a material pipeline forces `DepthWrite = false`
and alpha blending regardless of the template, and `RenderGraph` draws those
batches back-to-front after opaque ones (`SortTransparent(cameraPos)`).

## Material param fallback

`Material.cpp` resolves a missing instance param to the template's `Default`.
UBO members that neither provides are zero, and a zero `BaseColor` or
`Occlusion` renders black.

## Material previews reuse `Render()`

`BaseRenderer::RenderMaterialPreview` swaps in its own scene, a copy of the pass
graph and its own `RenderGraph`, calls `Render()`, and swaps back. What `Pick()`,
`GetStats()` and the light log read is restored after. `EnsureUpToDate()` runs before
the swap, or a hot reload would rebuild the copy. `MaterialCache` is keyed by the
material's address, so a preview material is forgotten right after its picture.

## Renderer libraries stay mapped

`RendererLoader` never unmaps a plugin (`RTLD_NODELETE`; on Windows no
`FreeLibrary` once an instance was created). Objects made by plugin code can
outlive the renderer: a `shared_ptr` deleter or a vtable then points into the
library, and unmapping it would crash at the last release. So `Unload()` destroys
the instance only, plugin statics keep their values, and a rebuilt plugin needs
an engine restart.

## Shader name resolution order

`BaseRenderer::LoadShaderAsset(name)`: a bare name that exists in
the selected renderer's `Shaders/` → built-in. Otherwise `AssetManager::GetHandle(name)`:
primitive name → `shader:` prefix (= that `Shaders/`) → path relative to the
project's `Assets/` → absolute path. The file must end up inside `Assets/` or
the selected renderer's `Shaders/` (`AssetManager::ResolveAssetFile`).

The renderer is selected (`Renderer::Select`, in `Application::InitializeProject`)
before the start scene loads, and loaded later (`Renderer::Init`).
`Renderer::GetFile` is the only way into its folder
(`<exe>/Renderers/<Name>/`): it is empty when the renderer is not installed, so
nothing falls back to the working directory.
