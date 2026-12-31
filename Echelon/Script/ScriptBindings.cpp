#include "ScriptBindings.hpp"
#include "ScriptEngine.hpp"

#include "ECS/Components.hpp"
#include "Logger/LogBuffer.hpp"
#include "Platform/Input.hpp"
#include "Scene/Scene.hpp"
#include "Scene/TransformUtils.hpp"

#include <angelscript.h>
#include <scriptmath/scriptmath.h>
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

        // Free functions, as in GLSL.
        template<typename V>
        void RegisterVectorMath(asIScriptEngine* engine, const std::string& name) {
            struct Math {
                static float Length(const V& v) { return glm::length(v); }
                static float Distance(const V& a, const V& b) { return glm::distance(a, b); }
                static V Normalize(const V& v) {
                    const float length = glm::length(v);
                    return length > 0.0f ? v / length : V(0.0f);
                }
            };
            const auto function = [&](const std::string& declaration, const asSFuncPtr& pointer) {
                Check(engine->RegisterGlobalFunction(declaration.c_str(), pointer, asCALL_CDECL));
            };
            function("float length(const " + name + " &in)", asFUNCTION(Math::Length));
            function("float distance(const " + name + " &in, const " + name + " &in)", asFUNCTION(Math::Distance));
            function(name + " normalize(const " + name + " &in)", asFUNCTION(Math::Normalize));
        }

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

        // World space, parents included.
        glm::mat4 WorldMatrix(const ScriptEntity& transform) {
            if (!FindTransform(transform)) {
                asGetActiveContext()->SetException("Transform of an entity that no longer exists");
                return glm::mat4(1.0f);
            }
            return ComputeWorldTransform(*transform.Owner.lock()->GetEntityRegistry().lock(), transform.Handle);
        }
        glm::vec3 WorldPosition(const ScriptEntity& transform) { return glm::vec3(WorldMatrix(transform)[3]); }

        // As the camera has it: -Z is forward. Zero for a zero scale.
        template<int Column, int Sign>
        glm::vec3 Axis(const ScriptEntity& transform) {
            const glm::vec3 axis = glm::vec3(WorldMatrix(transform)[Column]) * static_cast<float>(Sign);
            const float length = glm::length(axis);
            return length > 0.0f ? axis / length : glm::vec3(0.0f);
        }

        void RegisterTransformReading(asIScriptEngine* engine, const char* name, const asSFuncPtr& function) {
            Check(engine->RegisterObjectMethod("Transform", ("vec3 get_" + std::string(name) + "() const property").c_str(),
                                               function, asCALL_CDECL_OBJLAST));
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
        // By scene and handle, so a destroyed entity still equals itself and nothing newer (handles are
        // versioned). Not by the weak pointer's owner: a scene has more than one.
        bool EntityEquals(const ScriptEntity& other, const ScriptEntity& self) {
            return self.Handle == other.Handle && self.Owner.lock() == other.Owner.lock();
        }

        // ---- Debug, Time, Input, Cursor ----
        ScriptState& State() {
            return *static_cast<ScriptState*>(asGetActiveContext()->GetEngine()->GetUserData());
        }

        // ---- The run: clone, destroy, find, events, timers. Null outside Play. ----
        ScriptHost* Host() {
            ScriptHost* host = State().Host;
            if (!host) asGetActiveContext()->SetException("Only a running game can do this");
            return host;
        }
        ScriptEntity EntityClone(const ScriptEntity& entity) {
            ScriptHost* host = Host();
            return host ? host->Clone(entity) : ScriptEntity{};
        }
        void EntityDestroy(const ScriptEntity& entity) { if (ScriptHost* host = Host()) host->Destroy(entity); }
        // Reading only, so it is quiet outside Play, as `entity` is while globals initialise.
        ScriptEntity Find(const std::string& name) {
            ScriptHost* host = State().Host;
            return host ? host->Find(name) : ScriptEntity{};
        }
        void SendEvent(const std::string& name, float value) { if (ScriptHost* host = Host()) host->SendEvent(name, value); }
        void Invoke(const std::string& method, float delay) { if (ScriptHost* host = Host()) host->Invoke(method, delay, -1.0f); }
        void InvokeRepeating(const std::string& method, float delay, float interval) {
            ScriptHost* host = Host();
            if (!host) return;
            if (!(interval > 0.0f)) asGetActiveContext()->SetException("A repeat interval must be above 0");
            else host->Invoke(method, delay, interval);
        }
        void CancelInvoke(const std::string& method) { if (ScriptHost* host = Host()) host->CancelInvoke(&method); }
        void CancelAllInvokes() { if (ScriptHost* host = Host()) host->CancelInvoke(nullptr); }

        void RegisterRunApi(asIScriptEngine* engine) {
            Check(engine->RegisterObjectMethod("Entity", "Entity Clone() const",
                                               asFUNCTION(EntityClone), asCALL_CDECL_OBJLAST));
            Check(engine->RegisterObjectMethod("Entity", "void Destroy() const",
                                               asFUNCTION(EntityDestroy), asCALL_CDECL_OBJLAST));
            const auto function = [&](const char* declaration, const asSFuncPtr& pointer) {
                Check(engine->RegisterGlobalFunction(declaration, pointer, asCALL_CDECL));
            };
            function("Entity Find(const string &in)", asFUNCTION(Find));
            function("void SendEvent(const string &in, float = 0)", asFUNCTION(SendEvent));
            function("void Invoke(const string &in, float)", asFUNCTION(Invoke));
            function("void InvokeRepeating(const string &in, float, float)", asFUNCTION(InvokeRepeating));
            function("void CancelInvoke(const string &in)", asFUNCTION(CancelInvoke));
            function("void CancelInvoke()", asFUNCTION(CancelAllInvokes));
        }

        // Straight into the Console's buffer, as source "Script", with the calling line.
        template<LogLevel Level>
        void Log(const std::string& message) {
            const char* section = nullptr;
            const int line = asGetActiveContext()->GetLineNumber(0, nullptr, &section);
            LogBuffer::Get().Push(Level, "Script", message, section ? section : "", line);
        }

        // Codes are raw: out of range reads as up, and never reaches the backend (which would log).
        bool GetKey(int key) {
            return State().Input && key >= Key::Space && key <= Key::Menu &&
                   Input::IsKeyPressed(static_cast<KeyCode>(key));
        }
        bool GetMouseButton(int button) {
            return State().Input && button >= 0 && button <= Mouse::ButtonLast &&
                   Input::IsMouseButtonPressed(static_cast<MouseCode>(button));
        }

        bool GetLocked()           { return State().CursorLocked; }
        void SetLocked(bool value) { State().CursorLocked = value; }
        bool GetVisible()           { return State().CursorVisible; }
        void SetVisible(bool value) { State().CursorVisible = value; }

        void RegisterKeys(asIScriptEngine* engine) {
            Check(engine->RegisterEnum("Key"));
            const auto key = [&](const std::string& name, int code) {
                Check(engine->RegisterEnumValue("Key", name.c_str(), code));
            };
            for (int c = 'A'; c <= 'Z'; ++c) key(std::string(1, static_cast<char>(c)), c);
            for (int i = 0; i <= 9; ++i) key("D" + std::to_string(i), Key::D0 + i);
            for (int i = 0; i <= 9; ++i) key("KP" + std::to_string(i), Key::KP0 + i);
            for (int i = 1; i <= 12; ++i) key("F" + std::to_string(i), Key::F1 + i - 1);
            #define ECHELON_KEY(name) key(#name, Key::name)
            ECHELON_KEY(Space); ECHELON_KEY(Apostrophe); ECHELON_KEY(Comma); ECHELON_KEY(Minus);
            ECHELON_KEY(Period); ECHELON_KEY(Slash); ECHELON_KEY(Semicolon); ECHELON_KEY(Equal);
            ECHELON_KEY(LeftBracket); ECHELON_KEY(Backslash); ECHELON_KEY(RightBracket); ECHELON_KEY(GraveAccent);
            ECHELON_KEY(Escape); ECHELON_KEY(Enter); ECHELON_KEY(Tab); ECHELON_KEY(Backspace);
            ECHELON_KEY(Insert); ECHELON_KEY(Delete); ECHELON_KEY(Right); ECHELON_KEY(Left);
            ECHELON_KEY(Down); ECHELON_KEY(Up); ECHELON_KEY(PageUp); ECHELON_KEY(PageDown);
            ECHELON_KEY(Home); ECHELON_KEY(End); ECHELON_KEY(CapsLock);
            ECHELON_KEY(KPDecimal); ECHELON_KEY(KPDivide); ECHELON_KEY(KPMultiply); ECHELON_KEY(KPSubtract);
            ECHELON_KEY(KPAdd); ECHELON_KEY(KPEnter); ECHELON_KEY(KPEqual);
            ECHELON_KEY(LeftShift); ECHELON_KEY(LeftControl); ECHELON_KEY(LeftAlt); ECHELON_KEY(LeftSuper);
            ECHELON_KEY(RightShift); ECHELON_KEY(RightControl); ECHELON_KEY(RightAlt); ECHELON_KEY(RightSuper);
            #undef ECHELON_KEY

            Check(engine->RegisterEnum("Mouse"));
            Check(engine->RegisterEnumValue("Mouse", "Left", Mouse::ButtonLeft));
            Check(engine->RegisterEnumValue("Mouse", "Right", Mouse::ButtonRight));
            Check(engine->RegisterEnumValue("Mouse", "Middle", Mouse::ButtonMiddle));
        }

        void RegisterPlayApi(asIScriptEngine* engine, ScriptState& state) {
            engine->SetUserData(&state);
            // `Key::W`, not a bare `W` in every script.
            Check(engine->SetEngineProperty(asEP_REQUIRE_ENUM_SCOPE, true));
            RegisterKeys(engine);

            const auto space = [&](const char* name) { Check(engine->SetDefaultNamespace(name)); };
            const auto function = [&](const char* declaration, const asSFuncPtr& pointer) {
                Check(engine->RegisterGlobalFunction(declaration, pointer, asCALL_CDECL));
            };
            const auto value = [&](const char* declaration, void* address) {
                Check(engine->RegisterGlobalProperty(declaration, address));
            };

            space("Debug");
            function("void Log(const string &in)", asFUNCTION(Log<LogLevel::Info>));
            function("void LogWarning(const string &in)", asFUNCTION(Log<LogLevel::Warn>));
            function("void LogError(const string &in)", asFUNCTION(Log<LogLevel::Error>));

            space("Time");
            value("const float deltaTime", &state.DeltaTime);
            value("const float time", &state.Time);

            space("Input");
            function("bool GetKey(int)", asFUNCTION(GetKey));
            function("bool GetMouseButton(int)", asFUNCTION(GetMouseButton));
            value("const vec2 mouseDelta", &state.MouseDelta);

            space("Cursor");
            function("bool get_locked() property", asFUNCTION(GetLocked));
            function("void set_locked(bool) property", asFUNCTION(SetLocked));
            function("bool get_visible() property", asFUNCTION(GetVisible));
            function("void set_visible(bool) property", asFUNCTION(SetVisible));
            space("");
        }
    }

    void RegisterScriptBindings(asIScriptEngine* engine, ScriptState& state) {
        RegisterStdString(engine);
        RegisterScriptMath(engine);   // all by value: nothing for the `&out` compiler bug

        RegisterVector<glm::vec2>(engine, "vec2");
        RegisterVector<glm::vec3>(engine, "vec3");
        RegisterVector<glm::vec4>(engine, "vec4");
        RegisterVectorMath<glm::vec2>(engine, "vec2");
        RegisterVectorMath<glm::vec3>(engine, "vec3");
        RegisterVectorMath<glm::vec4>(engine, "vec4");

        RegisterProxy(engine, "Transform");
        RegisterTransformMember<&TransformComponent::Position>(engine, "position");
        RegisterTransformMember<&TransformComponent::Rotation>(engine, "rotation");
        RegisterTransformMember<&TransformComponent::Scale>(engine, "scale");

        RegisterTransformReading(engine, "worldPosition", asFUNCTION(WorldPosition));
        RegisterTransformReading(engine, "forward", asFUNCTION((Axis<2, -1>)));
        RegisterTransformReading(engine, "right", asFUNCTION((Axis<0, 1>)));
        RegisterTransformReading(engine, "up", asFUNCTION((Axis<1, 1>)));

        RegisterProxy(engine, "Entity");
        Check(engine->RegisterObjectMethod("Entity", "Transform &get_transform() const property",
                                           asFUNCTION(EntityTransform), asCALL_CDECL_OBJLAST));
        Check(engine->RegisterObjectMethod("Entity", "bool get_valid() const property",
                                           asFUNCTION(EntityValid), asCALL_CDECL_OBJLAST));

        Check(engine->RegisterObjectMethod("Entity", "bool opEquals(const Entity &in) const",
                                           asFUNCTION(EntityEquals), asCALL_CDECL_OBJLAST));

        RegisterPlayApi(engine, state);
        RegisterRunApi(engine);
    }
}
