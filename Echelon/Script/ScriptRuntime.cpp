#include "Script/ScriptRuntime.hpp"

#include "Asset/AssetManager.hpp"
#include "Asset/Material/Material.hpp"
#include "Asset/Script/ScriptAsset.hpp"
#include "Core/Log.hpp"
#include "ECS/Components.hpp"
#include "Project/Project.hpp"
#include "Scene/Scene.hpp"
#include "Scene/SceneAssets.hpp"

#include <angelscript.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>

// Dist compiles the log macros out, but script errors must still reach the host.
#ifdef ECHELON_DIST
    #include "Logger/LogBuffer.hpp"
    #include "spdlog/fmt/fmt.h"
    #undef ECHELON_LOG_WARN
    #undef ECHELON_LOG_ERROR
    #define ECHELON_LOG_WARN(...)  ::Echelon::LogBuffer::Get().Push(::Echelon::LogLevel::Warn, "Script", fmt::format(__VA_ARGS__))
    #define ECHELON_LOG_ERROR(...) ::Echelon::LogBuffer::Get().Push(::Echelon::LogLevel::Error, "Script", fmt::format(__VA_ARGS__))
#endif

namespace Echelon {

    namespace {
        constexpr const char* kCallbacks[][2] = {   // name, declaration
            { "OnStart",       "void OnStart()" },
            { "OnUpdate",      "void OnUpdate(float)" },
            { "OnFixedUpdate", "void OnFixedUpdate()" },
            { "OnDestroy",     "void OnDestroy()" },
            { "OnEvent",       "void OnEvent(const string &in, Entity, float)" },
        };

        ScriptEntity Proxy(const Entity& entity) { return { entity.GetScene(), static_cast<entt::entity>(entity) }; }

        void Throw(const std::string& message) { asGetActiveContext()->SetException(message.c_str()); }

        /** @brief Errors name scripts by their path under Assets. */
        std::string ModuleName(const UUID& handle) {
            const std::string source = AssetSource(handle);
            return source.empty() ? AssetManager::Get().GetFilePath(handle).filename().generic_string() : source;
        }

        /** @brief Empty text is no asset. Else a handle, or a source; false if it is not a T of this project. */
        template<typename T>
        bool ApplyAsset(const std::string& text, UUID& handle) {
            if (text.empty()) {
                handle = UUID::Null();
                return true;
            }
            auto& assets = AssetManager::Get();
            UUID found(text);
            if (found.IsNull()) found = assets.GetHandle(text, false);
            // Loads it here, not inside a callback's time limit.
            if (!assets.GetAssetAs<T>(found)) return false;
            handle = found;
            return true;
        }

        /** @brief Set the public variable @p property from @p field; false if its type or text does not fit. */
        bool Apply(const ScriptField& field, std::string_view type, void* property, Scene& scene) {
            if (!field.Type.empty() && field.Type != type) return false;
            if (type == "string") {
                *static_cast<std::string*>(property) = field.Value;
                return true;
            }
            if (type == "Mesh") return ApplyAsset<Mesh>(field.Value, static_cast<ScriptMesh*>(property)->Handle);
            if (type == "Material")
                return ApplyAsset<Material>(field.Value, static_cast<ScriptMaterial*>(property)->Handle);
            try {
                if (type == "Entity") {
                    const Entity target = scene.FindEntityByUUID(UUID(field.Value));
                    *static_cast<ScriptEntity*>(property) = target ? Proxy(target) : ScriptEntity{};
                    return true;   // a missing target reads as invalid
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

        /** @brief The text Apply reads back; false for a type that is not saved. */
        bool ToText(std::string_view type, const void* property, const EntityRegistry& registry, std::string& text) {
            const auto scalar = [](auto value) { return YAML::Dump(YAML::Node(value)); };
            const auto vector = [&](int size) {
                text = "[";
                for (int i = 0; i < size; ++i)
                    text += (i ? ", " : "") + scalar(static_cast<const float*>(property)[i]);
                text += "]";
                return true;
            };
            if (type == "vec2") return vector(2);
            if (type == "vec3") return vector(3);
            if (type == "vec4") return vector(4);
            if      (type == "string") text = *static_cast<const std::string*>(property);
            else if (type == "bool")   text = scalar(*static_cast<const bool*>(property));
            else if (type == "int")    text = scalar(*static_cast<const int32_t*>(property));
            else if (type == "uint")   text = scalar(*static_cast<const uint32_t*>(property));
            else if (type == "float")  text = scalar(*static_cast<const float*>(property));
            else if (type == "double") text = scalar(*static_cast<const double*>(property));
            else if (type == "Mesh" || type == "Material") {
                const UUID& handle = type == "Mesh" ? static_cast<const ScriptMesh*>(property)->Handle
                                                    : static_cast<const ScriptMaterial*>(property)->Handle;
                text = handle.IsNull() ? std::string() : handle.ToString();
            }
            else if (type == "Entity") {
                const ScriptEntity& target = *static_cast<const ScriptEntity*>(property);
                const bool alive = !target.Owner.expired() && registry.valid(target.Handle);
                text = alive ? registry.get<IDComponent>(target.Handle).ID.ToString() : std::string();
            }
            else return false;
            return true;
        }

        std::vector<ScriptField> PublicFields(asIScriptObject& object, const EntityRegistry& registry) {
            std::vector<ScriptField> fields;
            asITypeInfo* type = object.GetObjectType();
            for (asUINT i = 0; i < type->GetPropertyCount(); ++i) {
                const char* name = nullptr;
                int typeId = 0;
                bool isPrivate = false, isProtected = false;
                type->GetProperty(i, &name, &typeId, &isPrivate, &isProtected);
                if (isPrivate || isProtected) continue;
                const std::string declared = type->GetEngine()->GetTypeDeclaration(typeId);
                std::string value;
                if (ToText(declared, object.GetAddressOfProperty(i), registry, value))
                    fields.push_back({ name, declared, value });
            }
            return fields;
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

    ScriptDefaults ReadScriptDefaults(const std::string& name, const std::string& code) {
        ScriptDefaults result;
        // Not the user's entity: a constructor may write to `entity`.
        const Ref<Scene> scratch = CreateRef<Scene>("Defaults");
        const Entity self = scratch->AddEntity("Defaults");
        ScriptEngine scripts;
        asITypeInfo* type = scripts.Build(name, code)
            ? scripts.FindScriptClass(name, fs::path(name).stem().string()) : nullptr;
        asIScriptObject* object = type ? scripts.Create(type, self) : nullptr;
        if (!object) {
            result.Error = scripts.GetError();
            return result;
        }
        result.Fields = PublicFields(*object, *scratch->GetEntityRegistry().lock());
        object->Release();
        for (ScriptField& field : result.Fields)
            if (field.Type == "Entity") field.Value.clear();   // the scratch entity means nothing
        return result;
    }

    void ScriptRuntime::Started() {
        m_InputOpen = m_CursorReleased = false;
        m_LastMouse.reset();
        m_Elapsed = 0.0;
        m_TickClones = m_TickEvents = 0;
        const Ref<EntityRegistry> registry = GetScene()->GetEntityRegistry().lock();

        // EnTT iterates newest first: go backwards, so scripts run in the order of the scene file.
        const auto view = registry->view<ScriptComponent>();
        Instantiate({ view.rbegin(), view.rend() });
    }

    void ScriptRuntime::Instantiate(const std::vector<entt::entity>& entities) {
        const Ref<EntityRegistry> registry = GetScene()->GetEntityRegistry().lock();
        // Collected first: a constructor must not run inside a view of the registry.
        std::vector<std::pair<entt::entity, size_t>> slots;
        for (const entt::entity owner : entities) {
            if (!registry->valid(owner) || !registry->all_of<ScriptComponent>(owner)) continue;
            for (size_t i = 0; i < registry->get<ScriptComponent>(owner).Scripts.size(); ++i)
                slots.emplace_back(owner, i);
        }
        for (const auto& [owner, slot] : slots)
            Add(owner, slot);
    }

    void ScriptRuntime::Add(entt::entity owner, size_t index) {
        Entity entity(owner, CreateWeakRef(GetScene()));
        const ScriptSlot slot = entity.GetComponent<ScriptComponent>().Scripts[index];
        if (!m_Scripts) {
            m_Scripts = CreateScope<ScriptEngine>();
            m_Scripts->GetState().Host = this;
        }

        UUID handle = slot.Script;
        const auto script = ResolveScript(handle, slot.Source);
        if (!script) {
            ECHELON_LOG_ERROR("[Script] '{}' on '{}' can't be loaded; it stays off",
                              slot.Source, entity.GetComponent<TagComponent>().Tag);
            return;
        }

        const auto [found, isNew] = m_Classes.try_emplace(handle);
        Class& cls = found->second;
        if (isNew) {
            cls.Seen = script->Code;
            cls.Type = Compile(ModuleName(handle), script->Code);
            if (cls.Type) cls.Running = script->Code;
        }

        asIScriptObject* object = cls.Type ? Construct(cls.Type, owner, slot.Fields) : nullptr;
        if (!object) {
            if (cls.Type) PauseOnError();
            m_Missing.push_back({ owner, index, handle });
            return;
        }
        Instance instance;
        instance.Owner  = owner;
        instance.Slot   = index;
        instance.Script = handle;
        Bind(instance, object);
        m_Instances.push_back(std::move(instance));
    }

    asITypeInfo* ScriptRuntime::Compile(const std::string& name, const std::string& code) {
        asITypeInfo* type = m_Scripts->Build(name, code)
            ? m_Scripts->FindScriptClass(name, fs::path(name).stem().string()) : nullptr;
        if (!type) {
            ECHELON_LOG_ERROR("[Script] {}", m_Scripts->GetError());
            return nullptr;
        }
        for (const auto& [method, declaration] : kCallbacks)
            if (type->GetMethodByName(method) && !type->GetMethodByDecl(declaration))
                ECHELON_LOG_WARN("[Script] {}: '{}' is not called; declare it as '{}'", name, method, declaration);
        return type;
    }

    asIScriptObject* ScriptRuntime::Construct(asITypeInfo* type, entt::entity owner,
                                              const std::vector<ScriptField>& fields) {
        asIScriptObject* object = m_Scripts->Create(type, Entity(owner, CreateWeakRef(GetScene())));
        if (!object) ECHELON_LOG_ERROR("[Script] {}", m_Scripts->GetError());
        else         ApplyFields(*object, fields, *GetScene());
        return object;
    }

    void ScriptRuntime::Bind(Instance& instance, asIScriptObject* object) {
        instance.Object = object;
        for (int i = 0; i < CallbackCount; ++i)
            instance.Methods[i] = object->GetObjectType()->GetMethodByDecl(kCallbacks[i][1]);
    }

    // ---- Hot reload ----

    void ScriptRuntime::BetweenTicks() {
        // Listed first: a reload may add to m_Classes.
        std::vector<UUID> changed;
        for (auto& [handle, cls] : m_Classes) {
            const auto script = AssetManager::Get().GetAssetAs<ScriptAsset>(handle);
            if (!script || script->Code == cls.Seen) continue;
            cls.Seen = script->Code;
            if (!cls.Type || cls.Seen != cls.Running) changed.push_back(handle);
        }
        for (const UUID& handle : changed)
            Reload(handle);
    }

    void ScriptRuntime::Reload(const UUID& handle) {
        const Ref<EntityRegistry> registry = GetScene()->GetEntityRegistry().lock();
        ReleaseDead();   // the editor may have deleted entities
        Class& cls = m_Classes.at(handle);

        // Set aside under another name, so that Build does not replace it.
        asIScriptModule* previous = cls.Type ? cls.Type->GetModule() : nullptr;
        const std::string name = previous ? std::string(previous->GetName()) : ModuleName(handle);
        if (previous) previous->SetName((name + " (previous)").c_str());
        asITypeInfo* type = Compile(name, cls.Seen);

        // Every new object, or none.
        std::vector<std::pair<Instance*, asIScriptObject*>> fresh;
        bool failed = !type;
        for (Instance& instance : m_Instances) {
            if (failed || instance.Script != handle) continue;
            StoreFields(instance.Owner);
            const auto* component = registry->try_get<ScriptComponent>(instance.Owner);
            asIScriptObject* object = Construct(type, instance.Owner,
                component && instance.Slot < component->Scripts.size()
                    ? component->Scripts[instance.Slot].Fields : PublicFields(*instance.Object, *registry));
            if (object) fresh.emplace_back(&instance, object);
            else failed = true;
        }

        if (failed) {
            for (const auto& [instance, object] : fresh)
                object->Release();
            if (asIScriptModule* module = m_Scripts->GetNative()->GetModule(name.c_str()))
                m_Scripts->Discard(*module);
            if (previous) {
                previous->SetName(name.c_str());
                ECHELON_LOG_WARN("[Script] {}: the old code keeps running", name);
            }
            return;
        }

        for (const auto& [instance, object] : fresh) {
            instance->Object->Release();
            Bind(*instance, object);
            instance->Failed = false;
        }
        if (previous) m_Scripts->Discard(*previous);
        cls.Type    = type;
        cls.Running = cls.Seen;

        // Those that had no object get one; OnStart runs at the next Tick.
        std::vector<Missing> retry;
        std::erase_if(m_Missing, [&](const Missing& missing) {
            if (missing.Script != handle) return false;
            retry.push_back(missing);
            return true;
        });
        for (const Missing& missing : retry) {
            const auto* component = registry->valid(missing.Owner)
                ? registry->try_get<ScriptComponent>(missing.Owner) : nullptr;
            if (component && missing.Slot < component->Scripts.size())
                Add(missing.Owner, missing.Slot);
        }
    }

    void ScriptRuntime::Run(Instance& instance, asIScriptFunction* method, const char* name,
                            const std::function<void(asIScriptContext&)>& arguments) {
        if (!method || instance.Failed) return;
        const Ref<Scene>& scene = GetScene();
        // The editor can delete entities during Play.
        if (!scene->GetEntityRegistry().lock()->valid(instance.Owner)) return;
        Entity entity(instance.Owner, CreateWeakRef(scene));
        m_Current = &instance;
        const bool finished = m_Scripts->Invoke(instance.Object, method, entity, arguments);
        m_Current = nullptr;
        if (finished) return;
        ECHELON_LOG_ERROR("[Script] {} ({} of '{}')", m_Scripts->GetError(), name,
                          entity.GetComponent<TagComponent>().Tag);
        instance.Failed = true;   // or an endless loop costs its time limit for every fixed step
        PauseOnError();
    }

    void ScriptRuntime::Run(Instance& instance, Callback callback,
                            const std::function<void(asIScriptContext&)>& arguments) {
        Run(instance, instance.Methods[callback], kCallbacks[callback][0], arguments);
    }

    // ---- What scripts ask for ----

    ScriptEntity ScriptRuntime::Clone(const ScriptEntity& source) {
        if (!m_Current) { Throw("Clone works only in a callback"); return {}; }
        const Ref<Scene>& scene = GetScene();
        const Ref<EntityRegistry> registry = scene->GetEntityRegistry().lock();
        if (source.Owner.expired() || !registry->valid(source.Handle)) {
            Throw("Clone of an entity that no longer exists");
            return {};
        }
        Entity original(source.Handle, CreateWeakRef(scene));
        const std::vector<Entity> tree = scene->GetSubtree(original);
        if (m_TickClones + tree.size() > kMaxClonesPerTick ||
            registry->view<IDComponent>().size() + tree.size() > kMaxEntities) {
            Throw("Too many clones: the limit is " + std::to_string(kMaxClonesPerTick) + " entities a tick and " +
                  std::to_string(kMaxEntities) + " in the scene");
            return {};
        }
        m_TickClones += tree.size();

        // The copy takes the values the scripts have now, not the saved ones.
        for (const Entity& entity : tree)
            StoreFields(entity);
        const std::vector<Entity> copies = scene->CloneSubtree(tree);
        m_Cloned.insert(m_Cloned.end(), copies.begin(), copies.end());
        return Proxy(copies.front());
    }

    void ScriptRuntime::StoreFields(entt::entity owner) {
        const Ref<EntityRegistry> registry = GetScene()->GetEntityRegistry().lock();
        for (const Instance& instance : m_Instances) {
            if (instance.Owner != owner) continue;
            auto* component = registry->try_get<ScriptComponent>(owner);
            if (!component || instance.Slot >= component->Scripts.size()) continue;
            std::vector<ScriptField>& fields = component->Scripts[instance.Slot].Fields;

            for (ScriptField& value : PublicFields(*instance.Object, *registry)) {
                const auto found = std::find_if(fields.begin(), fields.end(),
                                                [&](const ScriptField& field) { return field.Name == value.Name; });
                if (found != fields.end()) *found = std::move(value);
                else fields.push_back(std::move(value));
            }
        }
    }

    void ScriptRuntime::Destroy(const ScriptEntity& entity) {
        if (!m_Current) { Throw("Destroy works only in a callback"); return; }
        if (!entity.Owner.expired() && GetScene()->GetEntityRegistry().lock()->valid(entity.Handle))
            m_Destroyed.push_back(entity.Handle);   // the same one twice is skipped at the flush
    }

    ScriptEntity ScriptRuntime::Find(const std::string& name) {
        const Ref<Scene>& scene = GetScene();
        // The oldest of that name, so an original is found before its clones.
        entt::entity found = entt::null;
        uint64_t oldest = UINT64_MAX;
        for (auto&& [entity, tag, order] : scene->GetEntityRegistry().lock()->view<TagComponent, CreationOrderComponent>().each())
            if (order.Index < oldest && tag.Tag == name) {
                found = entity;
                oldest = order.Index;
            }
        return found == entt::null ? ScriptEntity{} : Proxy(Entity(found, CreateWeakRef(scene)));
    }

    void ScriptRuntime::SendEvent(const std::string& name, float value) {
        if (!m_Current) { Throw("SendEvent works only in a callback"); return; }
        if (m_TickEvents >= kMaxEventsPerTick) {
            Throw("Too many events: the limit is " + std::to_string(kMaxEventsPerTick) + " a tick");
            return;
        }
        ++m_TickEvents;
        m_Events.push_back({ name, m_Current->Owner, value });
    }

    void ScriptRuntime::Invoke(const std::string& method, float delay, float interval) {
        if (!m_Current) { Throw("Invoke works only in a callback"); return; }
        asITypeInfo* type = m_Current->Object->GetObjectType();
        if (!type->GetMethodByDecl(("void " + method + "()").c_str())) {
            Throw("Invoke: there is no method 'void " + method + "()'");
            return;
        }
        if (!(delay >= 0.0f) || !std::isfinite(delay)) { Throw("A delay must be 0 or more"); return; }
        if (m_Current->Timers.size() >= kMaxTimers) {
            Throw("Too many timers: the limit is " + std::to_string(kMaxTimers) + " for a script");
            return;
        }
        m_Current->Timers.push_back({ ++m_NextTimer, method, m_Elapsed + delay, interval });
    }

    void ScriptRuntime::CancelInvoke(const std::string* method) {
        if (!m_Current) return;
        std::erase_if(m_Current->Timers, [&](const Timer& timer) { return !method || timer.Method == *method; });
    }

    bool ScriptRuntime::BeforeMaterialWrite(const Ref<Material>& material, const UUID& handle) {
        if (!m_Current) { Throw("A material can be changed only in a callback"); return false; }
        if (m_MaterialHook) m_MaterialHook(material, handle, AssetSource(handle));
        return true;
    }

    // ---- The fixed points where it happens ----

    void ScriptRuntime::RunTimers() {
        // Listed first: a timer that a callback adds waits for the next Tick, one it cancels does not run.
        std::vector<std::pair<size_t, uint64_t>> due;
        for (size_t i = 0; i < m_Instances.size(); ++i)
            for (const Timer& timer : m_Instances[i].Timers)
                if (timer.Due <= m_Elapsed + 1e-6) due.emplace_back(i, timer.Id);

        for (const auto& [index, id] : due) {
            Instance& instance = m_Instances[index];
            const auto timer = std::find_if(instance.Timers.begin(), instance.Timers.end(),
                                            [id = id](const Timer& t) { return t.Id == id; });
            if (timer == instance.Timers.end() || instance.Failed) continue;
            const std::string method = timer->Method;
            if (timer->Interval < 0.0f)
                instance.Timers.erase(timer);
            else   // at most once a Tick: what an interval shorter than a frame misses is dropped
                timer->Due = std::max(timer->Due + timer->Interval, m_Elapsed);
            asITypeInfo* type = instance.Object->GetObjectType();
            Run(instance, type->GetMethodByDecl(("void " + method + "()").c_str()), method.c_str());
        }
    }

    void ScriptRuntime::DeliverEvents() {
        const std::vector<Event> events = std::exchange(m_Events, {});   // what OnEvent sends waits
        const Ref<Scene>& scene = GetScene();
        size_t calls = 0;
        for (const Event& event : events) {
            ScriptEntity sender{ Proxy(Entity(event.Sender, CreateWeakRef(scene))) };
            std::string name = event.Name;
            for (Instance& instance : m_Instances) {
                if (!instance.Methods[OnEvent]) continue;
                if (++calls > kMaxEventCalls) {
                    if (!m_SwitchOffFailed || !std::exchange(m_FloodLogged, true))
                        ECHELON_LOG_ERROR("[Script] Too many event calls in one tick ({} events, limit {}); the rest "
                                          "are dropped", events.size(), kMaxEventCalls);
                    PauseOnError();
                    return;
                }
                Run(instance, OnEvent, [&](asIScriptContext& context) {
                    context.SetArgAddress(0, &name);
                    context.SetArgObject(1, &sender);
                    context.SetArgFloat(2, event.Value);
                });
            }
        }
    }

    void ScriptRuntime::DestroyPending() {
        if (m_Destroyed.empty()) return;
        const std::vector<entt::entity> roots = std::exchange(m_Destroyed, {});   // OnDestroy's wait
        const Ref<Scene>& scene = GetScene();
        const Ref<EntityRegistry> registry = scene->GetEntityRegistry().lock();

        std::unordered_set<entt::entity> dying;
        for (const entt::entity root : roots)
            if (registry->valid(root) && !dying.count(root))   // once, however often it was asked
                for (const Entity& entity : scene->GetSubtree(Entity(root, CreateWeakRef(scene))))
                    dying.insert(entity);
        for (Instance& instance : m_Instances) {
            if (!instance.Started || !dying.count(instance.Owner)) continue;
            if (!m_SwitchOffFailed) instance.Failed = false;
            Run(instance, OnDestroy);
        }
        for (const entt::entity root : roots)
            if (registry->valid(root))
                scene->DestroyEntity(Entity(root, CreateWeakRef(scene)));
        ReleaseDead();
    }

    void ScriptRuntime::ReleaseDead() {
        const Ref<EntityRegistry> registry = GetScene()->GetEntityRegistry().lock();
        std::erase_if(m_Instances, [&](const Instance& instance) {
            if (registry->valid(instance.Owner)) return false;
            instance.Object->Release();
            return true;
        });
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
        m_TickClones = m_TickEvents = 0;
        ReleaseDead();   // the editor can delete entities too
        Instantiate(std::exchange(m_Cloned, {}));
        for (Instance& instance : m_Instances)
            if (!m_SwitchOffFailed) instance.Failed = false;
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
        RunTimers();
        for (Instance& instance : m_Instances)
            Run(instance, OnUpdate, [dt](asIScriptContext& context) { context.SetArgFloat(0, dt); });
        DeliverEvents();
        DestroyPending();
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
        m_TickClones = m_TickEvents = 0;   // OnDestroy's own calls work; what they queue is dropped below
        for (Instance& instance : m_Instances) {
            if (!m_SwitchOffFailed) instance.Failed = false;
            if (instance.Started) Run(instance, OnDestroy);
        }
        for (Instance& instance : m_Instances)
            instance.Object->Release();
        m_Instances.clear();
        m_Classes.clear();
        m_Missing.clear();
        m_FloodLogged = false;
        m_Cloned.clear();
        m_Destroyed.clear();
        m_Events.clear();
        m_Scripts.reset();
        SetCursor(CursorMode::Normal);   // after OnDestroy
    }

} // namespace Echelon
