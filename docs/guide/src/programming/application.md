# Building Your Own Application

Most game logic fits in [scripts](../scripting/writing-scripts.md). For what they
can't do, you write C++ and compile it into your own **application**. The editor is itself an application (`EchelonEditor/`),
and yours is built the same way.

## How applications are structured

- `Application` owns the window, the main loop, the active project and the
  renderer. You subclass it once.
- Your logic lives in **layers**. Every frame, each layer gets `OnUpdate(dt)`
  and receives input events through `OnEvent`.
- An **overlay** is a layer that can also draw Dear ImGui UI. Overlays always
  sit above normal layers, and their UI is drawn on top of your rendered scene.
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
2. remove the lines that copy editor-only files (`EditorResources`, `imgui.ini`)
   if you don't need them.

Keep the `EntryPoint.cpp` line in `files`, the `links { "Echelon" }` line, the
`UseRenderers(...)` line (it builds and copies the renderers and sets the default
one) and the post-build copies of the engine and Slang runtime.

## 2. Write the application

`MyGame/MyGame.cpp`:

```cpp
#include "Echelon/Echelon.hpp"
using namespace Echelon;

class GameLayer : public Layer {
public:
    void OnAttach() override {
        // Without a position and projection the camera sees nothing.
        m_Camera.SetPerspective(55.0f, 0.1f, 1000.0f);
        m_Camera.SetViewportSize(1280, 720);
        m_Camera.SetPosition({ 0.0f, 7.0f, 10.0f });
        m_Camera.SetRotation({ -30.0f, 0.0f, 0.0f });   // pitch down, degrees
        ECHELON_LOG_INFO("Game started");
    }
    void OnDetach() override {}

    void OnUpdate(float dt) override {
        auto project = Application::Get().GetProject();
        Ref<Scene> scene = project ? project->GetCurrentScene() : nullptr;
        if (!scene) return;

        // ... game logic: move entities, read input, etc. ...

        RenderView view;
        view.View       = m_Camera.GetViewMatrix();
        view.Projection = m_Camera.GetProjectionMatrix();
        Renderer::Get().Render(scene, view);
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

`Render` draws into a texture that the engine owns and copies onto the window
after `OnUpdate`. It starts at the window's size; `OnResize` changes the size, and
the copy is scaled if the two differ. In a frame without a `Render` call the
window keeps the last picture (black if there is none yet). To show the picture
yourself, for example in a Dear ImGui panel like the editor does, call
`Renderer::Get().SetWindowOutput(false)` and use `Renderer::Get().GetOutput()`.

## 3. Build and run it

```bash
Vendor/premake5 gmake --project=MyGame
make config=debug
cd bin/Debug-linux-x86_64/MyGame
./MyGame /path/to/MyGameProject
```

Without the argument, the app opens (or creates) `./DefaultProject`. To decide that yourself,
set `config.OpenDefaultProject` to a function that returns the project. Logs go to
`~/.local/state/Echelon/`.

## Frame order

Every frame the engine:

1. polls window and input events (delivered to layers top-down via `OnEvent`);
2. hot-reloads changed assets;
3. calls `OnUpdate(dt)` on every layer, bottom-up;
4. clears the window and copies the rendered picture onto it;
5. runs Dear ImGui: every overlay's `OnImGUIBegin`, then every `OnImGUIRender`,
   then every `OnImGUIEnd`;
6. presents the frame.

`dt` is the duration of the previous frame in seconds.
