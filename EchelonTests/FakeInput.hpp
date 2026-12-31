#pragma once

#include "Echelon/Platform/InputState.hpp"

#include <map>
#include <set>

/** @brief An input backend whose state the test sets. */
struct FakeInput : Echelon::Input {
    std::set<int> Keys, Buttons;
    std::map<int, Echelon::GamepadSample> Pads;   // by backend slot
    float X = 0, Y = 0;
    bool Focused = true;
    Echelon::CursorMode Cursor = Echelon::CursorMode::Normal;
    mutable int Queried = 0;

    bool  IsKeyPressedImpl(Echelon::KeyCode key) const override { ++Queried; return Keys.count(key) != 0; }
    bool  IsMouseButtonPressedImpl(Echelon::MouseCode button) const override { ++Queried; return Buttons.count(button) != 0; }
    float GetMouseXImpl() const override { return X; }
    float GetMouseYImpl() const override { return Y; }
    std::pair<float, float> GetMousePositionImpl() const override { return { X, Y }; }
    bool  IsWindowFocusedImpl() const override { return Focused; }
    void  SetCursorModeImpl(Echelon::CursorMode mode) override { Cursor = mode; }
    bool  GetGamepadImpl(int device, Echelon::GamepadSample& sample) const override {
        const auto pad = Pads.find(device);
        if (pad == Pads.end()) return false;
        sample = pad->second;
        return true;
    }
};
