#include "ScriptBindings.hpp"
#include "ScriptEngine.hpp"

#include "Asset/AssetManager.hpp"
#include "Asset/Material/Material.hpp"
#include "Asset/Material/MaterialTemplate.hpp"
#include "ECS/Components.hpp"
#include "Logger/LogBuffer.hpp"
#include "Platform/Input.hpp"
#include "Scene/Scene.hpp"
#include "Scene/SceneAssets.hpp"
#include "Scene/TransformUtils.hpp"

#include <angelscript.h>
#include <scriptmath/scriptmath.h>
#include <scriptstdstring/scriptstdstring.h>

#include <algorithm>
#include <cassert>
#include <cmath>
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
        template<typename C>
        C* FindComponent(const ScriptEntity& entity) {
            const Ref<Scene> scene = entity.Owner.lock();
            if (!scene) return nullptr;
            const Ref<EntityRegistry> registry = scene->GetEntityRegistry().lock();
            if (!registry->valid(entity.Handle)) return nullptr;   // entt handles are versioned
            return registry->try_get<C>(entity.Handle);
        }
        TransformComponent* FindTransform(const ScriptEntity& entity) { return FindComponent<TransformComponent>(entity); }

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

        template<typename T>
        struct Value {
            static void Construct(T* self) { new (self) T(); }
            static void CopyConstruct(const T& other, T* self) { new (self) T(other); }
            static void Destruct(T* self) { self->~T(); }
            static T& Assign(const T& other, T& self) { return self = other; }
        };

        template<typename T = ScriptEntity>
        void RegisterProxy(asIScriptEngine* engine, const char* type, asQWORD layout = 0, bool makeable = true) {
            Check(engine->RegisterObjectType(type, sizeof(T), asOBJ_VALUE | asGetTypeTraits<T>() | layout));
            if (makeable)
                Check(engine->RegisterObjectBehaviour(type, asBEHAVE_CONSTRUCT, "void f()",
                                                      asFUNCTION(Value<T>::Construct), asCALL_CDECL_OBJLAST));
            Check(engine->RegisterObjectBehaviour(type, asBEHAVE_CONSTRUCT,
                                                  (std::string("void f(const ") + type + " &in)").c_str(),
                                                  asFUNCTION(Value<T>::CopyConstruct), asCALL_CDECL_OBJLAST));
            Check(engine->RegisterObjectBehaviour(type, asBEHAVE_DESTRUCT, "void f()",
                                                  asFUNCTION(Value<T>::Destruct), asCALL_CDECL_OBJLAST));
            Check(engine->RegisterObjectMethod(type, (std::string(type) + " &opAssign(const " + type + " &in)").c_str(),
                                               asFUNCTION(Value<T>::Assign), asCALL_CDECL_OBJLAST));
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

        ScriptState& State() {
            return *static_cast<ScriptState*>(asGetActiveContext()->GetEngine()->GetUserData());
        }

        // ---- The run: clone, destroy, find, events, timers. Null outside Play. ----
        ScriptHost* Host() {
            ScriptHost* host = State().Host;
            if (!host) asGetActiveContext()->SetException("Only a running game can do this");
            return host;
        }
        // ---- Light and Camera: proxies of the entity's component ----
        void Throw(const std::string& message) { asGetActiveContext()->SetException(message.c_str()); }

        /** @brief The component, or a script exception and a spare one that ends unused. */
        template<typename C>
        C& Component(const ScriptEntity& entity) {
            if (C* component = FindComponent<C>(entity)) return *component;
            Throw(std::is_same_v<C, LightComponent> ? "The entity has no light" : "The entity has no camera");
            static thread_local C spare;
            return spare;
        }

        template<typename C>
        bool Has(const ScriptEntity& entity) { return FindComponent<C>(entity) != nullptr; }

        template<typename T, T LightComponent::* Member>
        T GetLight(const ScriptEntity& light) { return Component<LightComponent>(light).*Member; }
        template<bool LightComponent::* Member>
        void SetLightFlag(bool value, const ScriptEntity& light) { Component<LightComponent>(light).*Member = value; }
        // A NaN or infinity passes a clamp and blacks out what it lights: such a write is ignored.
        // The Inspector's limits.
        template<float LightComponent::* Member, int Max>
        void SetLightNumber(float value, const ScriptEntity& light) {
            LightComponent& component = Component<LightComponent>(light);
            if (std::isfinite(value)) component.*Member = std::clamp(value, 0.0f, static_cast<float>(Max));
        }
        glm::vec3& GetLightColor(const ScriptEntity& light) { return Component<LightComponent>(light).Color; }
        void SetLightColor(const glm::vec3& value, const ScriptEntity& light) {
            const glm::vec3 copy = value;
            LightComponent& component = Component<LightComponent>(light);
            if (std::isfinite(copy.x) && std::isfinite(copy.y) && std::isfinite(copy.z))
                component.Color = glm::clamp(copy, 0.0f, 1.0f);
        }

        bool Perspective(const Camera& camera) { return camera.GetProjectionType() == ProjectionType::Perspective; }

        // The setters of Camera choose the projection too: put it back.
        void SetView(const ScriptEntity& entity, float fov, float size, float nearClip, float farClip) {
            Camera& camera = Component<CameraComponent>(entity).Cam;
            const ProjectionType type = camera.GetProjectionType();
            const bool perspective = Perspective(camera);
            camera.SetPerspective(fov, perspective ? nearClip : camera.GetNearClip(),
                                  perspective ? farClip : camera.GetFarClip());
            camera.SetOrthographic(size, perspective ? camera.GetOrthoNearClip() : nearClip,
                                   perspective ? camera.GetOrthoFarClip() : farClip);
            camera.SetProjectionType(type);
        }

        const Camera& Cam(const ScriptEntity& entity) { return Component<CameraComponent>(entity).Cam; }
        float NearClip(const Camera& c) { return Perspective(c) ? c.GetNearClip() : c.GetOrthoNearClip(); }
        float FarClip(const Camera& c) { return Perspective(c) ? c.GetFarClip() : c.GetOrthoFarClip(); }
        float GetFov(const ScriptEntity& e) { return Cam(e).GetFOV(); }
        float GetSize(const ScriptEntity& e) { return Cam(e).GetOrthoSize(); }
        float GetNear(const ScriptEntity& e) { return NearClip(Cam(e)); }
        float GetFar(const ScriptEntity& e) { return FarClip(Cam(e)); }
        void SetFov(float v, const ScriptEntity& e) {
            const Camera& c = Cam(e);
            if (std::isfinite(v)) SetView(e, std::clamp(v, 1.0f, 179.0f), c.GetOrthoSize(), NearClip(c), FarClip(c));
        }
        void SetSize(float v, const ScriptEntity& e) {
            const Camera& c = Cam(e);
            if (std::isfinite(v)) SetView(e, c.GetFOV(), std::max(v, 0.001f), NearClip(c), FarClip(c));
        }
        // A perspective near plane at 0 or behind the camera draws nothing.
        float Plane(const Camera& c, float v) { return Perspective(c) ? std::max(v, 0.001f) : v; }
        void SetNear(float v, const ScriptEntity& e) {
            const Camera& c = Cam(e);
            if (std::isfinite(v)) SetView(e, c.GetFOV(), c.GetOrthoSize(), Plane(c, v), FarClip(c));
        }
        void SetFar(float v, const ScriptEntity& e) {
            const Camera& c = Cam(e);
            if (std::isfinite(v)) SetView(e, c.GetFOV(), c.GetOrthoSize(), NearClip(c), Plane(c, v));
        }
        bool GetPrimary(const ScriptEntity& e) { return Component<CameraComponent>(e).Primary; }
        void SetPrimary(bool v, const ScriptEntity& e) { Component<CameraComponent>(e).Primary = v; }
        bool GetOrthographic(const ScriptEntity& e) { return !Perspective(Cam(e)); }
        void SetOrthographicType(bool v, const ScriptEntity& e) {
            Component<CameraComponent>(e).Cam.SetProjectionType(v ? ProjectionType::Orthographic
                                                                  : ProjectionType::Perspective);
        }

        // The setters are const: they change the entity's component, not the proxy. So `entity.light`
        // can be returned as const, which stops `entity.light = other` from re-pointing `entity`.
        template<typename Getter>
        void Property(asIScriptEngine* engine, const char* type, const std::string& valueType, const std::string& name,
                      Getter get, const asSFuncPtr& set) {
            Check(engine->RegisterObjectMethod(type, (valueType + " get_" + name + "() const property").c_str(),
                                               get, asCALL_CDECL_OBJLAST));
            const std::string parameter = valueType == "vec3 &" ? "const vec3 &in" : valueType;
            Check(engine->RegisterObjectMethod(type, ("void set_" + name + "(" + parameter + ") const property").c_str(),
                                               set, asCALL_CDECL_OBJLAST));
        }

        void RegisterLightAndCamera(asIScriptEngine* engine) {
            // Not constructible: `parseFloat("1", Light().intensity)`, a number of a temporary as an `&out`
            // argument, trips an assertion in AngelScript's compiler (see RefusesSource).
            RegisterProxy(engine, "Light", 0, false);
            RegisterProxy(engine, "Camera", 0, false);

            Property(engine, "Light", "vec3 &", "color", asFUNCTION(GetLightColor), asFUNCTION(SetLightColor));
            const auto number = [&]<float LightComponent::* Member, int Max>(const char* name) {
                Property(engine, "Light", "float", name, asFUNCTION((GetLight<float, Member>)),
                         asFUNCTION((SetLightNumber<Member, Max>)));
            };
            number.template operator()<&LightComponent::Intensity, 1000>("intensity");
            number.template operator()<&LightComponent::Range, 10000>("range");
            number.template operator()<&LightComponent::InnerAngle, 89>("innerAngle");
            number.template operator()<&LightComponent::OuterAngle, 89>("outerAngle");
            Property(engine, "Light", "bool", "enabled", asFUNCTION((GetLight<bool, &LightComponent::Enabled>)),
                     asFUNCTION(SetLightFlag<&LightComponent::Enabled>));
            Property(engine, "Light", "bool", "castsShadows",
                     asFUNCTION((GetLight<bool, &LightComponent::CastsShadows>)),
                     asFUNCTION(SetLightFlag<&LightComponent::CastsShadows>));

            Property(engine, "Camera", "float", "fov", asFUNCTION(GetFov), asFUNCTION(SetFov));
            Property(engine, "Camera", "float", "orthographicSize", asFUNCTION(GetSize), asFUNCTION(SetSize));
            Property(engine, "Camera", "float", "nearClip", asFUNCTION(GetNear), asFUNCTION(SetNear));
            Property(engine, "Camera", "float", "farClip", asFUNCTION(GetFar), asFUNCTION(SetFar));
            Property(engine, "Camera", "bool", "primary", asFUNCTION(GetPrimary), asFUNCTION(SetPrimary));
            Property(engine, "Camera", "bool", "orthographic", asFUNCTION(GetOrthographic),
                     asFUNCTION(SetOrthographicType));

            Check(engine->RegisterObjectMethod("Light", "bool get_valid() const property",
                                               asFUNCTION(Has<LightComponent>), asCALL_CDECL_OBJLAST));
            Check(engine->RegisterObjectMethod("Camera", "bool get_valid() const property",
                                               asFUNCTION(Has<CameraComponent>), asCALL_CDECL_OBJLAST));
        }

        // ---- Mesh and Material assets. A material is shared by everything that uses it. ----
        /** @brief Loaded and this renderer's, or null. */
        Ref<Material> Usable(const UUID& handle) {
            auto material = AssetManager::Get().GetAssetAs<Material>(handle);
            return material && material->IsForSelectedRenderer() ? material : nullptr;
        }
        bool MeshValid(const ScriptMesh& mesh) { return AssetManager::Get().GetAssetAs<Mesh>(mesh.Handle) != nullptr; }
        bool MaterialValid(const ScriptMaterial& material) { return Usable(material.Handle) != nullptr; }
        template<typename T>
        bool SameAsset(const T& other, const T& self) { return self.Handle == other.Handle; }

        const char* ParamName(MaterialParamType type) { return MaterialParamTypeToString(type); }

        /** @brief The value of parameter @p name, its own or the template's; an exception and null if none. */
        const MaterialParam* Read(const ScriptMaterial& self, const std::string& name) {
            const Ref<Material> material = Usable(self.Handle);
            if (!material) { Throw("The material is not valid"); return nullptr; }
            const MaterialParam* param = material->Resolve(name);
            if (!param) Throw("The material has no parameter '" + name + "'");
            return param;
        }
        void WrongType(const std::string& name, MaterialParamType type) {
            Throw("Material parameter '" + name + "' is of type " + ParamName(type));
        }

        template<MaterialParamType Type, typename T>
        T GetParam(const std::string& name, const ScriptMaterial& self) {
            T value{};
            if (const MaterialParam* param = Read(self, name)) {
                if (param->Type == Type) std::memcpy(&value, param->Data, sizeof(T));
                else WrongType(name, param->Type);
            }
            return value;
        }
        glm::vec4 GetVectorParam(const std::string& name, const ScriptMaterial& self) {
            glm::vec4 value(0.0f);
            if (const MaterialParam* param = Read(self, name)) {
                if (param->Type == MaterialParamType::Float2 || param->Type == MaterialParamType::Float3 ||
                    param->Type == MaterialParamType::Float4)
                    std::memcpy(&value, param->Data, param->ByteSize());
                else WrongType(name, param->Type);
            }
            return value;
        }

        // Every change goes through here: the host hears of it before it happens.
        template<typename Change>
        void Write(const ScriptMaterial& self, const Change& change) {
            const Ref<Material> material = Usable(self.Handle);
            if (!material) { Throw("The material is not valid"); return; }
            ScriptHost* host = Host();
            if (!host || !host->BeforeMaterialWrite(material, self.Handle)) return;
            change(*material);
            material->Invalidate();
        }

        void SetParam(const ScriptMaterial& self, const std::string& name, const MaterialParam& value) {
            const Ref<Material> material = Usable(self.Handle);
            if (!material) { Throw("The material is not valid"); return; }
            // The template's type decides how many bytes are packed.
            const auto shader = material->GetTemplate();
            const auto* declared = shader ? shader->FindParam(name) : nullptr;
            if (!declared) Throw("The material has no parameter '" + name + "'");
            else if (declared->Type != value.Type) WrongType(name, declared->Type);
            else if (value.Type == MaterialParamType::Int ||
                     std::all_of(value.Data, value.Data + value.ByteSize() / sizeof(float),
                                 [](float v) { return std::isfinite(v); }))
                Write(self, [&](Material& target) { target.SetParam(name, value); });
        }
        void SetFloat(const std::string& name, float v, const ScriptMaterial& self) { SetParam(self, name, MaterialParam::Make(v)); }
        void SetInt(const std::string& name, int v, const ScriptMaterial& self) { SetParam(self, name, MaterialParam::MakeInt(v)); }
        template<typename V>
        void SetVector(const std::string& name, const V& v, const ScriptMaterial& self) { SetParam(self, name, MaterialParam::Make(v)); }

        bool GetTransparent(const ScriptMaterial& self) {
            const Ref<Material> material = Usable(self.Handle);
            if (!material) Throw("The material is not valid");
            return material && material->Transparent;
        }
        void SetTransparent(bool value, const ScriptMaterial& self) {
            Write(self, [value](Material& material) { material.Transparent = value; });
        }

        // ---- entity.mesh and entity.material ----
        ScriptMesh GetMesh(const ScriptEntity& entity) {
            ScriptMesh mesh;
            if (!FindTransform(entity)) { Throw("Mesh of an entity that no longer exists"); return mesh; }
            if (const auto* component = FindComponent<MeshComponent>(entity)) {
                UUID handle = component->MeshHandle;
                if ((!handle.IsNull() || !component->MeshSource.empty()) && ResolveMesh(handle, component->MeshSource))
                    mesh.Handle = handle;
            }
            return mesh;
        }
        ScriptMaterial GetMaterial(const ScriptEntity& entity) {
            ScriptMaterial material;
            if (!FindTransform(entity)) { Throw("Material of an entity that no longer exists"); return material; }
            if (const auto* component = FindComponent<MaterialComponent>(entity)) {
                UUID handle = component->MaterialHandle;
                if ((!handle.IsNull() || !component->MaterialSource.empty()) &&
                    ResolveMaterial(handle, component->MaterialSource))
                    material.Handle = handle;
            }
            return material;
        }
        void SetMesh(const ScriptMesh& mesh, const ScriptEntity& entity) {
            MeshComponent* component = FindComponent<MeshComponent>(entity);
            if (!component) Throw("The entity has no mesh component");
            else if (!MeshValid(mesh)) Throw("The mesh is not valid");
            else {
                component->MeshHandle = mesh.Handle;
                component->MeshSource = AssetSource(mesh.Handle);   // empty for a built-in
                component->RuntimeMesh = nullptr;                    // or it is not resolved again
                component->ResolveEpoch = UINT64_MAX;
                component->Invalidate();
            }
        }
        void SetMaterial(const ScriptMaterial& material, const ScriptEntity& entity) {
            MaterialComponent* component = FindComponent<MaterialComponent>(entity);
            if (!component) Throw("The entity has no material component");
            else if (!MaterialValid(material)) Throw("The material is not valid");
            else {
                component->MaterialHandle = material.Handle;
                component->MaterialSource = AssetSource(material.Handle);
                component->RuntimeMaterial = nullptr;
                component->ForeignRenderer.clear();
                component->ResolveEpoch = UINT64_MAX;
                component->Invalidate();
            }
        }

        void RegisterAssets(asIScriptEngine* engine) {
            // A trivially copyable handle comes back in integer registers: AngelScript has to be told.
            static_assert(std::is_trivially_copyable_v<ScriptMesh> && std::is_trivially_copyable_v<ScriptMaterial>);
            RegisterProxy<ScriptMesh>(engine, "Mesh", asOBJ_APP_CLASS_ALLINTS);
            RegisterProxy<ScriptMaterial>(engine, "Material", asOBJ_APP_CLASS_ALLINTS);
            const auto method = [&](const char* type, const char* declaration, const asSFuncPtr& function) {
                Check(engine->RegisterObjectMethod(type, declaration, function, asCALL_CDECL_OBJLAST));
            };
            method("Mesh", "bool get_valid() const property", asFUNCTION(MeshValid));
            method("Mesh", "bool opEquals(const Mesh &in) const", asFUNCTION(SameAsset<ScriptMesh>));
            method("Material", "bool get_valid() const property", asFUNCTION(MaterialValid));
            method("Material", "bool opEquals(const Material &in) const", asFUNCTION(SameAsset<ScriptMaterial>));

            method("Material", "float GetFloat(const string &in) const",
                   asFUNCTION((GetParam<MaterialParamType::Float, float>)));
            method("Material", "int GetInt(const string &in) const",
                   asFUNCTION((GetParam<MaterialParamType::Int, int>)));
            method("Material", "vec4 GetVector(const string &in) const", asFUNCTION(GetVectorParam));
            method("Material", "void SetFloat(const string &in, float) const", asFUNCTION(SetFloat));
            method("Material", "void SetInt(const string &in, int) const", asFUNCTION(SetInt));
            method("Material", "void SetVector(const string &in, const vec2 &in) const", asFUNCTION(SetVector<glm::vec2>));
            method("Material", "void SetVector(const string &in, const vec3 &in) const", asFUNCTION(SetVector<glm::vec3>));
            method("Material", "void SetVector(const string &in, const vec4 &in) const", asFUNCTION(SetVector<glm::vec4>));
            method("Material", "bool get_transparent() const property", asFUNCTION(GetTransparent));
            method("Material", "void set_transparent(bool) const property", asFUNCTION(SetTransparent));
        }

        // ---- Debug, Time, Input, Cursor ----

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

        RegisterLightAndCamera(engine);
        RegisterAssets(engine);
        const auto entity = [&](const char* declaration, const asSFuncPtr& function) {
            Check(engine->RegisterObjectMethod("Entity", declaration, function, asCALL_CDECL_OBJLAST));
        };
        entity("const Light &get_light() const property", asFUNCTION(EntityTransform));
        entity("const Camera &get_camera() const property", asFUNCTION(EntityTransform));
        entity("Mesh get_mesh() const property", asFUNCTION(GetMesh));
        entity("void set_mesh(const Mesh &in) const property", asFUNCTION(SetMesh));
        entity("Material get_material() const property", asFUNCTION(GetMaterial));
        entity("void set_material(const Material &in) const property", asFUNCTION(SetMaterial));

        Check(engine->RegisterObjectMethod("Entity", "bool opEquals(const Entity &in) const",
                                           asFUNCTION(EntityEquals), asCALL_CDECL_OBJLAST));

        RegisterPlayApi(engine, state);
        RegisterRunApi(engine);
    }
}
