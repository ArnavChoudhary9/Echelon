#include "BindingUtils.hpp"
#include "Platform/InputActions.hpp"

#include "ECS/Components.hpp"
#include "Logger/LogBuffer.hpp"
#include "Platform/Input.hpp"
#include "Scene/Scene.hpp"
#include "Scene/TransformUtils.hpp"

#include <angelscript.h>
#include <scriptmath/scriptmath.h>
#include <scriptstdstring/scriptstdstring.h>

#include <cmath>
#include <new>

namespace Echelon {
    namespace {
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
                Function(engine, declaration.c_str(), pointer);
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
        constexpr const char* kNoTransform = "Transform of an entity that no longer exists";

        // World space, parents included.
        glm::mat4 WorldMatrix(const ScriptEntity& transform) {
            if (!FindTransform(transform)) {
                ThrowInScript(kNoTransform);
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
            Method(engine, "Transform", "vec3 get_" + std::string(name) + "() const property", function);
        }

        template<glm::vec3 TransformComponent::* Member>
        glm::vec3& Get(const ScriptEntity& transform) {
            if (TransformComponent* component = FindTransform(transform))
                return component->*Member;
            // The exception ends the script before it can use what is returned here.
            ThrowInScript(kNoTransform);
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
            Method(engine, "Transform", "vec3 &get_" + name + "() const property", asFUNCTION(Get<Member>));
            Method(engine, "Transform", "void set_" + name + "(const vec3 &in) property", asFUNCTION((Set<Member>)));
        }

        bool EntityValid(const ScriptEntity& entity) { return FindTransform(entity) != nullptr; }
        // By scene and handle, so a destroyed entity still equals itself and nothing newer (handles are
        // versioned). Not by the weak pointer's owner: a scene has more than one.
        bool EntityEquals(const ScriptEntity& other, const ScriptEntity& self) {
            return self.Handle == other.Handle && self.Owner.lock() == other.Owner.lock();
        }

        // ---- The run: clone, destroy, find, events, timers ----
        ScriptState& State() {
            return *static_cast<ScriptState*>(asGetActiveContext()->GetEngine()->GetUserData());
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
            if (!(interval > 0.0f)) ThrowInScript("A repeat interval must be above 0");
            else host->Invoke(method, delay, interval);
        }
        void CancelInvoke(const std::string& method) { if (ScriptHost* host = Host()) host->CancelInvoke(&method); }
        void CancelAllInvokes() { if (ScriptHost* host = Host()) host->CancelInvoke(nullptr); }

        void RegisterRunApi(asIScriptEngine* engine) {
            Method(engine, "Entity", "Entity Clone() const", asFUNCTION(EntityClone));
            Method(engine, "Entity", "void Destroy() const", asFUNCTION(EntityDestroy));
            const auto function = [&](const char* declaration, const asSFuncPtr& pointer) {
                Function(engine, declaration, pointer);
            };
            function("Entity Find(const string &in)", asFUNCTION(Find));
            function("void SendEvent(const string &in, float = 0)", asFUNCTION(SendEvent));
            function("void Invoke(const string &in, float)", asFUNCTION(Invoke));
            function("void InvokeRepeating(const string &in, float, float)", asFUNCTION(InvokeRepeating));
            function("void CancelInvoke(const string &in)", asFUNCTION(CancelInvoke));
            function("void CancelInvoke()", asFUNCTION(CancelAllInvokes));
        }

        // ---- Debug, Time, Input, Cursor ----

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
        // Edges need no gate: InputState records none while input is closed, but the releases of closing.
        template<bool (InputState::*Edge)(uint16_t) const>
        bool GetEdge(int code) {
            const InputState* devices = State().Devices;
            return devices && code >= 0 && code <= Key::Menu && (devices->*Edge)(static_cast<uint16_t>(code));
        }
        bool IsGamepadConnected(int pad) {
            const InputState* devices = State().Devices;
            return devices && devices->GamepadConnected(pad);
        }

        // ---- Actions ----
        // False, quietly outside Play; a script error for a name or number that can't be meant.
        bool CheckAction(const std::string& name, int pad, ActionType type) {
            const InputActions* actions = State().Actions;
            if (!actions) return false;
            const InputAction* action = actions->Find(name);
            if (!action)
                ThrowInScript("There is no input action '" + name + "'" + (actions->Actions().empty()
                    ? ": Assets/Input.ehinput is missing, empty or can't be read" : " in Assets/Input.ehinput"));
            else if (action->Type != type)
                ThrowInScript("Input action '" + name + "' is " +
                    (action->Type == ActionType::Button ? "a button: read it with Input::Pressed, Held or Released"
                     : action->Type == ActionType::Axis1 ? "a 1D axis: read it with Input::Axis"
                                                         : "a 2D axis: read it with Input::Axis2"));
            else if (pad < -1 || pad >= InputState::kMaxGamepads)
                ThrowInScript("A controller number is 0 to 3");
            else
                return true;
            return false;
        }
        template<bool (InputActions::*Query)(std::string_view, int) const>
        bool GetAction(const std::string& name, int pad) {
            return CheckAction(name, pad, ActionType::Button) && (State().Actions->*Query)(name, pad);
        }
        float GetActionAxis(const std::string& name, int pad) {
            return CheckAction(name, pad, ActionType::Axis1) ? State().Actions->Axis(name, pad) : 0.0f;
        }
        glm::vec2 GetActionAxis2(const std::string& name, int pad) {
            return CheckAction(name, pad, ActionType::Axis2) ? State().Actions->Axis2(name, pad) : glm::vec2(0.0f);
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
            for (const NamedInput& input : NamedInputs())
                if (input.Source.Type == InputSource::Key) key(input.Name, input.Source.Code);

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
                Function(engine, declaration, pointer);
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
            function("bool GetKeyDown(int)", asFUNCTION(GetEdge<&InputState::KeyPressed>));
            function("bool GetKeyUp(int)", asFUNCTION(GetEdge<&InputState::KeyReleased>));
            function("bool GetMouseButtonDown(int)", asFUNCTION(GetEdge<&InputState::MousePressed>));
            function("bool GetMouseButtonUp(int)", asFUNCTION(GetEdge<&InputState::MouseReleased>));
            function("bool IsGamepadConnected(int)", asFUNCTION(IsGamepadConnected));
            function("bool Pressed(const string &in, int = -1)", asFUNCTION(GetAction<&InputActions::Pressed>));
            function("bool Held(const string &in, int = -1)", asFUNCTION(GetAction<&InputActions::Held>));
            function("bool Released(const string &in, int = -1)", asFUNCTION(GetAction<&InputActions::Released>));
            function("float Axis(const string &in, int = -1)", asFUNCTION(GetActionAxis));
            function("vec2 Axis2(const string &in, int = -1)", asFUNCTION(GetActionAxis2));
            value("const vec2 mouseDelta", &state.MouseDelta);
            value("const vec2 mousePosition", &state.MousePosition);
            value("const vec2 scroll", &state.Scroll);

            space("Cursor");
            function("bool get_locked() property", asFUNCTION(GetLocked));
            function("void set_locked(bool) property", asFUNCTION(SetLocked));
            function("bool get_visible() property", asFUNCTION(GetVisible));
            function("void set_visible(bool) property", asFUNCTION(SetVisible));
            space("");
        }
    }

    void ThrowInScript(const std::string& message) { asGetActiveContext()->SetException(message.c_str()); }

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
        Method(engine, "Entity", "Transform &get_transform() const property", asFUNCTION(EntityTransform));
        Method(engine, "Entity", "bool get_valid() const property", asFUNCTION(EntityValid));

        RegisterComponentBindings(engine);
        Method(engine, "Entity", "bool opEquals(const Entity &in) const", asFUNCTION(EntityEquals));

        RegisterPlayApi(engine, state);
        RegisterRunApi(engine);
    }
}
