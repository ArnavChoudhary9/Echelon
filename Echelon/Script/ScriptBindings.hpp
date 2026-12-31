#pragma once

class asIScriptEngine;

namespace Echelon {
    struct ScriptState;

    /**
     * @brief Register string, math, vec2/3/4, Entity, Transform, Light, Camera, Mesh, Material, Debug, Time, Input, Cursor, events and timers.
     * @p state is what scripts read and write; it must outlive the engine.
     */
    void RegisterScriptBindings(asIScriptEngine* engine, ScriptState& state);
}
