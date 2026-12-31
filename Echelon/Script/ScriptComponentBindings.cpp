#include "BindingUtils.hpp"

#include "Asset/AssetManager.hpp"
#include "Asset/Material/Material.hpp"
#include "Asset/Material/MaterialTemplate.hpp"
#include "ECS/Components.hpp"
#include "Scene/SceneAssets.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <type_traits>

// What scripts reach through an entity besides its transform: light, camera, mesh and material.
namespace Echelon {
    namespace {
        // ---- Light and Camera: proxies of the entity's component ----
        /** @brief The component, or a script exception and a spare one that ends unused. */
        template<typename C>
        C& Component(const ScriptEntity& entity) {
            if (C* component = FindComponent<C>(entity)) return *component;
            ThrowInScript(std::is_same_v<C, LightComponent> ? "The entity has no light" : "The entity has no camera");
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
            Method(engine, type, valueType + " get_" + name + "() const property", get);
            const std::string parameter = valueType == "vec3 &" ? "const vec3 &in" : valueType;
            Method(engine, type, "void set_" + name + "(" + parameter + ") const property", set);
        }

        template<float LightComponent::* Member, int Max>
        void LightNumber(asIScriptEngine* engine, const char* name) {
            Property(engine, "Light", "float", name, asFUNCTION((GetLight<float, Member>)),
                     asFUNCTION((SetLightNumber<Member, Max>)));
        }

        void RegisterLightAndCamera(asIScriptEngine* engine) {
            // Not constructible: `parseFloat("1", Light().intensity)`, a number of a temporary as an `&out`
            // argument, trips an assertion in AngelScript's compiler (see RefusesSource).
            RegisterProxy(engine, "Light", 0, false);
            RegisterProxy(engine, "Camera", 0, false);

            Property(engine, "Light", "vec3 &", "color", asFUNCTION(GetLightColor), asFUNCTION(SetLightColor));
            LightNumber<&LightComponent::Intensity, 1000>(engine, "intensity");
            LightNumber<&LightComponent::Range, 10000>(engine, "range");
            LightNumber<&LightComponent::InnerAngle, 89>(engine, "innerAngle");
            LightNumber<&LightComponent::OuterAngle, 89>(engine, "outerAngle");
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

            Method(engine, "Light", "bool get_valid() const property", asFUNCTION(Has<LightComponent>));
            Method(engine, "Camera", "bool get_valid() const property", asFUNCTION(Has<CameraComponent>));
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

        /** @brief Usable(), or a script exception. */
        Ref<Material> Required(const ScriptMaterial& self) {
            Ref<Material> material = Usable(self.Handle);
            if (!material) ThrowInScript("The material is not valid");
            return material;
        }

        /** @brief The value of parameter @p name, its own or the template's; an exception and null if none. */
        const MaterialParam* Read(const ScriptMaterial& self, const std::string& name) {
            const Ref<Material> material = Required(self);
            if (!material) return nullptr;
            const MaterialParam* param = material->Resolve(name);
            if (!param) ThrowInScript("The material has no parameter '" + name + "'");
            return param;
        }
        void WrongType(const std::string& name, MaterialParamType type) {
            ThrowInScript("Material parameter '" + name + "' is of type " + MaterialParamTypeToString(type));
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
            const Ref<Material> material = Required(self);
            if (!material) return;
            ScriptHost* host = Host();
            if (!host || !host->BeforeMaterialWrite(material, self.Handle)) return;
            change(*material);
            material->Invalidate();
        }

        void SetParam(const ScriptMaterial& self, const std::string& name, const MaterialParam& value) {
            const Ref<Material> material = Required(self);
            if (!material) return;
            // The template's type decides how many bytes are packed.
            const auto shader = material->GetTemplate();
            const auto* declared = shader ? shader->FindParam(name) : nullptr;
            if (!declared) ThrowInScript("The material has no parameter '" + name + "'");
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
            const Ref<Material> material = Required(self);
            return material && material->Transparent;
        }
        void SetTransparent(bool value, const ScriptMaterial& self) {
            Write(self, [value](Material& material) { material.Transparent = value; });
        }

        // ---- entity.mesh and entity.material ----
        ScriptMesh GetMesh(const ScriptEntity& entity) {
            ScriptMesh mesh;
            if (!FindTransform(entity)) { ThrowInScript("Mesh of an entity that no longer exists"); return mesh; }
            if (const auto* component = FindComponent<MeshComponent>(entity)) {
                UUID handle = component->MeshHandle;
                if ((!handle.IsNull() || !component->MeshSource.empty()) && ResolveMesh(handle, component->MeshSource))
                    mesh.Handle = handle;
            }
            return mesh;
        }
        ScriptMaterial GetMaterial(const ScriptEntity& entity) {
            ScriptMaterial material;
            if (!FindTransform(entity)) { ThrowInScript("Material of an entity that no longer exists"); return material; }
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
            if (!component) ThrowInScript("The entity has no mesh component");
            else if (!MeshValid(mesh)) ThrowInScript("The mesh is not valid");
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
            if (!component) ThrowInScript("The entity has no material component");
            else if (!MaterialValid(material)) ThrowInScript("The material is not valid");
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
            Method(engine, "Mesh", "bool get_valid() const property", asFUNCTION(MeshValid));
            Method(engine, "Mesh", "bool opEquals(const Mesh &in) const", asFUNCTION(SameAsset<ScriptMesh>));
            Method(engine, "Material", "bool get_valid() const property", asFUNCTION(MaterialValid));
            Method(engine, "Material", "bool opEquals(const Material &in) const", asFUNCTION(SameAsset<ScriptMaterial>));

            Method(engine, "Material", "float GetFloat(const string &in) const",
                   asFUNCTION((GetParam<MaterialParamType::Float, float>)));
            Method(engine, "Material", "int GetInt(const string &in) const",
                   asFUNCTION((GetParam<MaterialParamType::Int, int>)));
            Method(engine, "Material", "vec4 GetVector(const string &in) const", asFUNCTION(GetVectorParam));
            Method(engine, "Material", "void SetFloat(const string &in, float) const", asFUNCTION(SetFloat));
            Method(engine, "Material", "void SetInt(const string &in, int) const", asFUNCTION(SetInt));
            Method(engine, "Material", "void SetVector(const string &in, const vec2 &in) const", asFUNCTION(SetVector<glm::vec2>));
            Method(engine, "Material", "void SetVector(const string &in, const vec3 &in) const", asFUNCTION(SetVector<glm::vec3>));
            Method(engine, "Material", "void SetVector(const string &in, const vec4 &in) const", asFUNCTION(SetVector<glm::vec4>));
            Method(engine, "Material", "bool get_transparent() const property", asFUNCTION(GetTransparent));
            Method(engine, "Material", "void set_transparent(bool) const property", asFUNCTION(SetTransparent));
        }
    }

    void RegisterComponentBindings(asIScriptEngine* engine) {
        RegisterLightAndCamera(engine);
        RegisterAssets(engine);
        Method(engine, "Entity", "const Light &get_light() const property", asFUNCTION(EntityTransform));
        Method(engine, "Entity", "const Camera &get_camera() const property", asFUNCTION(EntityTransform));
        Method(engine, "Entity", "Mesh get_mesh() const property", asFUNCTION(GetMesh));
        Method(engine, "Entity", "void set_mesh(const Mesh &in) const property", asFUNCTION(SetMesh));
        Method(engine, "Entity", "Material get_material() const property", asFUNCTION(GetMaterial));
        Method(engine, "Entity", "void set_material(const Material &in) const property", asFUNCTION(SetMaterial));
    }
}
