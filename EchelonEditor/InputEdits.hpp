#pragma once

/**
 * @file InputEdits.hpp
 * @brief The Input panel's logic: what may be bound to what, and reading a press of a controller.
 */

#include "Echelon/Platform/InputActions.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

/** @brief The file's name of an input. */
inline const std::string& InputName(const Echelon::InputSource& source) {
    for (const Echelon::NamedInput& input : Echelon::NamedInputs())
        if (input.Source == source) return input.Name;
    static const std::string unknown = "?";
    return unknown;
}

/** @brief Whether an action of this type can have this input. */
inline bool CanBind(Echelon::ActionType type, const Echelon::InputSource& source) {
    using Echelon::InputSource;
    if (type == Echelon::ActionType::Button)
        return source.Type != InputSource::MouseMove && source.Type != InputSource::Wheel;
    return type == Echelon::ActionType::Axis2 || !source.Is2D();
}

inline bool IsTrigger(const Echelon::InputSource& source) {
    return source.Type == Echelon::InputSource::PadAxis &&
           (source.Code == Echelon::Gamepad::LeftTrigger || source.Code == Echelon::Gamepad::RightTrigger);
}

/** @brief The directions a binding can take; empty: As does not apply. On a button none means Positive. */
inline std::vector<Echelon::InputDirection> Directions(Echelon::ActionType type, const Echelon::InputSource& source) {
    using D = Echelon::InputDirection;
    if (type == Echelon::ActionType::Button)
        return source.Type == Echelon::InputSource::PadAxis && !IsTrigger(source)
                   ? std::vector<D>{ D::Positive, D::Negative } : std::vector<D>{};
    if (type == Echelon::ActionType::Axis1) return { D::Positive, D::Negative };
    return source.Is2D() ? std::vector<D>{} : std::vector<D>{ D::Up, D::Down, D::Left, D::Right };
}

/** @brief Reset what another type or input leaves meaningless, so the file still reads back. */
inline void FitBinding(Echelon::InputBinding& binding, Echelon::ActionType type) {
    const auto directions = Directions(type, binding.Input);
    if (std::find(directions.begin(), directions.end(), binding.As) == directions.end())
        binding.As = type == Echelon::ActionType::Axis2 && !directions.empty() ? directions.front()
                                                                              : Echelon::InputDirection::None;
    if (type != Echelon::ActionType::Button) {
        binding.Trigger = Echelon::InputTrigger::Press;
        binding.Time    = 0.0f;
    } else if (IsTrigger(binding.Input)) {
        binding.Invert = false;
    }
}

/**
 * @brief Put @p source into a binding of @p action, new or one that has another input.
 *        @p pushed is the way a stick was pushed, for a button.
 */
inline void Bind(Echelon::InputBinding& binding, const Echelon::InputAction& action, const Echelon::InputSource& source,
                 Echelon::InputDirection pushed = Echelon::InputDirection::None) {
    using D = Echelon::InputDirection;
    // A mouse's pixels per second are some 500 times a stick's: a sensitivity does not fit both.
    const bool mouse = source.Type == Echelon::InputSource::MouseMove;
    if (mouse != (binding.Input.Type == Echelon::InputSource::MouseMove)) binding.Sensitivity = mouse ? 0.002f : 1.0f;
    binding.Input = source;
    if (action.Type == Echelon::ActionType::Button) {
        binding.As     = pushed;
        binding.Invert = false;
    } else if (action.Type == Echelon::ActionType::Axis2 && !source.Is2D() &&
               (binding.As == D::None || binding.As == D::Positive || binding.As == D::Negative)) {
        // The first way the action does not have yet.
        for (const D way : { D::Up, D::Down, D::Left, D::Right })
            if (std::none_of(action.Bindings.begin(), action.Bindings.end(),
                             [&](const Echelon::InputBinding& other) { return other.As == way; })) {
                binding.As = way;
                break;
            }
    }
    FitBinding(binding, action.Type);
}

struct CapturedInput {
    Echelon::InputSource    Source;
    Echelon::InputDirection Pushed = Echelon::InputDirection::None;
};

using PadAxes = std::array<std::array<float, Echelon::Gamepad::AxisCount>, Echelon::InputState::kMaxGamepads>;

/**
 * @brief What was just pressed or pushed on any controller. Call after each InputState::Update, from a
 *        new InputState: what is already down or deflected then does not count. @p before is for this
 *        function only.
 */
inline std::optional<CapturedInput> CapturePad(const Echelon::InputState& pads, PadAxes& before,
                                               Echelon::ActionType type) {
    using namespace Echelon;
    constexpr float kPush = 0.5f;   // where the engine counts a stick or trigger as pressed
    std::optional<CapturedInput> captured;
    float strongest = 0.0f;
    for (int pad = 0; pad < InputState::kMaxGamepads; ++pad) {
        for (int button = 0; button < Gamepad::ButtonCount && !captured; ++button)
            if (pads.GamepadPressed(pad, static_cast<Gamepad::Button>(button)))
                captured = { { InputSource::PadButton, static_cast<uint16_t>(button) } };
        for (int axis = 0; axis < Gamepad::AxisCount; ++axis) {
            const float value = pads.GamepadAxis(pad, static_cast<Gamepad::Axis>(axis));
            const bool  crossed = !pads.GamepadFresh(pad) && std::abs(value) >= kPush &&
                                  std::abs(before[pad][axis]) < kPush;
            before[pad][axis] = value;
            if (!crossed || std::abs(value) <= strongest) continue;
            strongest = std::abs(value);
            InputSource source{ InputSource::PadAxis, static_cast<uint16_t>(axis) };
            const bool stick = !IsTrigger(source);
            if (stick && type == ActionType::Axis2)
                source = { InputSource::PadStick, static_cast<uint16_t>(axis / 2) };
            captured = { source, stick && type == ActionType::Button && value < 0.0f ? InputDirection::Negative
                                                                                     : InputDirection::None };
        }
    }
    return captured;
}
