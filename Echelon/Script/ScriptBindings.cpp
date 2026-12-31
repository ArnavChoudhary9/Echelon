#include "ScriptBindings.hpp"
#include "ScriptEngine.hpp"

#include "ECS/Components.hpp"
#include "Scene/Scene.hpp"

#include <angelscript.h>
#include <scriptstdstring/scriptstdstring.h>

#include <cassert>
#include <new>
#include <type_traits>

namespace Echelon {
    namespace {
        void Check(int result) {
            assert(result >= 0 && "script registration failed");
            (void)result;
        }

        // ---- glm vectors: plain values ----
        template<typename V>
        struct Vector {
            static void Zero(V* self) { new (self) V(0.0f); }
            static void Make2(float x, float y, V* self) requires (V::length() == 2) { new (self) V(x, y); }
            static void Make3(float x, float y, float z, V* self) requires (V::length() == 3) { new (self) V(x, y, z); }
            static void Make4(float x, float y, float z, float w, V* self) requires (V::length() == 4) { new (self) V(x, y, z, w); }

            static V Add(const V& a, const V& b) { return a + b; }
            static V Sub(const V& a, const V& b) { return a - b; }
            static V Neg(const V& a) { return -a; }
            static V Mul(const V& a, float s) { return a * s; }
            static V Div(const V& a, float s) { return a / s; }
            static bool Equals(const V& a, const V& b) { return a == b; }
            static V& AddAssign(V& a, const V& b) { return a += b; }
            static V& SubAssign(V& a, const V& b) { return a -= b; }
            static V& MulAssign(V& a, float s) { return a *= s; }
        };

        template<typename V>
        void RegisterVector(asIScriptEngine* engine, const std::string& name) {
            using Ops = Vector<V>;
            const char* type = name.c_str();
            Check(engine->RegisterObjectType(type, sizeof(V),
                asOBJ_VALUE | asOBJ_POD | asOBJ_APP_CLASS_ALLFLOATS | asGetTypeTraits<V>()));

            const auto constructor = [&](const std::string& params, const asSFuncPtr& function) {
                Check(engine->RegisterObjectBehaviour(type, asBEHAVE_CONSTRUCT, ("void f(" + params + ")").c_str(),
                                                      function, asCALL_CDECL_OBJLAST));
            };
            constructor("", asFUNCTION(Ops::Zero));
            if constexpr (V::length() == 2) constructor("float, float", asFUNCTION(Ops::Make2));
            if constexpr (V::length() == 3) constructor("float, float, float", asFUNCTION(Ops::Make3));
            if constexpr (V::length() == 4) constructor("float, float, float, float", asFUNCTION(Ops::Make4));

            const char* members[] = { "x", "y", "z", "w" };
            for (int i = 0; i < V::length(); ++i)
                Check(engine->RegisterObjectProperty(type, (std::string("float ") + members[i]).c_str(),
                                                     i * static_cast<int>(sizeof(float))));

            // '$' stands for the type's name.
            const auto method = [&](std::string declaration, const asSFuncPtr& function) {
                for (size_t at; (at = declaration.find('$')) != std::string::npos;)
                    declaration.replace(at, 1, name);
                Check(engine->RegisterObjectMethod(type, declaration.c_str(), function, asCALL_CDECL_OBJFIRST));
            };
            method("$ opAdd(const $ &in) const", asFUNCTION(Ops::Add));
            method("$ opSub(const $ &in) const", asFUNCTION(Ops::Sub));
            method("$ opNeg() const", asFUNCTION(Ops::Neg));
            method("$ opMul(float) const", asFUNCTION(Ops::Mul));
            method("$ opMul_r(float) const", asFUNCTION(Ops::Mul));
            method("$ opDiv(float) const", asFUNCTION(Ops::Div));
            method("bool opEquals(const $ &in) const", asFUNCTION(Ops::Equals));
            method("$ &opAddAssign(const $ &in)", asFUNCTION(Ops::AddAssign));
            method("$ &opSubAssign(const $ &in)", asFUNCTION(Ops::SubAssign));
            method("$ &opMulAssign(float)", asFUNCTION(Ops::MulAssign));
        }

        // ---- Entity and Transform: proxies, looked up on every access ----
        TransformComponent* FindTransform(const ScriptEntity& entity) {
            const Ref<Scene> scene = entity.Owner.lock();
            if (!scene) return nullptr;
            const Ref<EntityRegistry> registry = scene->GetEntityRegistry().lock();
            if (!registry->valid(entity.Handle)) return nullptr;   // entt handles are versioned
            return registry->try_get<TransformComponent>(entity.Handle);
        }

        template<glm::vec3 TransformComponent::* Member>
        glm::vec3& Get(const ScriptEntity& transform) {
            if (TransformComponent* component = FindTransform(transform))
                return component->*Member;
            // The exception ends the script before it can use what is returned here.
            asGetActiveContext()->SetException("Transform of an entity that no longer exists");
            static thread_local glm::vec3 unused;
            return unused;
        }

        template<glm::vec3 TransformComponent::* Member>
        void Set(const glm::vec3& value, const ScriptEntity& transform) {
            const glm::vec3 copy = value;
            Get<Member>(transform) = copy;
        }

        template<glm::vec3 TransformComponent::* Member>
        void RegisterTransformMember(asIScriptEngine* engine, const std::string& name) {
            Check(engine->RegisterObjectMethod("Transform", ("vec3 &get_" + name + "() const property").c_str(),
                                               asFUNCTION(Get<Member>), asCALL_CDECL_OBJLAST));
            Check(engine->RegisterObjectMethod("Transform", ("void set_" + name + "(const vec3 &in) property").c_str(),
                                               asFUNCTION((Set<Member>)), asCALL_CDECL_OBJLAST));
        }

        void Construct(ScriptEntity* self) { new (self) ScriptEntity(); }
        void CopyConstruct(const ScriptEntity& other, ScriptEntity* self) { new (self) ScriptEntity(other); }
        void Destruct(ScriptEntity* self) { self->~ScriptEntity(); }
        ScriptEntity& Assign(const ScriptEntity& other, ScriptEntity& self) { return self = other; }

        void RegisterProxy(asIScriptEngine* engine, const char* type) {
            Check(engine->RegisterObjectType(type, sizeof(ScriptEntity), asOBJ_VALUE | asGetTypeTraits<ScriptEntity>()));
            Check(engine->RegisterObjectBehaviour(type, asBEHAVE_CONSTRUCT, "void f()",
                                                  asFUNCTION(Construct), asCALL_CDECL_OBJLAST));
            Check(engine->RegisterObjectBehaviour(type, asBEHAVE_CONSTRUCT,
                                                  (std::string("void f(const ") + type + " &in)").c_str(),
                                                  asFUNCTION(CopyConstruct), asCALL_CDECL_OBJLAST));
            Check(engine->RegisterObjectBehaviour(type, asBEHAVE_DESTRUCT, "void f()",
                                                  asFUNCTION(Destruct), asCALL_CDECL_OBJLAST));
            Check(engine->RegisterObjectMethod(type, (std::string(type) + " &opAssign(const " + type + " &in)").c_str(),
                                               asFUNCTION(Assign), asCALL_CDECL_OBJLAST));
        }

        // `Transform` is the same data as `Entity`, under another script type. Returned by reference:
        // a temporary here trips an AngelScript compiler bug when `position` goes to an `&out` parameter.
        const ScriptEntity& EntityTransform(const ScriptEntity& entity) { return entity; }
        bool EntityValid(const ScriptEntity& entity) { return FindTransform(entity) != nullptr; }
    }

    void RegisterScriptBindings(asIScriptEngine* engine) {
        RegisterStdString(engine);

        RegisterVector<glm::vec2>(engine, "vec2");
        RegisterVector<glm::vec3>(engine, "vec3");
        RegisterVector<glm::vec4>(engine, "vec4");

        RegisterProxy(engine, "Transform");
        RegisterTransformMember<&TransformComponent::Position>(engine, "position");
        RegisterTransformMember<&TransformComponent::Rotation>(engine, "rotation");
        RegisterTransformMember<&TransformComponent::Scale>(engine, "scale");

        RegisterProxy(engine, "Entity");
        Check(engine->RegisterObjectMethod("Entity", "Transform &get_transform() const property",
                                           asFUNCTION(EntityTransform), asCALL_CDECL_OBJLAST));
        Check(engine->RegisterObjectMethod("Entity", "bool get_valid() const property",
                                           asFUNCTION(EntityValid), asCALL_CDECL_OBJLAST));
    }
}
