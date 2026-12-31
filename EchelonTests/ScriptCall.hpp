#pragma once

#include "Script/ScriptEngine.hpp"

#include <angelscript.h>

#include <string>

/** @brief Run `void function(Entity, float)` of a built module, for @p entity; false if it has none. */
inline bool Call(Echelon::ScriptEngine& scripts, const std::string& module, const std::string& function,
                 const Echelon::Entity& entity, float dt) {
    asIScriptModule* built = scripts.GetNative()->GetModule(module.c_str());
    asIScriptFunction* target =
        built ? built->GetFunctionByDecl(("void " + function + "(Entity, float)").c_str()) : nullptr;
    Echelon::ScriptEntity argument = Echelon::ToScriptEntity(entity);
    return target && scripts.Invoke(nullptr, target, entity, [&](asIScriptContext& context) {
        context.SetArgObject(0, &argument);
        context.SetArgFloat(1, dt);
    });
}
