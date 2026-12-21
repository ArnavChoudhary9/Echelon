# Building Your Own Application

Echelon has no scripting language. Game code is C++ that you compile into
your own **application**. The editor is itself an application (`EchelonEditor/`),
and yours is built the same way.

## How applications are structured

- `Application` owns the window, the main loop, the active project and the
  renderer. You subclass it once.
- Your logic lives in **layers**. Every frame, each layer gets `OnUpdate(dt)`
  and receives input events through `OnEvent`.
- An **overlay** is a layer that can also draw Dear ImGui UI. Overlays always
  sit above normal layers.
- The engine provides `main()`. You provide one function,
  `CreateApplication`, that builds your application.

## 1. Create the project folder

Make a top-level folder next to `EchelonEditor/`, for example `MyGame/`, and
start its `premake5.lua` from a copy of `EchelonEditor/premake5.lua`:

```bash
mkdir MyGame
cp EchelonEditor/premake5.lua MyGame/premake5.lua
```

In the copy:

1. change `project "EchelonEditor"` to `project "MyGame"` (it **must** match the
   folder name);
2. remove the lines that copy editor-only files (`EchelonEditor/Shaders`,
   `EditorResources`, `imgui.ini`) if you don't need them.

Keep the `EntryPoint.cpp` line in `files`, the `links { "Echelon" }` line and
the post-build copies of the engine, renderer, Slang runtime and shaders.

## 2. Write the application

`MyGame/MyGame.cpp`:

```cpp
#include "Echelon/Echelon.hpp"
using namespace Echelon;

class GameLayer : public Layer {
public:
    void OnAttach() override {
        ECHELON_LOG_INFO("Game started");
    }
    void OnDetach() override {}

    void OnUpdate(float dt) override {
        auto project = Application::Get().GetProject();
        Ref<Scene> scene = project ? project->GetCurrentScene() : nullptr;
        if (!scene) return;

        // ... game logic: move entities, read input, etc. ...

        RenderScene(scene);
    }

    void OnEvent(Event& event) override {
        EventDispatcher d(event);
        d.Dispatch<WindowResizeEvent>([this](WindowResizeEvent& e) {
            if (e.GetWidth() > 0 && e.GetHeight() > 0) {
                Renderer::Get().OnResize(e.GetWidth(), e.GetHeight());
                m_Camera.SetViewportSize(e.GetWidth(), e.GetHeight());
            }
            return false;
        });
    }

private:
    void RenderScene(const Ref<Scene>& scene) {
        RendererAPI* r = Renderer::Get().GetActive();
        if (!r) return;
        ClearValue clear;
        clear.Color = { 0.1f, 0.1f, 0.12f, 1.0f };
        r->BeginFrame(m_Camera.GetViewMatrix(), m_Camera.GetProjectionMatrix(), clear);
        r->BeginScene(scene);
        r->RenderScene(scene);
        r->EndScene();
        r->EndFrame();
    }

    Camera m_Camera;
};

class MyGame : public Application {
public:
    MyGame(ApplicationConfig& config) : Application(config) {
        PushLayer(CreateRef<GameLayer>());
    }
};

Scope<Application> CreateApplication(ApplicationCommandLineArgs& args) {
    ApplicationConfig config;
    config.Name = "My Game";
    config.Args = args;                 // argv[1] = project path
    config.WindowDimensions = { 1280, 720 };
    return CreateScope<MyGame>(config);
}
```

In a real game you'd use the scene's **Primary** camera (see how the editor
does it in `EchelonEditor/EditorLayer.hpp`, `RenderScene()`), or position
`m_Camera` with `SetPosition` / `SetRotation`.

> **Known issue: the screen gets cleared before the UI is drawn.** The engine
> always starts Dear ImGui, and the UI pass clears the window before drawing.
> Anything rendered directly to the screen is wiped. Until this is fixed,
> render **offscreen** and show the result as a full-window image from an
> overlay, as the editor does:
>
> ```cpp
> // once, e.g. in OnAttach:
> Renderer::Get().GetActive()->SetViewportTarget(true);
>
> // every frame, in an Overlay's OnImGUIRender():
> auto tex = Renderer::Get().GetActive()->GetViewportTexture();
> ImGui::SetNextWindowPos({0, 0});
> ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
> ImGui::Begin("##game", nullptr, ImGuiWindowFlags_NoDecoration |
>                                 ImGuiWindowFlags_NoBackground);
> ImGui::Image((ImTextureID)tex->GetNativeHandle(), ImGui::GetContentRegionAvail(),
>              {0, 1}, {1, 0});                  // flip V for OpenGL
> ImGui::End();
> ```
>
> Include `imgui.h` (and `Echelon/ImGui/Panel.hpp` if you want the `Panel`
> helper base class) in UI code.

## 3. Build and run it

```bash
Vendor/premake5 gmake --project=MyGame
make config=debug
cd bin/Debug-linux-x86_64/MyGame
./MyGame /path/to/MyGameProject
```

Without the argument, the app opens (or creates) `./DefaultProject`.

## Frame order

Every frame the engine:

1. polls window and input events (delivered to layers top-down via `OnEvent`);
2. hot-reloads changed assets;
3. calls `OnUpdate(dt)` on every layer, bottom-up;
4. runs Dear ImGui: every overlay's `OnImGUIBegin`, then every `OnImGUIRender`,
   then every `OnImGUIEnd`;
5. presents the frame.

`dt` is the duration of the previous frame in seconds.
