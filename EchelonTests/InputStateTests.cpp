#include <doctest.h>

#include "FakeInput.hpp"

#include "Echelon/Events/KeyEvents.hpp"
#include "Echelon/Events/MouseEvent.hpp"
#include "Echelon/Platform/Backends/GLFW/GLFWInput.hpp"

using namespace Echelon;

TEST_CASE("input: a tap inside one frame is a press and a release; key repeats are not presses") {
    FakeInput input;
    InputState state;

    state.OnEvent(KeyPressedEvent(Key::Space, 0));
    state.OnEvent(KeyReleasedEvent(Key::Space));
    state.OnEvent(MouseButtonPressedEvent(Mouse::ButtonLeft));
    state.OnEvent(MouseButtonReleasedEvent(Mouse::ButtonLeft));
    state.OnEvent(MouseScrolledEvent(0, 1));
    state.OnEvent(MouseScrolledEvent(0, 2));
    CHECK_FALSE(state.KeyPressed(Key::Space));   // not before the frame starts
    state.Update();
    CHECK(state.KeyPressed(Key::Space));
    CHECK(state.KeyReleased(Key::Space));
    CHECK_FALSE(state.KeyDown(Key::Space));
    CHECK(state.MousePressed(Mouse::ButtonLeft));
    CHECK(state.MouseReleased(Mouse::ButtonLeft));
    CHECK(state.Scroll().y == 3.0f);
    state.Update();
    CHECK_FALSE(state.KeyPressed(Key::Space));
    CHECK_FALSE(state.KeyReleased(Key::Space));
    CHECK_FALSE(state.MousePressed(Mouse::ButtonLeft));
    CHECK(state.Scroll().y == 0.0f);

    input.Keys = { Key::W };
    state.OnEvent(KeyPressedEvent(Key::W, 1));
    state.OnEvent(KeyPressedEvent(static_cast<KeyCode>(-1), 0));       // GLFW's unknown key
    state.OnEvent(MouseButtonPressedEvent(static_cast<MouseCode>(9)));
    state.Update();
    CHECK(state.KeyDown(Key::W));
    CHECK_FALSE(state.KeyPressed(Key::W));
}

TEST_CASE("input: closing releases what is down, and what is still held afterwards is not pressed") {
    FakeInput input;
    InputState state;
    input.Keys = { Key::W };
    state.OnEvent(KeyPressedEvent(Key::W, 0));
    state.Update();
    CHECK(state.KeyPressed(Key::W));

    state.SetOpen(false);
    state.OnEvent(KeyPressedEvent(Key::A, 0));
    state.OnEvent(MouseScrolledEvent(0, 1));
    state.Update();
    CHECK(state.KeyReleased(Key::W));
    CHECK_FALSE(state.KeyDown(Key::W));
    CHECK_FALSE(state.KeyPressed(Key::A));
    CHECK(state.Scroll().y == 0.0f);

    state.SetOpen(true);
    state.Update();
    CHECK(state.KeyDown(Key::W));
    CHECK_FALSE(state.KeyPressed(Key::W));
    CHECK_FALSE(state.KeyReleased(Key::W));

    // Held across the reopen, so never pressed here: the next close still releases it.
    input.Buttons = { Mouse::ButtonRight };
    state.SetOpen(false);
    state.Update();
    CHECK(state.KeyReleased(Key::W));
    CHECK(state.MouseReleased(Mouse::ButtonRight));

    state.SetOpen(true);       // no frame ran: nobody saw these held
    state.SetOpen(false);
    state.Update();
    CHECK_FALSE(state.KeyReleased(Key::W));
    CHECK_FALSE(state.MouseReleased(Mouse::ButtonRight));
}

TEST_CASE("input: only gamepads get a number, the lowest free one, and unplugging releases") {
    FakeInput input;   // slot 0 holds a joystick that is not a gamepad: the backend reports nothing
    InputState state;
    state.Update();
    CHECK_FALSE(state.GamepadConnected(0));

    input.Pads[1].Buttons[Gamepad::A] = true;   // held as it is plugged in
    input.Pads[3] = {};
    state.Update();
    CHECK(state.GamepadConnected(0));
    CHECK(state.GamepadConnected(1));
    CHECK_FALSE(state.GamepadConnected(2));
    CHECK(state.GamepadDown(0, Gamepad::A));
    CHECK_FALSE(state.GamepadPressed(0, Gamepad::A));

    input.Pads[3].Buttons[Gamepad::B] = true;
    input.Pads[3].Axes[Gamepad::LeftX] = 0.5f;
    state.Update();
    CHECK(state.GamepadPressed(1, Gamepad::B));
    CHECK(state.GamepadAxis(1, Gamepad::LeftX) == 0.5f);

    input.Pads.erase(1);
    state.Update();
    CHECK_FALSE(state.GamepadConnected(0));
    CHECK(state.GamepadReleased(0, Gamepad::A));
    CHECK_FALSE(state.GamepadDown(0, Gamepad::A));
    CHECK(state.GamepadDown(1, Gamepad::B));   // the other one keeps its number

    input.Pads[7] = {};                        // replugged elsewhere: the free number again
    state.Update();
    CHECK(state.GamepadConnected(0));
    CHECK_FALSE(state.GamepadConnected(2));

    state.SetOpen(false);
    state.Update();
    CHECK(state.GamepadConnected(1));
    CHECK(state.GamepadReleased(1, Gamepad::B));
    CHECK(state.GamepadAxis(1, Gamepad::LeftX) == 0.0f);
    state.SetOpen(true);
    state.Update();
    CHECK(state.GamepadDown(1, Gamepad::B));
    CHECK_FALSE(state.GamepadPressed(1, Gamepad::B));

    state.SetOpen(false);                       // closed and reopened between two frames
    state.SetOpen(true);
    state.Update();
    CHECK(state.GamepadReleased(1, Gamepad::B));
    CHECK(state.GamepadDown(1, Gamepad::B));
    CHECK_FALSE(state.GamepadPressed(1, Gamepad::B));

    state.Discard();
    input.Pads[3].Buttons[Gamepad::B] = false;
    state.Update();
    CHECK_FALSE(state.GamepadReleased(1, Gamepad::B));
    CHECK(state.GamepadConnected(1));

    for (int device = 8; device < 12; ++device) input.Pads[device] = {};
    state.Update();
    CHECK(state.GamepadConnected(3));          // five at most four numbers
    CHECK_FALSE(state.GamepadConnected(4));
    CHECK_FALSE(state.GamepadDown(-1, Gamepad::A));
}

TEST_CASE("input: GLFW's triggers rest at 0 and its sticks point up") {
    const unsigned char buttons[15] = { 1 };
    const float axes[6] = { 0.25f, -1.0f, 0.0f, 1.0f, -1.0f, 1.0f };
    const GamepadSample sample = FromGLFWGamepad(buttons, axes);
    CHECK(sample.Buttons[Gamepad::A]);
    CHECK(sample.Axes[Gamepad::LeftX] == 0.25f);
    CHECK(sample.Axes[Gamepad::LeftY] == 1.0f);
    CHECK(sample.Axes[Gamepad::RightY] == -1.0f);
    CHECK(sample.Axes[Gamepad::LeftTrigger] == 0.0f);
    CHECK(sample.Axes[Gamepad::RightTrigger] == 1.0f);
    const float unmapped[6] = {};   // a pad without analog triggers
    CHECK(FromGLFWGamepad(buttons, unmapped).Axes[Gamepad::LeftTrigger] == 0.0f);
}
