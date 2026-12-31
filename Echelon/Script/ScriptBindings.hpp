#pragma once

class asIScriptEngine;

namespace Echelon {
    /** @brief Register string, vec2/3/4, Entity and Transform. */
    void RegisterScriptBindings(asIScriptEngine* engine);
}
