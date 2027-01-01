#pragma once

/**
 * @file InputActions.hpp
 * @brief Named actions ("Jump", "Move") read from keys, buttons, mouse and controllers.
 *
 * The actions are data, normally the project's Assets/Input.ehinput. InputActions evaluates them
 * against an InputState once a frame; the queries then describe that frame. A C++ application uses it
 * like this, after InputState::Update():
 * @code
 *     m_Actions.Update(m_Input, dt);
 *     if (m_Actions.Pressed("Jump")) { ... }
 *     position += m_Actions.Axis2("Move") * speed * dt;
 * @endcode
 *
 * To change the file: ReadInputFile, edit the vector, WriteInputFile.
 */

#include "Echelon/Platform/InputState.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace Echelon {

    enum class ActionType { Button, Axis1, Axis2 };
    /** @brief When a binding of a Button action counts. */
    enum class InputTrigger { Press, Hold, DoubleTap };
    /** @brief Which way a key, button or one-dimensional input pushes an axis. */
    enum class InputDirection { None, Positive, Negative, Up, Down, Left, Right };

    /** @brief One thing that can be bound: a key, a button, a stick, mouse movement... */
    struct InputSource {
        enum Kind : uint8_t { Key, MouseButton, MouseMove, Wheel, PadButton, PadAxis, PadStick };
        Kind     Type = Key;
        /** @brief KeyCode, MouseCode, Gamepad::Button or Axis; MouseMove: 0 x, 1 y, 2 both; Wheel: 0 x, 1 y; PadStick: 0 left, 1 right. */
        uint16_t Code = 0;

        bool Is2D() const { return Type == PadStick || (Type == MouseMove && Code == 2); }
        bool IsTrigger() const { return Type == PadAxis && (Code == Gamepad::LeftTrigger || Code == Gamepad::RightTrigger); }
        bool IsGamepad() const { return Type >= PadButton; }
        bool operator==(const InputSource&) const = default;
    };

    struct NamedInput {
        std::string Name;   ///< as in the file; keys are named as in scripts' Key::
        InputSource Source;
    };

    /** @brief Everything that can be bound. */
    ENGINE_API const std::vector<NamedInput>& NamedInputs();
    /** @brief The file's name of an input; empty if it can't be bound. */
    ENGINE_API const std::string& InputName(const InputSource& source);

    /** @brief Where a stick or trigger counts as a pressed button. */
    inline constexpr float kPressPoint = 0.5f;

    struct InputBinding {
        InputSource    Input;
        InputDirection As          = InputDirection::None;
        float          DeadZone    = 0.15f;   ///< sticks (round) and triggers
        float          Sensitivity = 1.0f;
        bool           Invert      = false;
        InputTrigger   Trigger     = InputTrigger::Press;
        float          Time        = 0.0f;    ///< seconds for Hold and DoubleTap; 0: DefaultTime
        bool operator==(const InputBinding&) const = default;

        static float DefaultTime(InputTrigger trigger) {
            return trigger == InputTrigger::Hold ? 0.4f : trigger == InputTrigger::DoubleTap ? 0.3f : 0.0f;
        }
    };

    struct InputAction {
        std::string               Name;
        ActionType                Type = ActionType::Button;
        std::vector<InputBinding> Bindings;
        bool operator==(const InputAction&) const = default;
    };

    /** @brief The project's action file, relative to Assets/. */
    inline constexpr const char* kInputFile = "Input.ehinput";

    /** @brief What a new project gets: Move, Look, Jump and Fire. */
    ENGINE_API std::vector<InputAction> DefaultInputActions();

    /** @brief False, with @p error naming the line, when the file can't be read or isn't valid. */
    ENGINE_API bool ReadInputFile(const fs::path& path, std::vector<InputAction>& actions, std::string& error);
    /**
     * @brief Replace the file atomically; comments in it are lost. Refused, with @p error, when the
     *        actions aren't valid, or the file that is there can't be read: that one stays.
     */
    ENGINE_API bool WriteInputFile(const fs::path& path, const std::vector<InputAction>& actions, std::string& error);

    class ENGINE_API InputActions {
    public:
        /** @brief Other actions start over: a key that is down is held, not pressed. The same ones change nothing. */
        void SetActions(const std::vector<InputAction>& actions);
        const std::vector<InputAction>& Actions() const { return m_Actions; }
        const InputAction* Find(std::string_view name) const;

        /** @brief Forget what is held, and the Hold and DoubleTap clocks. */
        void Reset();
        /** @brief Once a frame, after InputState::Update. @p dt is what the frame's movement is multiplied by. */
        void Update(const InputState& devices, float dt);

        // pad -1: keyboard, mouse and every controller; 0 to 3: that controller only. An unknown name,
        // another type of action or another number reads at rest.
        bool Pressed(std::string_view name, int pad = -1) const;
        bool Held(std::string_view name, int pad = -1) const;
        bool Released(std::string_view name, int pad = -1) const;
        float Axis(std::string_view name, int pad = -1) const;
        /** @brief +y is up. Values are per second: multiply by dt. */
        glm::vec2 Axis2(std::string_view name, int pad = -1) const;

    private:
        static constexpr int kScopes = InputState::kMaxGamepads + 1;   // everything, then each controller

        struct BindingState {
            bool  New    = true;    // nothing to compare an analog input with
            bool  Down   = false;   // an analog input as a button, last frame
            bool  Active = false;
            bool  Armed  = false;   // Hold: a press is being timed
            bool  Second = false;   // DoubleTap: the second press is held
            float Held   = 0.0f;
            float Since  = -1.0f;   // DoubleTap: since the first press; below 0: none
        };
        struct Result {
            bool      Held = false, Pressed = false, Released = false;
            glm::vec2 Value{ 0.0f };
        };
        struct State {
            std::vector<std::array<BindingState, InputState::kMaxGamepads>> Bindings;   // keyboard and mouse use [0]
            std::array<Result, kScopes> Results;
        };

        const Result* Get(std::string_view name, int pad, ActionType type) const;

        std::vector<InputAction> m_Actions;
        std::vector<State>       m_States;   // one per action
    };

} // namespace Echelon
