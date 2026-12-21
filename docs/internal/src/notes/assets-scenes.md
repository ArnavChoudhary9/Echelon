# Assets, Scenes & Projects

## Handles, paths and `.meta`

`AssetManager::ImportAsset` reads `<asset>.meta` for a stable `Handle`, or
generates a fresh UUID and writes the sidecar. The asset **type always comes from
the importer registered for the extension**, never from the `.meta`.
`RefreshRegistry(Assets/)` seeds handles from existing sidecars on project
load, so scenes that store handles resolve without a path import first.

Components store both a handle and a readable `*Source` path. On change they
bump `Version` through `Invalidate()` and set `ResolveEpoch = UINT64_MAX` to
force re-resolution.

## Hot reload

The file watcher uses OS-native notifications (inotify / ReadDirectoryChangesW /
FSEvents, with a polling fallback). `AssetManager::Update()` polls it each frame and
calls `ReloadAsset`. Assets implement `ReloadFrom(fresh)` to absorb new data
**in place**, so existing `Ref`s stay valid. The asset epoch increments, and
`RayRenderer::EnsureUpToDate` clears its material cache when the epoch
changes. All of this is behind `#ifndef ECHELON_DIST`.

## Texture colour space is guessed from the file name

`TextureImporter::LooksLikeLinearData` checks the **file name only** (not the
directory, otherwise folders like `normalmaps/` mis-tag colour textures)
against hints like `normal`, `_orm`, `roughness`. The default is sRGB. A
`.meta` override is the intended long-term fix.

## Scene save only on explicit request

Scenes are written by `Project::SaveScene()` from Ctrl+S or the exit modal.
Killing the process (`timeout`, SIGKILL) skips everything. In automated runs, quit
through `Application::Close()`.

## Project recovery

`Application::InitializeProject`: argv[1] (dir or `.ehproj`), else
`./DefaultProject` relative to the **CWD**. If loading fails, a new project
is created in place. `EnsureProjectHasScene` recreates a missing start
scene **in memory only** and doesn't write an empty file. `StartScene` is
relative to `Scenes/`, and a legacy `Scenes/` prefix is stripped.

## Teardown order matters

`~Application`: ImGui shutdown → `LayerStack.Clear()` → drop project + scene →
`AssetManager::Shutdown()` (releases GPU handles) → renderer shutdown. All of
this runs while the GL context is alive. The scene is co-owned by a static
(`Project::s_ActiveProject`), so without the explicit release it would be
destroyed after the window and call `glDelete*` on a dead context.
