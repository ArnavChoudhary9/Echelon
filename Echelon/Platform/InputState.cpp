#include "Echelon/Platform/InputState.hpp"

#include "Echelon/Events/KeyEvents.hpp"
#include "Echelon/Events/MouseEvent.hpp"

#include <utility>

namespace Echelon {

    // Codes are checked: an unknown key arrives as -1 cast to KeyCode.
    void InputState::OnEvent(const Event& event) {
        switch (event.GetEventType()) {
            case EventType::KeyPressed: {
                const auto& key = static_cast<const KeyPressedEvent&>(event);
                if (key.GetRepeatCount() == 0 && key.GetKeyCode() >= 0 && key.GetKeyCode() < kKeys)
                    Press(key.GetKeyCode());
                break;
            }
            case EventType::KeyReleased: {
                const int key = static_cast<const KeyReleasedEvent&>(event).GetKeyCode();
                if (key >= 0 && key < kKeys) Release(key);
                break;
            }
            case EventType::MouseButtonPressed: {
                const int button = static_cast<const MouseButtonPressedEvent&>(event).GetMouseButton();
                if (button >= 0 && button < kButtons) Press(kKeys + button);
                break;
            }
            case EventType::MouseButtonReleased: {
                const int button = static_cast<const MouseButtonReleasedEvent&>(event).GetMouseButton();
                if (button >= 0 && button < kButtons) Release(kKeys + button);
                break;
            }
            case EventType::MouseScrolled: {
                const auto& scroll = static_cast<const MouseScrolledEvent&>(event);
                if (m_Open) m_Next.Scroll += glm::vec2(scroll.GetXOffset(), scroll.GetYOffset());
                break;
            }
            default:
                break;
        }
    }

    void InputState::Press(int code) {
        if (!m_Open) return;
        m_Next.Pressed.set(code);
        m_Down.set(code);
    }

    void InputState::Release(int code) {
        if (m_Open || m_Down[code]) m_Next.Released.set(code);
        m_Down.reset(code);
    }

    void InputState::SetOpen(bool open) {
        if (open == m_Open) return;
        m_Open = open;
        if (open) return;
        // m_Down has only what was pressed while open. A key held since before is let go too, if a
        // frame saw it held: not one first pressed during a pause.
        if (std::exchange(m_Seen, false)) {
            for (int key = Key::Space; key < kKeys; ++key)   // GLFW refuses the codes below Space
                if (Input::IsKeyPressed(static_cast<KeyCode>(key))) m_Next.Released.set(key);
            for (int button = 0; button < kButtons; ++button)
                if (Input::IsMouseButtonPressed(static_cast<MouseCode>(button))) m_Next.Released.set(kKeys + button);
        }
        m_Next.Released |= m_Down;
        m_Next.Pressed.reset();
        m_Next.Scroll = glm::vec2(0.0f);
        m_Down.reset();
        m_LastMouse.reset();
        m_Reopened = true;
    }

    void InputState::Discard() {
        m_Now = m_Next = {};
        m_Down.reset();
        for (Pad& pad : m_Pads) pad = { pad.Device };
        m_Reopened = true;   // what is held now is not a press
    }

    void InputState::Update() {
        m_Now = std::exchange(m_Next, {});
        m_Delta = glm::vec2(0.0f);
        if (m_Open) {
            m_Seen = true;
            const auto [x, y] = Input::GetMousePosition();
            m_Mouse = { x, y };
            if (m_LastMouse) m_Delta = m_Mouse - *m_LastMouse;
            m_LastMouse = m_Mouse;
            // The backend may not show a moved pointer until the next poll.
            if (std::exchange(m_MouseMoved, false)) m_LastMouse.reset();
        }
        UpdateGamepads();
    }

    void InputState::UpdateGamepads() {
        std::array<GamepadSample, kMaxDevices> samples;
        std::bitset<kMaxDevices> present, numbered;
        for (int device = 0; device < kMaxDevices; ++device)
            present[device] = Input::GetGamepad(device, samples[device]);

        // Free the numbers of the unplugged ones first, so a new controller takes the lowest.
        for (Pad& pad : m_Pads) {
            if (pad.Device >= 0 && !present[pad.Device]) pad.Device = -1;
            if (pad.Device >= 0) numbered.set(pad.Device);
        }
        std::bitset<kMaxGamepads> joined;
        for (int device = 0; device < kMaxDevices; ++device) {
            if (!present[device] || numbered[device]) continue;
            for (int number = 0; number < kMaxGamepads; ++number) {
                if (m_Pads[number].Device >= 0) continue;
                m_Pads[number].Device = device;
                joined.set(number);
                break;   // a fifth controller waits for a free number
            }
        }

        for (int number = 0; number < kMaxGamepads; ++number) {
            Pad& pad = m_Pads[number];
            const GamepadSample now = m_Open && pad.Device >= 0 ? samples[pad.Device] : GamepadSample{};
            const bool fresh = joined[number] || m_Reopened;
            for (int button = 0; button < Gamepad::ButtonCount; ++button) {
                pad.Pressed[button]  = !fresh && now.Buttons[button] && !pad.Down.Buttons[button];
                pad.Released[button] = pad.Down.Buttons[button] && (fresh || !now.Buttons[button]);
            }
            pad.Down  = now;
            pad.Fresh = fresh;
        }
        if (m_Open) m_Reopened = false;
    }

} // namespace Echelon
