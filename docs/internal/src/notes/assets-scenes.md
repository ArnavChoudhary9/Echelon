# Assets, Scenes & Projects

## Handles, paths and `.meta`

`AssetManager::ImportAsset` reads `<asset>.meta` for a stable `Handle`, or
generates a fresh UUID and writes the sidecar. Files the renderer ships are the exception: the install
folder can be read-only, so their handle is derived from the renderer and file name (`ShippedHandle`)
and a `.meta` beside them is ignored. The asset **type always comes from
the importer registered for the extension**, never from the `.meta`.
`RefreshRegistry(Assets/)` seeds handles from existing sidecars on project
load, so scenes that store handles resolve without a path import first.

`ResolveAssetFile` decides which files may be loaded or get a `.meta`: regular
files with a known importer whose canonical path is inside `Assets/` or
the selected renderer's `Shaders/`. Scenes may be anywhere in the project, because
`Project::OpenScene` passes absolute `Scenes/` paths through `GetHandle`.
The registry is keyed by canonical path.

A handle belongs to one file. If its owner still exists and its `.meta` still
says so, another file with that handle is a copy and gets a new one; otherwise
the asset was moved and keeps it.

Components store both a handle and a readable `*Source` path. On change they
bump `Version` through `Invalidate()` and set `ResolveEpoch = UINT64_MAX` to
force re-resolution. `ResolveSceneAssets` (`Scene/SceneAssets.cpp`) runs before
every render and fills `RuntimeMesh` / `RuntimeMaterial` for all entities, at most
one attempt per reference and asset epoch. Renderers only read the result.

## Hot reload

The file watcher uses OS-native notifications (inotify / ReadDirectoryChangesW /
FSEvents, with a polling fallback). `AssetManager::Update()` polls it each frame and
calls `ReloadAsset`. Assets implement `ReloadFrom(fresh)` to absorb new data
**in place**, so existing `Ref`s stay valid. The asset epoch increments, and
`BaseRenderer::EnsureUpToDate` clears its material cache when the epoch
changes. The watcher is behind `#ifndef ECHELON_DIST`.

A load that fails is remembered (`m_Failed`), or every object would recompile a
broken shader on every draw-list rebuild. So is a shader that compiles but does not
link, although its asset exists. It is tried again when the epoch changes, or when
`Update()`, which looks at one failed asset per frame, sees another time, size or mode
on the asset's file or on any file its importer read *or looked for*
(`ImportResult::GetInputs`). So a shader recovers when a missing import appears,
although nothing watches that file. A material whose template or shader file does not exist has
no failed asset; `MaterialCache::FoundMissing()` looks for those files.

## What a shader may read

Slang reads every `#include` and `import` through `ShaderFiles` (`ShaderImporter.cpp`),
which allows the resolved path only inside the shader's own folder, the project or an
installed renderer's `Shaders/`.

## Texture colour space is guessed from the file name

`TextureImporter::LooksLikeLinearData` checks the **file name only** (not the
directory, otherwise folders like `normalmaps/` mis-tag colour textures)
against hints like `normal`, `_orm`, `roughness`. The default is sRGB. A
`.meta` override is the intended long-term fix.

## Scene save only on explicit request

Scenes are written by `Project::SaveScene()` from Ctrl+S or a save prompt (exit, switch
project, open scene).
`Project` remembers a hash of the file as it last loaded or wrote it. If the file differs at the next
save, `BackupFile` keeps it first; without a backup nothing is written.
`Material::Unsaved` blocks a hot reload from replacing edits; `MaterialEdits.hpp` saves them
and holds the pre-Play copies. When the main loop throws, `Recovery.hpp` writes copies to the
state folder, one folder per editor instance, so another editor of the same project never removes
it (`.tmp` and `.kept` folders are not offered). Debug builds only:
`ECHELON_TEST_CRASH_FILE=<path>` throws once that file appears.
Anything written for a project goes through `Project::UnconfirmedTarget`: what a link leads out of
the project is only written after the user confirms (scenes) or not at all.
Saves that would leave the project through a link need `Project::ConfirmOutsideSave`.
Killing the process (`timeout`, SIGKILL) skips everything. In automated runs, quit
through `Application::Close()`.

## Project recovery

`Application::InitializeProject`: argv[1] (dir or `.ehproj`), else `ApplicationConfig::OpenDefaultProject`,
else `./DefaultProject` relative to the **CWD**. The editor sets the callback (`StartupProject.hpp`): most
recent project, else the user's copy of the sample. It uses `Project::Open`, which only loads, because
`Project::LoadOrCreate` creates a
new project in place if no `.ehproj` in the folder loads, after moving the
unreadable ones to `.bak`. It returns null if nothing can be written: `GetProject()` can be null.

`Project::OpenStartScene` replaces a missing start scene **in memory only** and
doesn't write an empty file. Its path becomes the save target, so a file that
exists but doesn't load is copied to `.bak` first, and a `StartScene` outside the
project is dropped by `Load` (`IsScenePathAllowed`: symlinks may lead out, but only
to a `.ehscene`; `AssetManager::ResolveAssetFile` uses the same rule). `StartScene` is
relative to `Scenes/`; a legacy `Scenes/` prefix still resolves.

## Saves go through WriteFileAtomic

`Core/FileUtils.hpp`: write `<file>.ehtmp`, check it, rename over the target. The
watcher sees `IN_MOVED_TO` for the real name; the temporary name is not
registered, so it is ignored. Never save user files with a bare `std::ofstream`.

## New projects get a basic pipeline

`Project::Create` writes `Assets/Pipelines/Forward.ehpipeline` (one forward
pass + depth, identical to the base renderer's `DefaultForwardDesc()`) **only on create**.
Deleting it is a supported opt-out: `BaseRenderer::TryLoadPipelineAsset` checks
existence first and logs INFO, avoiding AssetManager's `Source not found`
error. The path is the base renderer's convention (`m_PipelinePath`), duplicated in core:
keep them in sync.

## Teardown order matters

`~Application`: ImGui shutdown → `LayerStack.Clear()` → drop project + scene →
`AssetManager::Shutdown()` (releases GPU handles) → renderer shutdown. All of
this runs while the GL context is alive. The scene is co-owned by a static
(`Project::s_ActiveProject`), so without the explicit release it would be
destroyed after the window and call `glDelete*` on a dead context.
