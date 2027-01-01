#include "Echelon/Platform/InputActions.hpp"

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>

namespace Echelon {

    namespace {
        constexpr float kTimeSlack  = 1e-5f;  // 24 steps of 1/60 must reach 0.4

        struct Sample {
            bool Down = false, Pressed = false, Released = false;
        };

        /** @brief @p code: 0 left, 1 right. */
        glm::vec2 Stick(const InputState& devices, uint16_t code, int pad) {
            const int x = code == 0 ? Gamepad::LeftX : Gamepad::RightX;
            return { devices.GamepadAxis(pad, static_cast<Gamepad::Axis>(x)),
                     devices.GamepadAxis(pad, static_cast<Gamepad::Axis>(x + 1)) };
        }

        float AnalogValue(const InputState& devices, const InputBinding& binding, int pad) {
            const float sign = (binding.Invert ? -1.0f : 1.0f) * (binding.As == InputDirection::Negative ? -1.0f : 1.0f);
            if (binding.Input.Type == InputSource::PadAxis)
                return sign * devices.GamepadAxis(pad, static_cast<Gamepad::Axis>(binding.Input.Code));
            return glm::length(Stick(devices, binding.Input.Code, pad));
        }

        /** @brief The input as a button. @p was and @p fresh matter for analog ones, which have no events. */
        Sample ReadButton(const InputState& devices, const InputBinding& binding, int pad, bool was, bool fresh) {
            const uint16_t code = binding.Input.Code;
            switch (binding.Input.Type) {
                case InputSource::Key:
                    return { devices.KeyDown(code), devices.KeyPressed(code), devices.KeyReleased(code) };
                case InputSource::MouseButton:
                    return { devices.MouseDown(code), devices.MousePressed(code), devices.MouseReleased(code) };
                case InputSource::PadButton: {
                    const auto button = static_cast<Gamepad::Button>(code);
                    return { devices.GamepadDown(pad, button), devices.GamepadPressed(pad, button),
                             devices.GamepadReleased(pad, button) };
                }
                default: {
                    const bool down = AnalogValue(devices, binding, pad) >= kPressPoint;
                    // Fresh (as InputState has it for buttons): what was down is let go, what is down is not a press.
                    return { down, down && !was && !fresh, was && (fresh || !down) };
                }
            }
        }

        float DeadZone(float length, float zone) {
            return length <= zone ? 0.0f : std::min((length - zone) / (1.0f - zone), 1.0f);
        }

        /** @brief What one binding adds to an axis on this device, before sensitivity. */
        glm::vec2 ReadAxis(const InputState& devices, const InputBinding& binding, int pad, float dt) {
            const InputSource input = binding.Input;
            glm::vec2 value(0.0f);
            const auto movement = [&](glm::vec2 amount) {
                return dt > 0.0f ? amount / dt : glm::vec2(0.0f);
            };
            switch (input.Type) {
                case InputSource::PadStick: {
                    value = Stick(devices, input.Code, pad);
                    const float length = glm::length(value);
                    if (length > 0.0f) value *= DeadZone(length, binding.DeadZone) / length;
                    break;
                }
                case InputSource::PadAxis: {
                    const float axis = devices.GamepadAxis(pad, static_cast<Gamepad::Axis>(input.Code));
                    value.x = std::copysign(DeadZone(std::abs(axis), binding.DeadZone), axis);
                    break;
                }
                case InputSource::MouseMove: {
                    const glm::vec2 delta = movement(devices.MouseDelta() * glm::vec2(1.0f, -1.0f));   // up is +
                    value = input.Code == 2 ? delta : glm::vec2(input.Code == 0 ? delta.x : delta.y, 0.0f);
                    break;
                }
                case InputSource::Wheel: {
                    const glm::vec2 scroll = movement(devices.Scroll());
                    value.x = input.Code == 0 ? scroll.x : scroll.y;
                    break;
                }
                default:
                    value.x = ReadButton(devices, binding, pad, false, false).Down ? 1.0f : 0.0f;
                    break;
            }
            if (!input.Is2D()) {
                switch (binding.As) {
                    case InputDirection::Negative:
                    case InputDirection::Left:  value = { -value.x, 0.0f }; break;
                    case InputDirection::Up:    value = { 0.0f, value.x };  break;
                    case InputDirection::Down:  value = { 0.0f, -value.x }; break;
                    default: break;
                }
            }
            return binding.Invert ? -value : value;
        }
    }

    const std::vector<NamedInput>& NamedInputs() {
        static const std::vector<NamedInput> inputs = [] {
            std::vector<NamedInput> all;
            const auto add = [&](std::string name, InputSource::Kind type, int code) {
                all.push_back({ std::move(name), { type, static_cast<uint16_t>(code) } });
            };
            const auto key = [&](std::string name, int code) { add(std::move(name), InputSource::Key, code); };
            for (int c = 'A'; c <= 'Z'; ++c) key(std::string(1, static_cast<char>(c)), c);
            for (int i = 0; i <= 9; ++i) key("D" + std::to_string(i), Key::D0 + i);
            for (int i = 0; i <= 9; ++i) key("KP" + std::to_string(i), Key::KP0 + i);
            for (int i = 1; i <= 25; ++i) key("F" + std::to_string(i), Key::F1 + i - 1);
            #define ECHELON_KEY(name) key(#name, Key::name)
            ECHELON_KEY(Space); ECHELON_KEY(Apostrophe); ECHELON_KEY(Comma); ECHELON_KEY(Minus);
            ECHELON_KEY(Period); ECHELON_KEY(Slash); ECHELON_KEY(Semicolon); ECHELON_KEY(Equal);
            ECHELON_KEY(LeftBracket); ECHELON_KEY(Backslash); ECHELON_KEY(RightBracket); ECHELON_KEY(GraveAccent);
            ECHELON_KEY(World1); ECHELON_KEY(World2);
            ECHELON_KEY(Escape); ECHELON_KEY(Enter); ECHELON_KEY(Tab); ECHELON_KEY(Backspace);
            ECHELON_KEY(Insert); ECHELON_KEY(Delete); ECHELON_KEY(Right); ECHELON_KEY(Left);
            ECHELON_KEY(Down); ECHELON_KEY(Up); ECHELON_KEY(PageUp); ECHELON_KEY(PageDown);
            ECHELON_KEY(Home); ECHELON_KEY(End); ECHELON_KEY(CapsLock); ECHELON_KEY(ScrollLock);
            ECHELON_KEY(NumLock); ECHELON_KEY(PrintScreen); ECHELON_KEY(Pause); ECHELON_KEY(Menu);
            ECHELON_KEY(KPDecimal); ECHELON_KEY(KPDivide); ECHELON_KEY(KPMultiply); ECHELON_KEY(KPSubtract);
            ECHELON_KEY(KPAdd); ECHELON_KEY(KPEnter); ECHELON_KEY(KPEqual);
            ECHELON_KEY(LeftShift); ECHELON_KEY(LeftControl); ECHELON_KEY(LeftAlt); ECHELON_KEY(LeftSuper);
            ECHELON_KEY(RightShift); ECHELON_KEY(RightControl); ECHELON_KEY(RightAlt); ECHELON_KEY(RightSuper);
            #undef ECHELON_KEY

            const char* buttons[] = { "MouseLeft", "MouseRight", "MouseMiddle", "Mouse4", "Mouse5", "Mouse6", "Mouse7", "Mouse8" };
            for (int i = 0; i <= Mouse::ButtonLast; ++i) add(buttons[i], InputSource::MouseButton, i);
            add("Mouse", InputSource::MouseMove, 2);
            add("MouseX", InputSource::MouseMove, 0);
            add("MouseY", InputSource::MouseMove, 1);
            add("Wheel", InputSource::Wheel, 1);
            add("WheelX", InputSource::Wheel, 0);

            const char* pad[] = { "A", "B", "X", "Y", "LeftBumper", "RightBumper", "Back", "Start", "Guide",
                                  "LeftThumb", "RightThumb", "DpadUp", "DpadRight", "DpadDown", "DpadLeft" };
            static_assert(std::size(pad) == Gamepad::ButtonCount);
            for (int i = 0; i < Gamepad::ButtonCount; ++i) add(std::string("Gamepad") + pad[i], InputSource::PadButton, i);
            const char* axes[] = { "LeftStickX", "LeftStickY", "RightStickX", "RightStickY", "LeftTrigger", "RightTrigger" };
            static_assert(std::size(axes) == Gamepad::AxisCount);
            for (int i = 0; i < Gamepad::AxisCount; ++i) add(std::string("Gamepad") + axes[i], InputSource::PadAxis, i);
            add("GamepadLeftStick", InputSource::PadStick, 0);
            add("GamepadRightStick", InputSource::PadStick, 1);
            return all;
        }();
        return inputs;
    }

    const std::string& InputName(const InputSource& source) {
        for (const NamedInput& input : NamedInputs())
            if (input.Source == source) return input.Name;
        static const std::string none;
        return none;
    }

    void InputActions::SetActions(const std::vector<InputAction>& actions) {
        if (actions == m_Actions) return;
        m_Actions = actions;
        Reset();
    }

    void InputActions::Reset() {
        m_States.assign(m_Actions.size(), {});
        for (size_t i = 0; i < m_Actions.size(); ++i)
            m_States[i].Bindings.resize(m_Actions[i].Bindings.size());
    }

    const InputAction* InputActions::Find(std::string_view name) const {
        const auto found = std::find_if(m_Actions.begin(), m_Actions.end(),
                                        [&](const InputAction& action) { return action.Name == name; });
        return found == m_Actions.end() ? nullptr : &*found;
    }

    void InputActions::Update(const InputState& devices, float dt) {
        for (size_t a = 0; a < m_Actions.size(); ++a) {
            const InputAction& action = m_Actions[a];
            State& state = m_States[a];

            struct Sum {
                bool      Fired = false, Ended = false, Kept = false, Active = false;
                glm::vec2 Raw{ 0.0f }, Scaled{ 0.0f }, Free{ 0.0f };
            };
            std::array<Sum, kScopes> sums;

            for (size_t b = 0; b < action.Bindings.size(); ++b) {
                const InputBinding& binding = action.Bindings[b];
                const int count = binding.Input.IsGamepad() ? InputState::kMaxGamepads : 1;
                for (int pad = 0; pad < count; ++pad) {
                    // Everything, and for a controller its own number too.
                    const auto into = [&](auto&& add) {
                        add(sums[0]);
                        if (binding.Input.IsGamepad()) add(sums[pad + 1]);
                    };

                    if (action.Type != ActionType::Button) {
                        const glm::vec2 value = ReadAxis(devices, binding, pad, dt);
                        const bool free = binding.Input.Type == InputSource::MouseMove ||
                                          binding.Input.Type == InputSource::Wheel;
                        into([&](Sum& sum) {
                            if (free) sum.Free += value * binding.Sensitivity;
                            else { sum.Raw += value; sum.Scaled += value * binding.Sensitivity; }
                        });
                        continue;
                    }

                    BindingState& s = state.Bindings[b][pad];
                    const bool fresh = s.New || (binding.Input.IsGamepad() && devices.GamepadFresh(pad));
                    const Sample sample = ReadButton(devices, binding, pad, s.Down, fresh);
                    const float time = binding.Time > 0.0f ? binding.Time : InputBinding::DefaultTime(binding.Trigger);
                    const bool was = s.Active;
                    bool fired = false;
                    s.New  = false;
                    s.Down = sample.Down;
                    if (sample.Released) s.Armed = s.Second = false;   // before a press of the same frame
                    switch (binding.Trigger) {
                        case InputTrigger::Press:
                            s.Active = sample.Down;
                            fired    = sample.Pressed;
                            break;
                        case InputTrigger::Hold:
                            // Only a press is timed: a key held over from before input opened never counts.
                            if (sample.Pressed) { s.Armed = true; s.Held = 0.0f; }
                            else if (s.Armed) s.Held += dt;
                            if (!sample.Down) s.Armed = false;
                            s.Active = s.Armed && s.Held >= time - kTimeSlack;
                            fired    = s.Active && !was;
                            break;
                        case InputTrigger::DoubleTap:
                            if (s.Since >= 0.0f) s.Since += dt;
                            if (sample.Pressed) {
                                if (s.Since >= 0.0f && s.Since <= time + kTimeSlack) {
                                    s.Second = fired = true;
                                    s.Since = -1.0f;
                                } else {
                                    s.Since = 0.0f;
                                }
                            }
                            s.Active = s.Second && sample.Down;
                            if (!sample.Down) s.Second = false;
                            break;
                    }
                    const bool ended = (was && (sample.Released || !s.Active)) || (fired && !s.Active);
                    into([&](Sum& sum) {
                        sum.Fired  |= fired;
                        sum.Ended  |= ended;
                        sum.Kept   |= was && s.Active && !ended;
                        sum.Active |= s.Active;
                    });
                }
            }

            for (int scope = 0; scope < kScopes; ++scope) {
                const Sum& sum = sums[scope];
                Result& result = state.Results[scope];
                // A binding that another one already holds neither presses nor releases the action.
                result.Held     = sum.Active;
                result.Pressed  = sum.Fired && !sum.Kept;
                result.Released = sum.Ended && !sum.Kept;
                // Keys and sticks add up to at most length 1, so diagonals are no faster; movement is not limited.
                result.Value = sum.Scaled / std::max(1.0f, glm::length(sum.Raw)) + sum.Free;
            }
        }
    }

    const InputActions::Result* InputActions::Get(std::string_view name, int pad, ActionType type) const {
        const InputAction* action = Find(name);
        if (!action || action->Type != type || pad < -1 || pad >= InputState::kMaxGamepads) return nullptr;
        return &m_States[action - m_Actions.data()].Results[pad + 1];
    }

    bool InputActions::Pressed(std::string_view name, int pad) const {
        const Result* result = Get(name, pad, ActionType::Button);
        return result && result->Pressed;
    }
    bool InputActions::Held(std::string_view name, int pad) const {
        const Result* result = Get(name, pad, ActionType::Button);
        return result && result->Held;
    }
    bool InputActions::Released(std::string_view name, int pad) const {
        const Result* result = Get(name, pad, ActionType::Button);
        return result && result->Released;
    }
    float InputActions::Axis(std::string_view name, int pad) const {
        const Result* result = Get(name, pad, ActionType::Axis1);
        return result ? result->Value.x : 0.0f;
    }
    glm::vec2 InputActions::Axis2(std::string_view name, int pad) const {
        const Result* result = Get(name, pad, ActionType::Axis2);
        return result ? result->Value : glm::vec2(0.0f);
    }

} // namespace Echelon
