#pragma once

/**
 * @file InputState.hpp
 * @brief One frame's input: what is held, what went down or up, and the controllers.
 *
 * The owner passes it every input event (OnEvent) and calls Update once a frame; the queries then
 * describe that frame. Presses and releases of keys and mouse buttons come from the events, so a tap
 * between two frames is not lost. Held keys and buttons are asked of the Input backend. Controllers
 * have no events: they are sampled by Update and compared with the frame before.
 */

#include "Echelon/Platform/Input.hpp"

#include <glm/vec2.hpp>

#include <array>
#include <bitset>
#include <optional>

namespace Echelon {

    class Event;

    class ENGINE_API InputState {
    public:
        static constexpr int kMaxGamepads = 4;    ///< controller numbers 0 to 3
        static constexpr int kMaxDevices  = 16;   ///< backend slots looked at

        /** @brief A key or mouse button press, release or scroll. Key repeats are not presses. */
        void OnEvent(const Event& event);
        /** @brief Start a frame. */
        void Update();

        /**
         * @brief While closed everything reads as up, and presses and scroll are not recorded.
         *        Closing releases what was down; what is still held on reopening is not a press.
         */
        void SetOpen(bool open);
        /** @brief Forget presses and releases; controller numbers stay. */
        void Discard();
        /** @brief The pointer was moved by us (cursor mode): the next delta is zero. */
        void ResetMouse() { m_LastMouse.reset(); m_MouseMoved = true; }

        bool KeyDown(KeyCode key) const { return m_Open && Input::IsKeyPressed(key); }
        bool KeyPressed(KeyCode key) const { return key < kKeys && m_Now.Pressed[key]; }
        bool KeyReleased(KeyCode key) const { return key < kKeys && m_Now.Released[key]; }
        bool MouseDown(MouseCode button) const { return m_Open && Input::IsMouseButtonPressed(button); }
        bool MousePressed(MouseCode button) const { return button < kButtons && m_Now.Pressed[kKeys + button]; }
        bool MouseReleased(MouseCode button) const { return button < kButtons && m_Now.Released[kKeys + button]; }

        /** @brief In window coordinates; keeps its last value while closed. */
        glm::vec2 MousePosition() const { return m_Mouse; }
        /** @brief Movement since the last frame, +y down. */
        glm::vec2 MouseDelta() const { return m_Delta; }
        /** @brief Wheel steps this frame, +y away from the user. */
        glm::vec2 Scroll() const { return m_Now.Scroll; }

        // A pad is a controller number; one out of range or not connected reads as at rest.
        bool GamepadConnected(int pad) const { return Valid(pad) && m_Pads[pad].Device >= 0; }
        /** @brief Just connected, or input just reopened: what is down now is not a press, what was is released. */
        bool GamepadFresh(int pad) const { return Valid(pad) && m_Pads[pad].Fresh; }
        bool GamepadDown(int pad, Gamepad::Button button) const { return Valid(pad) && m_Pads[pad].Down.Buttons[button]; }
        bool GamepadPressed(int pad, Gamepad::Button button) const { return Valid(pad) && m_Pads[pad].Pressed[button]; }
        bool GamepadReleased(int pad, Gamepad::Button button) const { return Valid(pad) && m_Pads[pad].Released[button]; }
        /** @brief Sticks -1 to 1 with +y up, triggers 0 to 1; no dead zone. */
        float GamepadAxis(int pad, Gamepad::Axis axis) const { return Valid(pad) ? m_Pads[pad].Down.Axes[axis] : 0.0f; }

    private:
        static constexpr int kKeys    = Key::Menu + 1;
        static constexpr int kButtons = Mouse::ButtonLast + 1;
        using Codes = std::bitset<kKeys + kButtons>;   // keys, then mouse buttons

        static bool Valid(int pad) { return pad >= 0 && pad < kMaxGamepads; }
        void Press(int code);
        void Release(int code);
        void UpdateGamepads();

        struct Frame {
            Codes     Pressed, Released;
            glm::vec2 Scroll{ 0.0f };
        };
        struct Pad {
            int           Device = -1;
            GamepadSample Down;   // as read: at rest while closed
            bool          Fresh = false;
            std::bitset<Gamepad::ButtonCount> Pressed, Released;
        };

        Frame m_Now, m_Next;   // this frame's, and what arrived since
        Codes m_Down;          // pressed while open and not yet released
        std::array<Pad, kMaxGamepads> m_Pads;
        glm::vec2 m_Mouse{ 0.0f }, m_Delta{ 0.0f };
        std::optional<glm::vec2> m_LastMouse;   // none: the next delta is zero
        bool m_MouseMoved = false;
        bool m_Seen       = false;   // a frame ran since opening
        bool m_Open       = true;
        bool m_Reopened   = true;   // no controller presses at the next Update
    };

} // namespace Echelon
