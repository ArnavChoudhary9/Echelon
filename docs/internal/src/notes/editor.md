# Editor

## Panels talk through state + bus, never to each other

`EditorContext` (shared `Ref`) is **state** read every frame (immediate mode).
The core `EventBus` carries **discrete commands**: `EntitySelectedEvent`,
`EditorCommandEvent{EditorAction}`, `PlayStateChangedEvent`, scene-load and
mesh-spawn requests. `EditorLayer` subscribes and executes. Panels never
hold pointers to other panels.

`EditorLayer` pushes the panel overlays from inside its own `OnAttach`.
That's safe because the outer `PushOverlay` has already emplaced it, and nested
pushes only append.

## The whole editor is header-only

premake globs `**.cpp`, and the only `.cpp` files are `EchelonEditor.cpp` and
the engine's `EntryPoint.cpp`. Every panel is a `.hpp`. New editor code can
follow suit; if you add a `.cpp`, re-run premake.

## Two cameras

The **editor camera** (`EditorContext::EditorCamera`) is not an entity; it's
used in edit mode only. Play Mode uses the scene's first `Primary`
`CameraComponent`. If there is none, `EditorLayer::RenderScene` skips rendering
and sets `EditorContext::NoSceneCamera`, and the viewport panel draws black
instead of the (stale) viewport texture. The editor no longer injects demo
entities into camera-less scenes.

## Project manager = relaunch, never hot-swap

`ProjectManager.hpp` (New / Open / Open Recent) only *publishes*
`ProjectSwitchRequestedEvent`. `EditorLayer` shows the save/discard/cancel
prompt and calls `Application::RequestRelaunch({absPath})`; `EntryPoint.cpp`
copies the args, destroys the app and logger, then `OS::Relaunch` execs the
same binary. Nothing else in the engine supports swapping the active project
at runtime, so don't add an in-place path without auditing assets, the file
watcher and the renderer's pipeline asset.

- OS pickers block, so they run on a **detached** thread polled per frame
  (detached so quitting with a dialog open doesn't hang on a future).
- Popups opened at the root ID stack close any open modal. The error
  `MessageModal` is therefore drawn *inside* the New Project modal while it is
  open, otherwise a picker error would throw away the form.
- Menu items set flags; the popups are opened later from `OnImGUIRender`
  (opening from inside `BeginMenu` uses the menu's ID stack).

## Picking

- The editor injects an auxiliary pass (`editor_idpass`, R32_UINT +
  depth) through `SetAuxiliaryPipeline`. The renderer has no picking code.
- `EntityID.slang` writes `g_Object.ObjectId.x + 1`, so the cleared `0` means
  "nothing". The viewport reads back with `ReadTargetPixel` and subtracts 1.
- Readback happens in `OnImGUIRender`, *after* `OnUpdate` rendered, so it
  reads this frame's IDs. **Y is flipped** (GL origin is bottom-left).
- Integer colour targets are cleared with `glClearBufferuiv`, not
  `glClearColor`.

## Play Mode runs on a deep copy

`DeepCopyScene` clones the registry, including UUIDs, so Stop just drops the
copy. The selection is reset on toggle because `entt::entity` handles are
registry-specific. `RenderGraph::ComputeSceneVersion` folds the **scene pointer**
into its hash. Without that, swapping to a content-identical copy kept a stale
draw list with the wrong IDs.

## Hierarchy mutations are deferred

Re-parenting, creating and deleting are recorded in `m_Pending` and applied at
the end of the panel's frame. Mutating the EnTT registry while iterating a view
is undefined behaviour.

## Transforms are local

`TransformComponent` is relative to the parent. There are three consumers, and
**all three** must use world transforms: mesh draws/picking (`RenderGraph`),
lights (`RayRenderer::BeginScene`) and the play camera
(`EditorLayer::RenderScene` via `Scene::GetWorldTRS`). Non-engine code calls
the `Scene` API, not `TransformUtils.hpp`, because the include paths differ
between projects. Non-uniform parent scale plus child rotation produces shear
that Euler TRS can't represent. This is accepted.

## Closing is cancellable

`Application::OnEvent` dispatches to the layer stack **first**. If a layer
marks `WindowCloseEvent` handled, `OnWindowClose` resets GLFW's should-close
flag. The editor uses this for the Save/Exit/Cancel modal. The real quit is
`Application::Close()`. **Nothing auto-saves**, including on detach.

## Mouse/keyboard vs ImGui

`Input::IsKeyPressed` queries GLFW directly and bypasses ImGui capture. Camera
input is therefore gated on "camera mode" (Alt held, or free-cam via `` ` ``)
rather than on ImGui focus, and the `P` / `` ` `` hotkeys check
`ViewportFocused` so they don't fire while typing.

## Dock layout

The default layout is built with DockBuilder **before** `DockSpace()` and only
if the node doesn't exist yet. Otherwise it overwrites the user's saved
`imgui.ini`. The shipped default lives in `EchelonEditor/Resources/imgui.ini`
and is seeded no-clobber. To change the default, copy a build-dir `imgui.ini`
back into Resources.
