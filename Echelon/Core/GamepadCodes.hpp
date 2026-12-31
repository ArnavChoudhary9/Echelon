#pragma once

#include <cstdint>

namespace Echelon {
    namespace Gamepad {
        // The layout of an Xbox pad, in GLFW's order.
        enum Button : uint8_t {
            A, B, X, Y, LeftBumper, RightBumper, Back, Start, Guide, LeftThumb, RightThumb,
            DpadUp, DpadRight, DpadDown, DpadLeft, ButtonCount
        };
        enum Axis : uint8_t { LeftX, LeftY, RightX, RightY, LeftTrigger, RightTrigger, AxisCount };
    }
}
