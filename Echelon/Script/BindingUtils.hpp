#pragma once

/**
 * @file BindingUtils.hpp
 * @brief What the ScriptBindings .cpp files share. Not for use outside them.
 */

#include "ScriptBindings.hpp"
#include "ScriptEngine.hpp"
#include "ECS/Components.hpp"
#include "Scene/Scene.hpp"

#include <angelscript.h>

#include <cassert>
#include <new>
#include <string>

namespace Echelon {
    inline void Check(int result) {
        assert(result >= 0 && "script registration failed");
        (void)result;
    }

    /** @brief A method implemented by a function that takes the object last. */
    inline void Method(asIScriptEngine* engine, const char* type, const std::string& declaration,
                       const asSFuncPtr& function) {
        Check(engine->RegisterObjectMethod(type, declaration.c_str(), function, asCALL_CDECL_OBJLAST));
    }

    inline void Function(asIScriptEngine* engine, const char* declaration, const asSFuncPtr& function) {
        Check(engine->RegisterGlobalFunction(declaration, function, asCALL_CDECL));
    }

    // Proxies look the component up on every access.
    template<typename C>
    C* FindComponent(const ScriptEntity& entity) {
        const Ref<Scene> scene = entity.Owner.lock();
        if (!scene) return nullptr;
        const Ref<EntityRegistry> registry = scene->GetEntityRegistry().lock();
        if (!registry->valid(entity.Handle)) return nullptr;   // entt handles are versioned
        return registry->try_get<C>(entity.Handle);
    }
    inline TransformComponent* FindTransform(const ScriptEntity& entity) { return FindComponent<TransformComponent>(entity); }

    /** @brief The run; nullptr, with a script exception, outside Play. */
    inline ScriptHost* Host() {
        auto* state = static_cast<ScriptState*>(asGetActiveContext()->GetEngine()->GetUserData());
        if (!state->Host) ThrowInScript("Only a running game can do this");
        return state->Host;
    }

    template<typename T>
    struct Value {
        static void Construct(T* self) { new (self) T(); }
        static void CopyConstruct(const T& other, T* self) { new (self) T(other); }
        static void Destruct(T* self) { self->~T(); }
        static T& Assign(const T& other, T& self) { return self = other; }
    };

    template<typename T = ScriptEntity>
    void RegisterProxy(asIScriptEngine* engine, const char* type, asQWORD layout = 0, bool makeable = true) {
        const auto construct = [&](const std::string& declaration, const asSFuncPtr& function) {
            Check(engine->RegisterObjectBehaviour(type, asBEHAVE_CONSTRUCT, declaration.c_str(), function,
                                                  asCALL_CDECL_OBJLAST));
        };
        Check(engine->RegisterObjectType(type, sizeof(T), asOBJ_VALUE | asGetTypeTraits<T>() | layout));
        if (makeable) construct("void f()", asFUNCTION(Value<T>::Construct));
        construct(std::string("void f(const ") + type + " &in)", asFUNCTION(Value<T>::CopyConstruct));
        Check(engine->RegisterObjectBehaviour(type, asBEHAVE_DESTRUCT, "void f()",
                                              asFUNCTION(Value<T>::Destruct), asCALL_CDECL_OBJLAST));
        Method(engine, type, std::string(type) + " &opAssign(const " + type + " &in)", asFUNCTION(Value<T>::Assign));
    }

    // `Transform`, `Light` and `Camera` are the same data as `Entity`, under another script type. Returned
    // by reference: a temporary here trips an AngelScript compiler bug when `position` goes to an `&out`
    // parameter.
    inline const ScriptEntity& EntityTransform(const ScriptEntity& entity) { return entity; }

    /** @brief Light, Camera, Mesh and Material, and the Entity properties that give them. */
    void RegisterComponentBindings(asIScriptEngine* engine);
}
