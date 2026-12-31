// The Input panel's logic (EchelonEditor/InputEdits.hpp).
#include <doctest.h>

#include "InputEdits.hpp"
#include "FakeInput.hpp"
#include "TempDir.hpp"

using namespace Echelon;

namespace {
    InputSource Source(const std::string& name) {
        for (const NamedInput& input : NamedInputs())
            if (input.Name == name) return input.Source;
        FAIL("no input named ", name);
        return {};
    }
}

TEST_CASE("InputEdits: whatever can be bound, bound any way, is written and read back") {
    const TempDir dir;
    const auto file = dir.Path() / "Input.ehinput";
    const ActionType types[] = { ActionType::Button, ActionType::Axis1, ActionType::Axis2 };
    for (const ActionType type : types) {
        std::vector<InputAction> actions{ { "A", type, {} } };
        for (const NamedInput& input : NamedInputs()) {
            if (!CanBind(type, input.Source)) continue;
            // What a binding of another type and input may have left.
            for (const InputDirection as : { InputDirection::None, InputDirection::Negative, InputDirection::Left }) {
                InputBinding binding;
                binding.As      = as;
                binding.Invert  = true;
                binding.Trigger = InputTrigger::Hold;
                binding.Time    = 0.7f;
                actions[0].Bindings.clear();
                Bind(binding, actions[0], input.Source);
                actions[0].Bindings = { binding };
                std::string error;
                const bool written = WriteInputFile(file, actions, error);
                INFO(input.Name, " type ", static_cast<int>(type), " as ", static_cast<int>(as), " ", error);
                REQUIRE(written);
                std::vector<InputAction> back;
                REQUIRE(ReadInputFile(file, back, error));
            }
        }
    }
    CHECK_FALSE(CanBind(ActionType::Button, Source("Mouse")));
    CHECK_FALSE(CanBind(ActionType::Button, Source("Wheel")));
    CHECK_FALSE(CanBind(ActionType::Axis1, Source("GamepadLeftStick")));
}

TEST_CASE("InputEdits: keys bound to a 2D axis take the ways in turn, and a rebind keeps the way") {
    InputAction move{ "Move", ActionType::Axis2, {} };
    const InputDirection ways[] = { InputDirection::Up, InputDirection::Down, InputDirection::Left, InputDirection::Right };
    for (const InputDirection way : ways) {
        InputBinding binding;
        Bind(binding, move, Source("W"));
        CHECK(binding.As == way);
        move.Bindings.push_back(binding);
    }
    Bind(move.Bindings[2], move, Source("J"));
    CHECK(move.Bindings[2].As == InputDirection::Left);
}

TEST_CASE("InputEdits: the sensitivity starts over between mouse movement and anything else") {
    const InputAction look{ "Look", ActionType::Axis2, {} };
    InputBinding binding;
    Bind(binding, look, Source("Mouse"));
    CHECK(binding.Sensitivity == 0.002f);
    Bind(binding, look, Source("GamepadRightStick"));
    CHECK(binding.Sensitivity == 1.0f);
    binding.Sensitivity = 3.0f;
    Bind(binding, look, Source("W"));
    CHECK(binding.Sensitivity == 3.0f);
}

TEST_CASE("InputEdits: a controller's buttons, sticks and triggers are captured, what is held is not") {
    FakeInput fake;
    InputState pads;
    PadAxes before{};
    const auto step = [&](ActionType type) {
        pads.Update();
        return CapturePad(pads, before, type);
    };
    const auto restart = [&] { pads = InputState{}; before = {}; };

    CHECK_FALSE(step(ActionType::Button));   // no controller
    fake.Pads[0].Buttons[Gamepad::A] = true;
    fake.Pads[0].Axes[Gamepad::LeftX] = 1.0f;
    restart();
    CHECK_FALSE(step(ActionType::Button));   // held and deflected before waiting
    CHECK_FALSE(step(ActionType::Button));

    fake.Pads[0].Buttons[Gamepad::B] = true;
    auto got = step(ActionType::Button);
    REQUIRE(got);
    CHECK(InputName(got->Source) == "GamepadB");

    fake.Pads[0] = {};
    CHECK_FALSE(step(ActionType::Button));
    fake.Pads[0].Axes[Gamepad::LeftY] = -0.9f;
    fake.Pads[0].Axes[Gamepad::LeftX] = 0.6f;   // the stronger axis counts
    got = step(ActionType::Button);
    REQUIRE(got);
    CHECK(InputName(got->Source) == "GamepadLeftStickY");
    CHECK(got->Pushed == InputDirection::Negative);

    const auto push = [&](Gamepad::Axis axis, float value, ActionType type) {
        fake.Pads[0] = {};
        restart();
        step(type);
        fake.Pads[0].Axes[axis] = value;
        const auto result = step(type);
        REQUIRE(result);
        CHECK(result->Pushed == InputDirection::None);
        return InputName(result->Source);
    };
    CHECK(push(Gamepad::RightY, -1.0f, ActionType::Axis2) == "GamepadRightStick");
    CHECK(push(Gamepad::RightX, -1.0f, ActionType::Axis1) == "GamepadRightStickX");
    CHECK(push(Gamepad::RightTrigger, 1.0f, ActionType::Button) == "GamepadRightTrigger");
    CHECK(push(Gamepad::LeftTrigger, 1.0f, ActionType::Axis2) == "GamepadLeftTrigger");
}
