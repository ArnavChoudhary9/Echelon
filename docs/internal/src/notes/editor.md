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

## Themes

`Theme.hpp` holds every colour and size the panels use; panels read `g_Theme` and
have none of their own. A theme is one file in `Themes/` that registers itself, so
deleting the file removes it. `EditorLayer::ApplyTheme` runs in `OnUpdate`: ImGui's
style must not change while a frame is being built.

- `kDefaultTheme` (Graphite) is used until the user picks one, and for an unknown saved name.
- **Classic** is the original look, built on the style `ImGuiManager` sets. `Theme::Classic`
  switches its old icons and row layout.
- Sizes are for a 100 % display and scaled *half way* to the display's scale.
- ImGui can't round docked panels or underline a tab, so `FinishDockedPanels` draws
  that over the dock nodes at the end of the frame.
- `EditorLookThemeTests` checks every theme's text contrast (4.5:1).

## Content Browser previews

- **Images** (`ImageThumbnails.hpp`) are decoded from the file on a worker thread, one at a
  time, never through the `AssetManager`: that would upload the full-size texture and
  write a `.meta` just from browsing.
- **Materials** (`MaterialPreviews.hpp`) are drawn by `RendererAPI::RenderMaterialPreview`,
  one per frame. The material itself stays out of the `AssetManager`; its template and
  textures don't, but `AssetManager::LookOnly` keeps them from getting a `.meta` until they
  are really used.
- `PreviewCache` keeps failures as well, so a broken file is tried (and logged) once
  until it changes.
- `PreviewFiles` keeps both as PNGs in `~/.cache/Echelon/previews` (`$XDG_CACHE_HOME`, at most
  64 MB), so later runs neither decode nor draw. The size and time of every file involved stand
  behind the PNG's data; for materials that includes the template, shaders with their imports,
  textures, the pipeline and all of the renderer's folder. A material preview is *not* kept if
  one of those (not the material) changed since the editor started: what is loaded may differ
  from the file. The next start draws it once more.
- The log says `[Preview] Decoded`, `Drawn` or `Loaded from the cache` at Debug level.

## Project manager = relaunch, never hot-swap

`ProjectManager.hpp` (New / Open / Open Recent) only *publishes*
`ProjectSwitchRequestedEvent`. `EditorLayer` shows the save/discard/cancel
prompt and calls `Application::RequestRelaunch({absPath})`; `EntryPoint.cpp`
copies the args, destroys the app and logger, then `OS::Relaunch` execs the
same binary. In an AppImage it execs `$APPIMAGE` instead, with the variables and paths of the
old mount removed and descriptors closed, so that mount can go away; `$APPIMAGE` counts only
if `$APPDIR` contains our executable. Nothing else in the engine supports swapping the active project
at runtime, so don't add an in-place path without auditing assets, the file
watcher and the renderer's pipeline asset.

- OS pickers block, so they run on a **detached** thread polled per frame
  (detached so quitting with a dialog open doesn't hang on a future).
- Popups opened at the root ID stack close any open modal, so errors inside
  the New Project modal are an inline red line, not a popup (which would throw
  away the form). See [focus policy](#focus-policy) for the rest.
- Menu items set flags; the popups are opened later from `OnImGUIRender`
  (opening from inside `BeginMenu` uses the menu's ID stack).

## Picking

- `ViewportPanel` asks `RendererAPI::Pick(x, y)`. `std::nullopt` (cannot tell) keeps
  the selection, `entt::null` (background) clears it. Entity 0 is valid.
- `BaseRenderer` (so Ray and Toon) draws an id pass (R32_UINT + depth) **only when asked**, outside the pass graph,
  from the last frame's draw list and view. `EntityID.slang` writes
  `g_Object.ObjectId.x + 1`, so the cleared `0` means "nothing". The Compute
  renderer instead reads back an id buffer its shader writes.
- The call comes from `OnImGUIRender`, *after* `OnUpdate` rendered, so it matches
  the picture on screen. **Rows count from the bottom** (GL origin), ImGui's from the top.
- Integer colour targets are cleared with `glClearBufferuiv`, not
  `glClearColor`.

## Play Mode runs on a deep copy

`Scene::Copy` clones the registry, including UUIDs (a new component must be added
there), so Stop just drops the copy. `SceneRuntime` runs it: each tick the due
fixed updates, then one update. Stop the runtime before releasing the copy. The selection is reset on toggle because `entt::entity` handles are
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
lights (`BaseRenderer::UploadLights`) and the play camera
(`GetPrimaryCameraView` via `Scene::GetWorldTRS`). Non-engine code calls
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
`ViewportFocused` so they don't fire while typing. Ctrl+S, Ctrl+O and
Ctrl+Shift+N work outside the viewport too, so they check
`EditorContext::ConsoleInputActive`, which `ConsolePanel` writes every frame.
They are deliberately **not** gated on `io.WantTextInput`: Ctrl+S would then
silently stop saving while, say, an entity is being renamed.

The fly keys (WASD/QE) do check `WantTextInput`, because free-cam stays on while
typing in a panel. The mouse wheel moves the camera only while
`ViewportHovered`, so scrolling the Console doesn't.

## Input panel

- While it waits for a press, `EditorContext::BindingInput` turns off the camera and ImGui's keyboard
  navigation, and the panel marks key presses handled: it is an overlay above `EditorLayer`, so its
  shortcuts never see them. The flag stays up until the bound key is released, or ImGui would act on
  the same Space or Enter and the camera on a held Alt or W.
- It compares a `FileStamp` each frame and before each write, so it never writes over an outside edit.
- Its rows are known by position, so their ImGui IDs include how often the file was read: a field
  being edited during an outside change is dropped, not written into whatever took its row. The file
  is also read again after the panel was hidden, to drop a half-typed name.
- ImGui (1.93) carries a table column's place over by its *name*. Two tables with the same ID and
  the same names in another order come out reordered: give them different IDs.

## Debug console

```text
spdlog loggers (ECHELON, renderer's tag, app) → LogBuffer sink → ConsolePanel polls ReadSince
ConsolePanel input line → Console::Execute → command, else fallback
command replies → Console::Print → LogBuffer::Push (source "Console", no spdlog)
```

The design and its rationale are in the [plan](../plans/debug-console.md).

### The panel polls; the sink never publishes

A spdlog sink runs on **whichever thread logged**. `EventBus` delivery is
immediate, so publishing from the sink would run panel code, and ImGui, on that
thread. The sink therefore only stores the entry in `LogBuffer` (a locked ring
buffer, 5000 entries), and `ConsolePanel` calls `ReadSince(lastSeq)` once a
frame on the main thread. Two useful side effects: lines logged before the
panel existed still show up, and **Clear** only drops the panel's own copy.

Don't add a "new log line" event. If something else needs log lines, give it
its own `lastSeq` and poll.

### Rows and the details area

- The list clipper needs rows of one height, so a row shows one line; the rest is in the details.
- The details show a **copy** of the clicked entry: the list drops old rows. A collapsed row
  matches it by what `RebuildRows` merges on, so the highlight survives Collapse being switched.
- Rows select on press: in a full list that is being logged to they move under the mouse, and a
  release would land on another row. The second press of a double click is ignored, or it would close
  what the first opened.
- The frame after the details open, the list scrolls so the clicked row stays in view. Once the list
  holds 5000 entries it still slides away while lines arrive.
- Opening the details shrinks the list, which ImGui reports as scrolled up. `m_AtBottom` is carried
  over a height change so auto-scroll goes on.

### Why `Console` is in the engine

`Echelon/Console` is only a command registry with no UI. The engine, a renderer
or a game can register commands without knowing about the editor, and a shipped
game can put its own input line on top. The panel registers `clear` itself,
because that is panel state. `Execute` is main thread only.

`LogBuffer::Get()` and the registry live in `.cpp` files so there is **one**
instance across the engine, the renderer plugin and the executable. Moving
either into a header can give each `.so` its own copy.

The registry holds `std::function`s, so a **plugin must `Unregister` its commands
and clear its fallback (`SetFallback(nullptr)`) before it is unloaded**.
Otherwise the registry keeps pointers to code that no longer exists.

`LogBuffer::Get()` is a deliberate leak (`new`, never deleted): loggers and
threads may still log during static teardown.

### Replies are not log lines

Commands answer with `Console::Print`, which pushes straight into `LogBuffer`
as source `Console` and bypasses spdlog. So `log_level off` can't hide the reply
to `help`, and replies work in Dist. The cost is that they never reach the
terminal or the log files. Use `ECHELON_LOG_*` in a command only for something
that belongs in the log. Submitting a line (or a `ShowConsoleEvent`)
calls `Reveal()`: it undoes any filter or search hiding the line and scrolls to it.

### Dist

`LogBuffer` and `Console` are **not** compiled out in Dist, but the
`ECHELON_LOG_*` / `RENDERER_LOG_*` macros still are. Command replies still work, since
they go through `Console::Print`; what's missing is the engine's and renderer's
log lines. The application's own `Logger` isn't a macro, so its lines remain.

### Focus policy

Focus the Console (`PublishEvent(ShowConsoleEvent{})`) only when **an action
the user started** fails, such as Open Project…. Background errors, such as a
shader that keeps failing to hot-reload, are only logged: the tab's error count
goes up and focus stays where it was.

Exception: a panel behind a modal can't be seen. Browse… and Create failures in
the New Project modal are shown inline **and** printed to the Console, without
focusing it. Project errors use `Console::Print`, not `ECHELON_LOG_ERROR`, so
`log_level` and Dist can't hide them; they are not in the engine log (`ECHELON-<executable>.log`).

### The renderer's logger shares the core logger's sinks

A renderer on the base logs through `RENDERER_LOG_*` (`RendererBase/RendererLog.hpp`), which makes it a separate
source. The logger is created in `BaseRenderer::Init`, tagged with the renderer's name, and copies the core
logger's sinks (`Logger::AddSinksFrom`) and its level (`CopyLevelFrom`; a new
logger starts at trace). Don't give it its own `FileSink(EngineLogFile())`: `FileSink` opens with truncate, so that would wipe
everything logged so far. It is reset in `Shutdown()`, or when `Init` fails;
outside that window the macros fall back to the core logger.

### The `###Console` window ID

The tab title changes (`Console  W2 E1`), and ImGui derives a window's ID, and
so its dock slot in `imgui.ini`, from the title. Everything after `###` is the
ID on its own, so `Console  W2 E1###Console` stays docked. The counts are ASCII
because the editor font (OpenSans) has no warning or cross symbols.

The first time, the Console docks into the Content Browser's node:
that panel records its dock ID in `EditorContext::ContentBrowserDockId`, so the
Console must be pushed **after** it. This is done in code rather than in the
seeded `imgui.ini`, which never overwrites an existing one.

### Where AngelScript plugs in

None of this needs a change to the console:

- **Output**: a `Logger("Script")` with `LogBuffer::Get().GetSink()` added
  appears as a new source. Script errors can carry the script's own
  `file:line`.
- **Typed code**: `Console::SetFallback` receives any line whose first word
  isn't a registered command. Return `true` if it was handled; `false` gives
  the usual "unknown command" warning.
- **Commands from scripts**: bind `Console::Register`.

## Dock layout

The default layout is built with DockBuilder **before** `DockSpace()` and only
if the node doesn't exist yet. Otherwise it overwrites the user's saved
`imgui.ini`. That is `<OS::GetUserConfigDir()>/imgui.ini`, copied on first run from the one beside the
executable, which the build seeds no-clobber from `EchelonEditor/Resources/imgui.ini`.
To change the default, copy your own `imgui.ini` back into Resources.

## Viewport handles (ImGuizmo)

`Vendor/ImGuizmo` is compiled into the editor only; `Gizmo.hpp` draws, `GizmoLogic.hpp` holds what is tested.

- `ImGuizmo::BeginFrame()` once a frame (`EditorLayer::OnImGUIBegin`), or no handle can be hovered after the first.
- The picture is an `ImGui::Image`, which has no ID, so dragging on it moves a floating window. The Viewport gets
  `NoMove` while the mouse is on a handle. Don't lay an invisible button over the picture: ImGuizmo won't start a
  drag while any item is hovered.
- For the same reason a strip button lying over a handle takes the click.
- A drag stands still over another window unless it is passed to `SetAlternativeWindow`, and a release there is
  never reported: `Gizmo::Draw` ends the drag itself.
- Cancelling restores the transform and keeps ImGuizmo disabled until the button is released.
- Only the edited part is written back. Scale is start × factor, so mirrored entities stay mirrored;
  `glm::decompose` would flip them on rotate.
- A drag is applied only while `ImGui::IsMousePosValid()`: on focus loss ImGui sets the mouse to `-FLT_MAX`,
  and the move handle turned that into NaN.
- A mirrored entity is shown to the rotate handle unmirrored, or its local rings turn against the mouse.
- Settings are in `<config>/gizmo.yaml`, not `editor.yaml`, which the theme code rewrites.

## Light and camera icons and shapes

`SceneIcons.hpp` draws, `GizmoShapes.hpp` holds what is tested.

- `LightPoseOf` copies the direction rule of `BaseRenderer::UploadLights` and the Compute renderer (rotation X and
  Y only, parent's matrix including its scale). Change them together.
- `cc.Cam` is placed only by `GetPrimaryCameraView`, so it is stale in edit mode: `PlacedCamera` works on a copy.
- Icons are drawn before the handles (which go on top) but clicked after them and the strip.
