# Input, Events and Logging

## Polling input

```cpp
if (Input::IsKeyPressed(Key::Space))              { /* jump */ }
if (Input::IsMouseButtonPressed(Mouse::ButtonLeft)) { /* fire */ }
auto [mx, my] = Input::GetMousePosition();
```

Key names are in `Echelon/Core/KeyCodes.hpp` (`Key::A`, `Key::LeftShift`,
`Key::Escape`, …). Mouse buttons are in `Echelon/Core/MouseCodes.hpp`.

## Presses, scroll and controllers

For what happened in a frame, keep an `InputState`: give it every event and update it once a frame.

```cpp
InputState m_Input;

void OnEvent(Event& event) override { m_Input.OnEvent(event); }

void OnUpdate(float dt) override {
    m_Input.Update();   // first
    if (m_Input.KeyPressed(Key::Space))  { /* went down this frame, even if already up again */ }
    if (m_Input.KeyReleased(Key::Space)) { /* went up */ }
    float wheel = m_Input.Scroll().y;

    if (m_Input.GamepadConnected(0)) {
        float forward = m_Input.GamepadAxis(0, Gamepad::LeftY);   // -1..1, up is +
        if (m_Input.GamepadPressed(0, Gamepad::A)) { /* jump */ }
    }
}
```

It also has `MouseDown`/`MousePressed`/`MouseReleased`, `MousePosition` and `MouseDelta` (window
pixels, +y down). Key repeats are not presses. Controllers are numbered 0 to 3, the lowest free
number first; only gamepads count. Sticks are -1..1 with up positive and triggers 0..1, with no dead
zone applied. Button and axis names are in `Echelon/Core/GamepadCodes.hpp`. `SetOpen(false)` makes
everything read as released until reopened.

## Actions

`InputActions` evaluates the same [actions](../editor/input-actions.md) scripts use. Update it after
the `InputState`:

```cpp
InputActions m_Actions;

void OnAttach() override {
    std::vector<InputAction> actions;
    std::string error;
    if (ReadInputFile(Project::GetActive()->GetAssetsDirectory() / kInputFile, actions, error))
        m_Actions.SetActions(actions);
}

void OnUpdate(float dt) override {
    m_Input.Update();
    m_Actions.Update(m_Input, dt);
    if (m_Actions.Pressed("Jump")) { /* ... */ }
    glm::vec2 move = m_Actions.Axis2("Move") * dt;
}
```

Queries take an optional controller number. An unknown name reads at rest. `DefaultInputActions()`
gives a new project's actions, `Actions()` and `SetActions()` change them in code, and
`WriteInputFile` saves them. For hot reload, load the file through the `AssetManager` as an
`InputActionsAsset` and call `SetActions` with it each frame; unchanged actions are only compared.

## Input events

Events are delivered to each layer's `OnEvent`, top layer first. Return `true`
from a handler to mark the event handled and stop it reaching lower layers.

```cpp
void OnEvent(Event& event) override {
    EventDispatcher d(event);
    d.Dispatch<KeyPressedEvent>([](KeyPressedEvent& e) {
        if (e.GetKeyCode() == Key::Escape && e.GetRepeatCount() == 0) {
            Application::Get().Close();
            return true;
        }
        return false;
    });
}
```

Available events: `WindowResizeEvent`, `WindowCloseEvent`,
`KeyPressedEvent`, `KeyReleasedEvent`, `KeyTypedEvent`, `MouseMovedEvent`,
`MouseScrolledEvent`, `MouseButtonPressedEvent`, `MouseButtonReleasedEvent`.

Handling `WindowCloseEvent` and returning `true` **cancels** the close. The
editor uses this to ask "save before exit?".

## Messages between your systems (EventBus)

For game-level messages (*enemy died*, *level finished*), use the message
bus. Any copyable struct can be a message:

```cpp
struct EnemyDied { UUID Enemy; int Score; };

// subscribe; keep the returned object alive as long as you want messages
ScopedSubscription m_Sub = OnMessage<EnemyDied>([this](const EnemyDied& m) {
    m_Score += m.Score;
});

// publish from anywhere
PublishEvent(EnemyDied{ id, 100 });
```

Delivery is immediate and in subscription order.

## Logging

```cpp
ECHELON_LOG_TRACE("very chatty: {}", value);
ECHELON_LOG_DEBUG("debug detail");
ECHELON_LOG_INFO("Loaded level {}", name);
ECHELON_LOG_WARN("Low health: {}", hp);
ECHELON_LOG_ERROR("Could not open {}", path);
ECHELON_LOG_FATAL("Unrecoverable");
```

Messages use `{}` placeholders (fmt style). They go to the terminal, to
`ECHELON-<program>.log` (`ECHELON-EchelonEditor.log` for the editor),
and to the editor's [Console](../editor/console.md), where the
tooltip shows the file and line of the call. In **Dist** builds every logging macro compiles to nothing.

## Profiling

Debug builds, and Release builds started with `ECHELON_PROFILE=1`, record Chrome-trace profiles of
startup, runtime and shutdown (`~/.local/state/Echelon/profile_*.json`). Add your own scopes:

```cpp
void OnUpdate(float dt) override {
    ECHELON_PROFILE_FUNCTION();
    {
        ECHELON_PROFILE_SCOPE("AI");
        UpdateAI(dt);
    }
}
```

Open the files in [Perfetto](https://ui.perfetto.dev) or `chrome://tracing`.
