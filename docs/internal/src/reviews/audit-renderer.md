> Audit report, read at `6ad80ca` (before the compute change merged, so some line numbers may have moved). Reading only, nothing reproduced.

# Release hardening audit: renderer side (pre-dev, static reading only)

Nothing was built or run. "Confirmed" = the whole path is in code I read; "suspected" = depends on a driver, a platform or a visual result I did not observe.
Not repeated: board.md items, Windows/macOS "untested", compute-pass duplication.

## Blocker

1. **No OpenGL version request or check** — `Echelon/Platform/Backends/GLFW/GLFWWindow.cpp:44`, `Echelon/Platform/Backends/OpenGL/OpenGLGraphicsAPI.cpp:47`, `OpenGLShader.cpp:74`
   - What happens: no context version/profile hints, and any version glad loads is accepted. The engine needs 4.6 (`glSpecializeShader`, plus 4.3/4.5 features); below that the function pointer is null and the editor segfaults with no message.
   - Trigger: older GPU/driver, a VM, a Mesa driver whose compatibility profile stops below 4.6, macOS.
   - Fix: check the loaded version and fail with a clear message. Don't just switch to core profile: `OpenGLBuffer.cpp` binds `GL_ELEMENT_ARRAY_BUFFER` with no VAO bound during `UploadLoaded`, which core rejects.
   - S · confirmed (no check); which drivers hit it is suspected

2. **Renderer list throws if the editor binary was replaced** — `Echelon/Renderer/RendererLoader.cpp:43`, `EchelonEditor/ProjectManager.hpp:70,200,312`, `Echelon/Console/BuiltinCommands.cpp:118`
   - What happens: `fs::canonical("/proc/self/exe")` throws once the file is deleted/rebuilt; nothing catches it in the frame loop, so the editor dies and unsaved work is lost.
   - Trigger: rebuild or update while the editor runs, then open File > Renderer or New Project (or the console `renderer` command).
   - S (cache the folder at startup) · confirmed by reading; the throw on a deleted exe is standard behaviour, not reproduced

## Should fix

3. **A broken project shader is recompiled per entity on every draw-list rebuild** — `RendererBase/MaterialCache.cpp:107-128`, `Echelon/Asset/AssetManager.cpp:383-384`, `RendererBase/RenderGraph.cpp:190`
   - What happens: `GetAsset` does not remember failures, and `ResolveShader` tries handle then path, so Slang runs up to twice per entity per rebuild, each time logging. Any moving object rebuilds every frame, so the editor crawls and the console floods. Missing templates and link failures spam the same way (no recompile for link failures).
   - Trigger: open a project whose material shader has a typo, then drag an object.
   - M (remember the failure per epoch) · confirmed

4. **New projects show un-tonemapped, un-gamma'd PBR** — `Renderers/Ray/Shaders/PBR.slang:235`, `Renderers/Ray/Templates/Pipelines/Basic.ehpipeline`, `EchelonEditor/ProjectManager.hpp:346`, `RendererBase/BaseRenderer.cpp:44-73`
   - What happens: Ray's shader outputs linear HDR, but "Basic" (preselected) and the built-in fallback write it straight to the 8-bit screen. Midtones and textures look dark, highlights clip.
   - Trigger: File > New Project, accept defaults, add a textured mesh. The guide says Basic is "darker, with no HDR" (`docs/guide/.../first-scene.md:16`, `pipeline.md:21`), so this is documented; the missing linear-to-sRGB encode is still likely to read as a bug on first use.
   - S · confirmed by reading, look not observed

5. **Directional shadows assume every mesh is unit-sized** — `Renderers/Ray/RayRenderer.cpp:238-254`
   - What happens: scene bounds come from each object's position and scale (`0.87 * scale`), not mesh vertices. Meshes larger than 1 unit (imported OBJs) fall partly outside the shadow map: shadows cut off or missing.
   - Trigger: import an OBJ tens of units wide, enable Casts Shadows on a directional light.
   - M · confirmed

6. **Typos in `.ehpipeline` and broken framebuffers are swallowed** — `Echelon/Asset/Importers/RenderPipeline/RenderPipelineImporter.cpp:42,60`, `Echelon/Platform/Backends/OpenGL/OpenGLFramebuffer.cpp:163,205`, `OpenGLDevice.cpp:54`
   - What happens: an unknown `format:` becomes RGBA8 and an unknown `type:` becomes graphics, with no warning (a mistyped depth format gives an incomplete framebuffer). `CreateFramebuffer` returns an object even when incomplete, so the graph's "fall back to default" path never runs; the result is a black picture plus one log line (GL errors each frame are not reported in Release).
   - Trigger: `format: D32F` on the depth resource (only `d32_float`/`d32` are accepted).
   - S · confirmed

7. **Release builds write a profile trace to disk every frame** — `premake5.lua:138`, `Echelon/Instrumentation/Instrumentation.hpp:75-101`, `Echelon/Application/Application.cpp:143`, `EchelonEditor/EditorLayer.hpp:149,553`
   - What happens: `ECHELON_PROFILE=1` in Release; several scopes per frame are formatted, written and flushed to `profile_runtime.json` in the working folder until 100 MB. `scripts/build.sh` offers no Dist build, so this is what users run. Profiling in Release is deliberate (header comment, `launching.md:51`); shipping it on is the question.
   - Trigger: run a Release build.
   - S · confirmed

8. **Cube-map seams** — no `glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS)` anywhere (cubes made in `Renderers/Ray/RayRenderer.cpp:347-359`, `:137-143`)
   - What happens: visible face edges in reflections/ambient on rough metals (prefilter mips are 8 px).
   - Trigger: rough metallic sphere under HDR or Basic.
   - S (one line) · confirmed missing; visibility suspected

9. **Normal map on a mesh without UVs gives NaN pixels** — `Renderers/Ray/Shaders/PBR.slang:96`
    - What happens: every UV is the default (`OBJImporter.cpp:124-128` only sets them when present), so derivatives are zero, `rsqrt(0)` is infinite, `0 * inf` is NaN: black pixels, and the bloom blur spreads them (tonemap then drops bloom in those blocks).
    - Trigger: material with a normal map on an OBJ without texture coordinates.
    - S · suspected (GPU NaN behaviour)

## Nice

10. **A pipeline without a pass named `forward` draws no objects, silently** — `RendererBase/BaseRenderer.cpp:579-588`
   - What happens: the draw list is left empty; no log. The guide documents the rule (`pipeline.md:139`), only the silence is the problem. Picking also goes blank.
   - Trigger: name the main graphics pass `main` or `scene` in a `.ehpipeline`.
   - S (log once) · confirmed

11. **Alpha below 1 on an opaque material makes the viewport see-through** — `PBR.slang:235`, `EchelonEditor/Panels/ViewportPanel.hpp:48`. The alpha is written to the output and ImGui blends with it. Trigger: BaseColor alpha 0.3, Transparent off, Basic or built-in pipeline (HDR's tonemap writes alpha 1). S · confirmed

12. **Lights past 16 are ignored without a message** — `RendererBase/BaseRenderer.cpp:614`. Trigger: 17 lights. S · confirmed

13. **Light lookup is O(lights × entities) every frame** — `RendererBase/BaseRenderer.cpp:631-638` calls `FindEntityByUUID` for an entity it already holds; avoidable here without the UUID map in PERF-1 (use `Entity(entity, scene)`). Bounded by 16 lights. S · confirmed

14. **Zero-scale parent gives a NaN light direction** — `RendererBase/BaseRenderer.cpp:638`, `Renderers/Compute/ComputeRenderer.cpp:124`. Trigger: scale a light's parent to 0. S · confirmed

15. **`fs::exists` without `error_code` on the render path** — `RendererBase/BaseRenderer.cpp:185,481`. An over-long shader name in a pipeline, or an unreadable Assets folder, throws out of `Render()` and ends the program. S · suspected

16. **A compute pass writing `$backbuffer` as storage is accepted, then does nothing** — `RendererBase/RenderPassGraph.cpp:125,380`. No storage texture is created for it, the image is never bound, the output is cleared black. S (reject at compile) · confirmed

17. **Standalone apps do not resize the renderer output** — `Echelon/Renderer/RendererService.cpp:37,89`; only `EditorLayer.hpp:606` calls `OnResize`. The window picture is stretched unless the app calls `Renderer::OnResize` itself, and nothing in `RendererService.hpp` says it must. S · confirmed

18. **`build.bat` reports success after a failed build** — `scripts/build.bat:45-60`: premake/make errors are not checked. Also `:parse`/`goto` inside a parenthesised block (lines 14-36) likely breaks any argument. S · first confirmed, second suspected

19. **Interrupted Slang setup is treated as complete** — `scripts/setup.py:78,193`: the version header is copied before the libraries, and "installed" only checks header + non-empty `runtime/`. Fix: copy `include/` last. S · confirmed

20. **`DrawToWindow` creates and deletes a framebuffer every frame** — `Echelon/Platform/Backends/OpenGL/OpenGLGraphicsAPI.cpp:110` (standalone apps only). S · confirmed

---
Not read: `GLFWInput.cpp`, the Windows/macOS/Generic file watchers and OS files, most GraphicsAPI/OpenGL headers, `RendererLoader.hpp`, the renderers' Makefiles and most shaders other than PBR, Ray, Bloom, Tonemap and Trace. No GL behaviour, Dist build or driver was exercised.
