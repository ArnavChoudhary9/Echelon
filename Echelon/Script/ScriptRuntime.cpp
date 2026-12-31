#include "Script/ScriptRuntime.hpp"

#include "Asset/AssetManager.hpp"
#include "Asset/Input/InputActionsAsset.hpp"
#include "Asset/Script/ScriptAsset.hpp"
#include "ECS/Components.hpp"
#include "Project/Project.hpp"
#include "Scene/Scene.hpp"
#include "Scene/SceneAssets.hpp"
#include "Script/ScriptBindings.hpp"
#include "Script/ScriptFields.hpp"
#include "Script/ScriptLog.hpp"

#include <angelscript.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <unordered_set>
#include <utility>

namespace Echelon {

    namespace {
        constexpr const char* kCallbacks[][2] = {   // name, declaration
            { "OnStart",       "void OnStart()" },
            { "OnUpdate",      "void OnUpdate(float)" },
            { "OnFixedUpdate", "void OnFixedUpdate()" },
            { "OnDestroy",     "void OnDestroy()" },
            { "OnEvent",       "void OnEvent(const string &in, Entity, float)" },
        };

        /** @brief Errors name scripts by their path under Assets. */
        std::string ModuleName(const UUID& handle) {
            const std::string source = AssetSource(handle);
            return source.empty() ? AssetManager::Get().GetFilePath(handle).filename().generic_string() : source;
        }

        /** @brief Compile @p code and pick the class to run; nullptr with @p scripts.GetError(). */
        asITypeInfo* BuildClass(ScriptEngine& scripts, const std::string& name, const std::string& code) {
            return scripts.Build(name, code) ? scripts.FindScriptClass(name, fs::path(name).stem().string()) : nullptr;
        }

        /** @brief The method `void name()`, as timers call; nullptr without one. */
        asIScriptFunction* VoidMethod(const asIScriptObject& object, const std::string& name) {
            return object.GetObjectType()->GetMethodByDecl(("void " + name + "()").c_str());
        }

    }

    ScriptDefaults ReadScriptDefaults(const std::string& name, const std::string& code) {
        ScriptDefaults result;
        // Not the user's entity: a constructor may write to `entity`.
        const Ref<Scene> scratch = CreateRef<Scene>("Defaults");
        const Entity self = scratch->AddEntity("Defaults");
        ScriptEngine scripts;
        asITypeInfo* type = BuildClass(scripts, name, code);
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

    Ref<EntityRegistry> ScriptRuntime::Registry() const { return GetScene()->GetEntityRegistry().lock(); }

    Entity ScriptRuntime::Wrap(entt::entity handle) const { return Entity(handle, CreateWeakRef(GetScene())); }

    ScriptSlot* ScriptRuntime::FindSlot(entt::entity owner, size_t slot) const {
        const Ref<EntityRegistry> registry = Registry();
        auto* component = registry->valid(owner) ? registry->try_get<ScriptComponent>(owner) : nullptr;
        return component && slot < component->Scripts.size() ? &component->Scripts[slot] : nullptr;
    }

    void ScriptRuntime::Started() {
        m_InputOpen = m_CursorReleased = false;
        m_Input.SetOpen(false);   // what was pressed to start the run is not the game's
        m_Input.Discard();
        m_Elapsed = 0.0;
        m_TickClones = m_TickEvents = 0;
        m_ActionsFile = UUID::Null();   // another project may be open
        m_ActionsRefused = false;
        m_Actions.SetActions({});
        m_Actions.Reset();
        LoadActions();   // before the constructors

        // EnTT iterates newest first: go backwards, so scripts run in the order of the scene file.
        const Ref<EntityRegistry> registry = Registry();
        const auto view = registry->view<ScriptComponent>();
        Instantiate({ view.rbegin(), view.rend() });
    }

    void ScriptRuntime::Instantiate(const std::vector<entt::entity>& entities) {
        const Ref<EntityRegistry> registry = Registry();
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
        Entity entity = Wrap(owner);
        const ScriptSlot slot = entity.GetComponent<ScriptComponent>().Scripts[index];
        if (!m_Scripts) {
            m_Scripts = CreateScope<ScriptEngine>();
            m_Scripts->GetState().Host = this;
            m_Scripts->GetState().Actions = &m_Actions;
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
        asITypeInfo* type = BuildClass(*m_Scripts, name, code);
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
        asIScriptObject* object = m_Scripts->Create(type, Wrap(owner));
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

    void ScriptRuntime::LoadActions() {
        const auto project = Project::GetActive();
        std::error_code ec;
        // Looked for until it is there: it can be created during Play.
        if (m_ActionsFile.IsNull() && project &&
            fs::exists(fs::symlink_status(project->GetAssetsDirectory() / kInputFile, ec))) {
            // A file that is refused (a link out of the project, a folder) is reported once, not every tick.
            m_ActionsFile = AssetManager::Get().GetHandle(kInputFile, !m_ActionsRefused);
            m_ActionsRefused = m_ActionsFile.IsNull();
        }
        // A file that stops being readable stays loaded as it was.
        if (const auto input = AssetManager::Get().GetAssetAs<InputActionsAsset>(m_ActionsFile))
            m_Actions.SetActions(input->Actions);
    }

    void ScriptRuntime::BetweenTicks() {
        LoadActions();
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
            const ScriptSlot* slot = FindSlot(instance.Owner, instance.Slot);
            asIScriptObject* object = Construct(type, instance.Owner,
                slot ? slot->Fields : PublicFields(*instance.Object, *Registry()));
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

        RetryMissing(handle);
    }

    void ScriptRuntime::RetryMissing(const UUID& script) {
        // Taken out first: Add puts back the ones that still fail. OnStart runs at the next Tick.
        std::vector<Missing> retry;
        std::erase_if(m_Missing, [&](const Missing& missing) {
            if (missing.Script != script) return false;
            retry.push_back(missing);
            return true;
        });
        for (const Missing& missing : retry)
            if (FindSlot(missing.Owner, missing.Slot))
                Add(missing.Owner, missing.Slot);
    }

    void ScriptRuntime::Run(Instance& instance, asIScriptFunction* method, const char* name,
                            const std::function<void(asIScriptContext&)>& arguments) {
        if (!method || instance.Failed) return;
        // The editor can delete entities during Play.
        if (!Registry()->valid(instance.Owner)) return;
        Entity entity = Wrap(instance.Owner);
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
        if (!m_Current) { ThrowInScript("Clone works only in a callback"); return {}; }
        const Ref<Scene>& scene = GetScene();
        const Ref<EntityRegistry> registry = Registry();
        if (source.Owner.expired() || !registry->valid(source.Handle)) {
            ThrowInScript("Clone of an entity that no longer exists");
            return {};
        }
        const std::vector<Entity> tree = scene->GetSubtree(Wrap(source.Handle));
        if (m_TickClones + tree.size() > kMaxClonesPerTick ||
            registry->view<IDComponent>().size() + tree.size() > kMaxEntities) {
            ThrowInScript("Too many clones: the limit is " + std::to_string(kMaxClonesPerTick) + " entities a tick and " +
                  std::to_string(kMaxEntities) + " in the scene");
            return {};
        }
        m_TickClones += tree.size();

        // The copy takes the values the scripts have now, not the saved ones.
        for (const Entity& entity : tree)
            StoreFields(entity);
        const std::vector<Entity> copies = scene->CloneSubtree(tree);
        m_Cloned.insert(m_Cloned.end(), copies.begin(), copies.end());
        return ToScriptEntity(copies.front());
    }

    void ScriptRuntime::StoreFields(entt::entity owner) {
        const Ref<EntityRegistry> registry = Registry();
        for (const Instance& instance : m_Instances) {
            if (instance.Owner != owner) continue;
            ScriptSlot* slot = FindSlot(owner, instance.Slot);
            if (!slot) continue;
            std::vector<ScriptField>& fields = slot->Fields;

            for (ScriptField& value : PublicFields(*instance.Object, *registry)) {
                const auto found = std::find_if(fields.begin(), fields.end(),
                                                [&](const ScriptField& field) { return field.Name == value.Name; });
                if (found != fields.end()) *found = std::move(value);
                else fields.push_back(std::move(value));
            }
        }
    }

    void ScriptRuntime::Destroy(const ScriptEntity& entity) {
        if (!m_Current) { ThrowInScript("Destroy works only in a callback"); return; }
        if (!entity.Owner.expired() && Registry()->valid(entity.Handle))
            m_Destroyed.push_back(entity.Handle);   // the same one twice is skipped at the flush
    }

    ScriptEntity ScriptRuntime::Find(const std::string& name) {
        // The oldest of that name, so an original is found before its clones.
        entt::entity found = entt::null;
        uint64_t oldest = UINT64_MAX;
        for (auto&& [entity, tag, order] : Registry()->view<TagComponent, CreationOrderComponent>().each())
            if (order.Index < oldest && tag.Tag == name) {
                found = entity;
                oldest = order.Index;
            }
        return found == entt::null ? ScriptEntity{} : ToScriptEntity(Wrap(found));
    }

    void ScriptRuntime::SendEvent(const std::string& name, float value) {
        if (!m_Current) { ThrowInScript("SendEvent works only in a callback"); return; }
        if (m_TickEvents >= kMaxEventsPerTick) {
            ThrowInScript("Too many events: the limit is " + std::to_string(kMaxEventsPerTick) + " a tick");
            return;
        }
        ++m_TickEvents;
        m_Events.push_back({ name, m_Current->Owner, value });
    }

    void ScriptRuntime::Invoke(const std::string& method, float delay, float interval) {
        if (!m_Current) { ThrowInScript("Invoke works only in a callback"); return; }
        if (!VoidMethod(*m_Current->Object, method)) {
            ThrowInScript("Invoke: there is no method 'void " + method + "()'");
            return;
        }
        if (!(delay >= 0.0f) || !std::isfinite(delay)) { ThrowInScript("A delay must be 0 or more"); return; }
        if (m_Current->Timers.size() >= kMaxTimers) {
            ThrowInScript("Too many timers: the limit is " + std::to_string(kMaxTimers) + " for a script");
            return;
        }
        m_Current->Timers.push_back({ ++m_NextTimer, method, m_Elapsed + delay, interval });
    }

    void ScriptRuntime::CancelInvoke(const std::string* method) {
        if (!m_Current) return;
        std::erase_if(m_Current->Timers, [&](const Timer& timer) { return !method || timer.Method == *method; });
    }

    bool ScriptRuntime::BeforeMaterialWrite(const Ref<Material>& material, const UUID& handle) {
        if (!m_Current) { ThrowInScript("A material can be changed only in a callback"); return false; }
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
            Run(instance, VoidMethod(*instance.Object, method), method.c_str());
        }
    }

    void ScriptRuntime::DeliverEvents() {
        const std::vector<Event> events = std::exchange(m_Events, {});   // what OnEvent sends waits
        size_t calls = 0;
        for (const Event& event : events) {
            ScriptEntity sender = ToScriptEntity(Wrap(event.Sender));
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
        const Ref<EntityRegistry> registry = Registry();

        std::unordered_set<entt::entity> dying;
        for (const entt::entity root : roots)
            if (registry->valid(root) && !dying.count(root))   // once, however often it was asked
                for (const Entity& entity : scene->GetSubtree(Wrap(root)))
                    dying.insert(entity);
        for (Instance& instance : m_Instances) {
            if (!instance.Started || !dying.count(instance.Owner)) continue;
            Revive(instance);
            Run(instance, OnDestroy);
        }
        for (const entt::entity root : roots)
            if (registry->valid(root))
                scene->DestroyEntity(Wrap(root));
        ReleaseDead();
    }

    void ScriptRuntime::ReleaseDead() {
        const Ref<EntityRegistry> registry = Registry();
        std::erase_if(m_Instances, [&](const Instance& instance) {
            if (registry->valid(instance.Owner)) return false;
            instance.Object->Release();
            return true;
        });
    }

    void ScriptRuntime::SetCursor(CursorMode mode) {
        if (mode == m_Cursor) return;
        m_Cursor = mode;
        m_Input.ResetMouse();   // the backend moves the position when the mode changes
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
        m_Input.SetOpen(open);
        m_InputOpen = open;
        if (m_Scripts) m_Scripts->GetState().Input = open;
        ApplyCursor();
    }

    void ScriptRuntime::OnInputEvent(const Echelon::Event& event) {
        // Pausing released everything; what happens during it must not all arrive at Resume.
        if (!IsPaused()) m_Input.OnEvent(event);
    }

    void ScriptRuntime::PauseChanged() {
        m_Input.SetOpen(false);   // releases what was down and drops pending presses
        m_Input.SetOpen(m_InputOpen);
        ApplyCursor();
    }

    void ScriptRuntime::BeginTick(float dt) {
        RefreshInput();
        if (m_InputOpen && Input::IsKeyPressed(Key::Escape)) {
            m_CursorReleased = true;
            ApplyCursor();
        }
        m_Input.Update();   // unconditional: controllers are numbered whether or not input is open
        m_Actions.Update(m_Input, dt);
        if (m_Scripts) {
            ScriptState& state = m_Scripts->GetState();
            state.Devices = &m_Input;
            state.MouseDelta = m_Input.MouseDelta();
            if (m_InputOpen) state.MousePosition = m_Input.MousePosition() - m_MouseOrigin;   // else the last one
            state.Scroll = m_Input.Scroll();
        }
        m_TickClones = m_TickEvents = 0;
        ReleaseDead();   // the editor can delete entities too
        Instantiate(std::exchange(m_Cloned, {}));
        for (Instance& instance : m_Instances)
            Revive(instance);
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
        m_Input.SetOpen(false);
        m_Input.Discard();
        if (m_Scripts) m_Scripts->GetState().Input = false;
        m_Actions.Reset();   // OnDestroy reads no input
        m_TickClones = m_TickEvents = 0;   // OnDestroy's own calls work; what they queue is dropped below
        for (Instance& instance : m_Instances) {
            Revive(instance);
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
