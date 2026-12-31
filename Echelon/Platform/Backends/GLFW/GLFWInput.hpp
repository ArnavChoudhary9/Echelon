#pragma once

/**
 * @file GLFWInput.hpp
 * @brief GLFW implementation of the Input interface.
 *
 * Queries GLFW for real-time keyboard and mouse state.
 * Requires a valid GLFWwindow* to be available (set during
 * window creation).
 */

#include "Echelon/Platform/Input.hpp"

struct GLFWwindow;

namespace Echelon {

    /** @brief GLFW's 15 buttons and 6 axes (stick y down, triggers resting at -1) as the engine's. */
    inline GamepadSample FromGLFWGamepad(const unsigned char* buttons, const float* axes)
    {
        GamepadSample sample;
        for (int i = 0; i < Gamepad::ButtonCount; ++i) sample.Buttons[i] = buttons[i] != 0;
        for (int i = 0; i < Gamepad::AxisCount; ++i) sample.Axes[i] = axes[i];
        sample.Axes[Gamepad::LeftY]        = -axes[Gamepad::LeftY];
        sample.Axes[Gamepad::RightY]       = -axes[Gamepad::RightY];
        sample.Axes[Gamepad::LeftTrigger]  = (axes[Gamepad::LeftTrigger] + 1.0f) * 0.5f;
        sample.Axes[Gamepad::RightTrigger] = (axes[Gamepad::RightTrigger] + 1.0f) * 0.5f;
        return sample;
    }

    /**
     * @brief GLFW-backed input implementation.
     *
     * All query methods delegate to glfwGetKey / glfwGetMouseButton /
     * glfwGetCursorPos using the active GLFWwindow handle.
     */
    class GLFWInput : public Input
    {
    protected:
        bool  IsKeyPressedImpl(KeyCode keycode) const override;
        bool  IsMouseButtonPressedImpl(MouseCode button) const override;
        float GetMouseXImpl() const override;
        float GetMouseYImpl() const override;
        std::pair<float, float> GetMousePositionImpl() const override;
        bool  IsWindowFocusedImpl() const override;
        void  SetCursorModeImpl(CursorMode mode) override;
        bool  GetGamepadImpl(int device, GamepadSample& sample) const override;
    };

} // namespace Echelon
