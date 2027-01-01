#pragma once

/**
 * @file Input.hpp
 * @brief Backend-agnostic input polling interface.
 *
 * Engine code queries input state through this static API rather than
 * reaching into platform libraries directly.  Each platform backend
 * provides a concrete implementation that is installed at startup.
 *
 * Usage:
 * @code
 *     if (Input::IsKeyPressed(Key::Space))
 *         player.Jump();
 *
 *     auto [mx, my] = Input::GetMousePosition();
 * @endcode
 */

#include "Echelon/Core/Base.hpp"
#include "Echelon/Core/GamepadCodes.hpp"
#include "Echelon/Core/KeyCodes.hpp"
#include "Echelon/Core/MouseCodes.hpp"
#include "Echelon/Platform/PlatformTypes.hpp"

#include <array>
#include <utility>

namespace Echelon {

    /** @brief Locked: hidden, held in place and reporting unbounded movement. */
    enum class CursorMode { Normal, Hidden, Locked };

    /** @brief A controller as read: sticks -1 to 1 with +y up, triggers 0 to 1, all zero at rest. */
    struct GamepadSample {
        std::array<bool, Gamepad::ButtonCount> Buttons{};
        std::array<float, Gamepad::AxisCount>  Axes{};
    };

    /**
     * @brief Backend-agnostic input abstraction.
     *
     * The Input class provides a static interface for querying the current
     * state of keyboard and mouse input.  It delegates to a platform-specific
     * implementation that is created via Input::Create() and installed as
     * the singleton instance.
     *
     * Supported input types:
     *   - Keyboard key state
     *   - Mouse button state
     *   - Mouse position (absolute)
     *   - Mouse scroll (via events)
     */
    class Input
    {
    public:
        // Reset the singleton when the installed backend is destroyed, so the static
        // query API can't dereference a dangling pointer after teardown.
        virtual ~Input() { if (s_Instance == this) s_Instance = nullptr; }

        // ---- Static query API (delegates to the installed backend) ----

        /**
         * @brief Query whether a keyboard key is currently pressed.
         * @param keycode Engine-defined key code (see KeyCodes.hpp).
         * @return True if the key is held down.
         */
        static bool IsKeyPressed(KeyCode keycode)
        {
            return s_Instance && s_Instance->IsKeyPressedImpl(keycode);
        }

        /**
         * @brief Query whether a mouse button is currently pressed.
         * @param button Engine-defined mouse button code (see MouseCodes.hpp).
         * @return True if the button is held down.
         */
        static bool IsMouseButtonPressed(MouseCode button)
        {
            return s_Instance && s_Instance->IsMouseButtonPressedImpl(button);
        }

        /**
         * @brief Get the current mouse X position in window coordinates.
         */
        static float GetMouseX()
        {
            return s_Instance ? s_Instance->GetMouseXImpl() : 0.0f;
        }

        /**
         * @brief Get the current mouse Y position in window coordinates.
         */
        static float GetMouseY()
        {
            return s_Instance ? s_Instance->GetMouseYImpl() : 0.0f;
        }

        /**
         * @brief Get the current mouse position as (x, y).
         */
        static std::pair<float, float> GetMousePosition()
        {
            return s_Instance ? s_Instance->GetMousePositionImpl() : std::pair<float, float>{ 0.0f, 0.0f };
        }

        /** @brief Whether the OS window has keyboard focus; true with no backend. */
        static bool IsWindowFocused()
        {
            return !s_Instance || s_Instance->IsWindowFocusedImpl();
        }

        static void SetCursorMode(CursorMode mode)
        {
            if (s_Instance) s_Instance->SetCursorModeImpl(mode);
        }

        /**
         * @brief Read the controller in backend slot @p device. False if there is none, or it is not a
         *        gamepad. The slot is not the controller number: InputState hands those out.
         */
        static bool GetGamepad(int device, GamepadSample& sample)
        {
            return s_Instance && s_Instance->GetGamepadImpl(device, sample);
        }

        // ---- Factory ----

        /**
         * @brief Create and install the platform-specific Input backend.
         *
         * Called once during Application initialisation.  After this call
         * all static query methods are valid.
         *
         * @param backend The platform backend to use for input.
         * @return Scope<Input> Owning pointer (also stored internally).
         */
        static Scope<Input> Create(PlatformBackend backend = PlatformBackend::GLFW);

    protected:
        /** @brief Installs the backend; tests install a fake one this way. */
        Input() { s_Instance = this; }

        // ---- Implementation hooks (overridden by backends) ----

        virtual bool  IsKeyPressedImpl(KeyCode keycode) const = 0;
        virtual bool  IsMouseButtonPressedImpl(MouseCode button) const = 0;
        virtual float GetMouseXImpl() const = 0;
        virtual float GetMouseYImpl() const = 0;
        virtual std::pair<float, float> GetMousePositionImpl() const = 0;
        virtual bool  IsWindowFocusedImpl() const = 0;
        virtual void  SetCursorModeImpl(CursorMode mode) = 0;
        virtual bool  GetGamepadImpl(int /*device*/, GamepadSample& /*sample*/) const { return false; }

    private:
        /** @brief The currently installed input backend (singleton). */
        static Input* s_Instance;
    };

} // namespace Echelon
