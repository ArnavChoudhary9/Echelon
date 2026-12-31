#include "Script/ScriptRuntime.hpp"

#include "Asset/AssetManager.hpp"
#include "Asset/Script/ScriptAsset.hpp"
#include "Core/Log.hpp"
#include "ECS/Components.hpp"
#include "Project/Project.hpp"
#include "Scene/Scene.hpp"
#include "Scene/SceneAssets.hpp"

#include <angelscript.h>

#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace Echelon {

    namespace {
        constexpr const char* kCallbacks[][2] = {   // name, declaration
            { "OnStart",       "void OnStart()" },
            { "OnUpdate",      "void OnUpdate(float)" },
            { "OnFixedUpdate", "void OnFixedUpdate()" },
            { "OnDestroy",     "void OnDestroy()" },
        };

        /** @brief Errors name scripts by their path under Assets. */
        std::string ModuleName(const UUID& handle) {
            const fs::path file = AssetManager::Get().GetFilePath(handle);
            if (const auto project = Project::GetActive()) {
                std::error_code ec;
                const fs::path relative = file.lexically_relative(fs::canonical(project->GetAssetsDirectory(), ec));
                if (!relative.empty()) return relative.generic_string();
            }
            return file.filename().generic_string();
        }

        /** @brief Set the public variable @p property from @p field; false if its type or text does not fit. */
        bool Apply(const ScriptField& field, std::string_view type, void* property, Scene& scene) {
            if (!field.Type.empty() && field.Type != type) return false;
            if (type == "string") {
                *static_cast<std::string*>(property) = field.Value;
                return true;
            }
            try {
                if (type == "Entity") {
                    const Entity target = scene.FindEntityByUUID(UUID(field.Value));
                    if (target) *static_cast<ScriptEntity*>(property) = { target.GetScene(), static_cast<entt::entity>(target) };
                    return true;   // a destroyed target reads as invalid
                }
                const YAML::Node value = YAML::Load(field.Value);
                const auto vector = [&](size_t size) {
                    const auto numbers = value.as<std::vector<float>>();
                    if (numbers.size() != size) return false;
                    std::copy(numbers.begin(), numbers.end(), static_cast<float*>(property));
                    return true;
                };
                if      (type == "bool")   *static_cast<bool*>(property)     = value.as<bool>();
                else if (type == "int")    *static_cast<int32_t*>(property)  = value.as<int32_t>();
                else if (type == "uint")   *static_cast<uint32_t*>(property) = value.as<uint32_t>();
                else if (type == "float")  *static_cast<float*>(property)    = value.as<float>();
                else if (type == "double") *static_cast<double*>(property)   = value.as<double>();
                else if (type == "vec2")   return vector(2);
                else if (type == "vec3")   return vector(3);
                else if (type == "vec4")   return vector(4);
                else return false;
                return true;
            } catch (const YAML::Exception&) {
                return false;
            }
        }

        void ApplyFields(asIScriptObject& object, const std::vector<ScriptField>& fields, Scene& scene) {
            asITypeInfo* type = object.GetObjectType();
            for (const ScriptField& field : fields) {
                for (asUINT i = 0; i < type->GetPropertyCount(); ++i) {
                    const char* name = nullptr;
                    int typeId = 0;
                    bool isPrivate = false, isProtected = false;
                    type->GetProperty(i, &name, &typeId, &isPrivate, &isProtected);
                    if (field.Name != name || isPrivate || isProtected) continue;
                    if (!Apply(field, type->GetEngine()->GetTypeDeclaration(typeId), object.GetAddressOfProperty(i), scene))
                        ECHELON_LOG_WARN("[Script] {}: the saved value '{}' does not fit '{}'; the default is used",
                                         type->GetModule()->GetName(), field.Value, field.Name);
                }
            }
        }
    }

    void ScriptRuntime::Started() {
        m_InputOpen = m_CursorReleased = false;
        m_LastMouse.reset();
        m_Elapsed = 0.0;
        const Ref<Scene>& scene = GetScene();
        const Ref<EntityRegistry> registry = scene->GetEntityRegistry().lock();
        std::unordered_map<UUID, asITypeInfo*> classes;   // nullptr: failed, and already reported

        // Collected first: a constructor must not run inside a view of the registry.
        // EnTT iterates newest first: go backwards, so scripts run in the order of the scene file.
        std::vector<std::pair<entt::entity, ScriptSlot>> slots;
        const auto view = registry->view<ScriptComponent>();
        for (auto it = view.rbegin(); it != view.rend(); ++it)
            for (const ScriptSlot& slot : registry->get<ScriptComponent>(*it).Scripts)
                slots.emplace_back(*it, slot);

        for (const auto& [owner, slot] : slots) {
            Entity entity(owner, CreateWeakRef(scene));
            if (!m_Scripts) m_Scripts = CreateScope<ScriptEngine>();

            UUID handle = slot.Script;
            const auto script = ResolveScript(handle, slot.Source);
            if (!script) {
                ECHELON_LOG_ERROR("[Script] '{}' on '{}' can't be loaded; it stays off",
                                  slot.Source, entity.GetComponent<TagComponent>().Tag);
                continue;
            }

            const auto [found, isNew] = classes.try_emplace(handle, nullptr);
            asITypeInfo*& type = found->second;
            if (isNew) {
                const std::string name = ModuleName(handle);
                if (m_Scripts->Build(name, script->Code))
                    type = m_Scripts->FindScriptClass(name, fs::path(name).stem().string());
                if (!type)
                    ECHELON_LOG_ERROR("[Script] {}", m_Scripts->GetError());
                else
                    for (const auto& [method, declaration] : kCallbacks)
                        if (type->GetMethodByName(method) && !type->GetMethodByDecl(declaration))
                            ECHELON_LOG_WARN("[Script] {}: '{}' is not called; declare it as '{}'",
                                             name, method, declaration);
            }
            if (!type) continue;

            Instance instance;
            instance.Owner  = owner;
            instance.Object = m_Scripts->Create(type, entity);
            if (!instance.Object) {
                ECHELON_LOG_ERROR("[Script] {}", m_Scripts->GetError());
                RequestPause();
                continue;
            }
            ApplyFields(*instance.Object, slot.Fields, *scene);
            for (int i = 0; i < CallbackCount; ++i)
                instance.Methods[i] = type->GetMethodByDecl(kCallbacks[i][1]);
            m_Instances.push_back(instance);
        }
    }

    void ScriptRuntime::Run(Instance& instance, Callback callback, const float* dt) {
        asIScriptFunction* method = instance.Methods[callback];
        if (!method || instance.Failed) return;
        const Ref<Scene>& scene = GetScene();
        // The editor can delete entities during Play.
        if (!scene->GetEntityRegistry().lock()->valid(instance.Owner)) return;
        Entity entity(instance.Owner, CreateWeakRef(scene));
        if (m_Scripts->Invoke(instance.Object, method, entity, dt)) return;
        ECHELON_LOG_ERROR("[Script] {} ({} of '{}')", m_Scripts->GetError(), kCallbacks[callback][0],
                          entity.GetComponent<TagComponent>().Tag);
        instance.Failed = true;   // or an endless loop costs its time limit for every fixed step
        RequestPause();
    }

    void ScriptRuntime::SetCursor(CursorMode mode) {
        if (mode == m_Cursor) return;
        m_Cursor = mode;
        m_LastMouse.reset();   // the backend moves the position when the mode changes,
        m_CursorMoved = true;  // but may not show it until the next poll
        Input::SetCursorMode(mode);
    }

    void ScriptRuntime::ApplyCursor() {
        CursorMode mode = CursorMode::Normal;
        if (m_Scripts && m_InputOpen && !IsPaused() && !m_CursorReleased) {
            const ScriptState& state = m_Scripts->GetState();
            mode = state.CursorLocked ? CursorMode::Locked
                 : state.CursorVisible ? CursorMode::Normal : CursorMode::Hidden;
        }
        SetCursor(mode);
    }

    void ScriptRuntime::RefreshInput() {
        const bool open = IsRunning() && m_InputEnabled && Input::IsWindowFocused();
        // Coming back to the window must not take the cursor: that click may be meant for the UI.
        if (IsRunning() && !Input::IsWindowFocused()) m_CursorReleased = true;
        if (!open) m_LastMouse.reset();
        m_InputOpen = open;
        if (m_Scripts) m_Scripts->GetState().Input = open;
        ApplyCursor();
    }

    void ScriptRuntime::PauseChanged() {
        m_LastMouse.reset();
        ApplyCursor();
    }

    void ScriptRuntime::BeginTick() {
        RefreshInput();
        if (m_InputOpen && Input::IsKeyPressed(Key::Escape)) {
            m_CursorReleased = true;
            ApplyCursor();
        }
        if (m_Scripts) {
            glm::vec2 delta(0.0f);
            if (m_InputOpen) {
                const auto [x, y] = Input::GetMousePosition();
                if (m_LastMouse) delta = glm::vec2(x, y) - *m_LastMouse;
                m_LastMouse = glm::vec2(x, y);
                if (std::exchange(m_CursorMoved, false)) m_LastMouse.reset();
            }
            m_Scripts->GetState().MouseDelta = delta;
        }
        for (Instance& instance : m_Instances)
            instance.Failed = false;
        for (Instance& instance : m_Instances) {
            if (instance.Started) continue;
            instance.Started = true;   // once, even if it fails
            Run(instance, OnStart);
        }
    }

    void ScriptRuntime::Update(float dt) {
        m_Elapsed += dt;
        if (m_Scripts) {
            m_Scripts->GetState().DeltaTime = dt;
            m_Scripts->GetState().Time = static_cast<float>(m_Elapsed);
        }
        for (Instance& instance : m_Instances)
            Run(instance, OnUpdate, &dt);
        ApplyCursor();
    }

    void ScriptRuntime::FixedUpdate() {
        if (m_Scripts) m_Scripts->GetState().DeltaTime = kFixedStep;
        for (Instance& instance : m_Instances)
            Run(instance, OnFixedUpdate);
    }

    void ScriptRuntime::Stopping() {
        m_InputOpen = false;
        if (m_Scripts) m_Scripts->GetState().Input = false;
        for (Instance& instance : m_Instances) {
            instance.Failed = false;
            if (instance.Started) Run(instance, OnDestroy);
        }
        for (Instance& instance : m_Instances)
            instance.Object->Release();
        m_Instances.clear();
        m_Scripts.reset();
        SetCursor(CursorMode::Normal);   // after OnDestroy
    }

} // namespace Echelon
