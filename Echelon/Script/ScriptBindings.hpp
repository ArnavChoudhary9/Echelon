#pragma once

class asIScriptEngine;

namespace Echelon {
    struct ScriptState;

    /**
     * @brief Register string, vec2/3/4, Entity, Transform, Debug, Time, Input and Cursor.
     * @p state is what the last three read and write; it must outlive the engine.
     */
    void RegisterScriptBindings(asIScriptEngine* engine, ScriptState& state);
}
