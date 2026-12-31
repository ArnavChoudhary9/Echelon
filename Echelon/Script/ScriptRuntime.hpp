#pragma once

/**
 * @file ScriptRuntime.hpp
 * @brief The SceneRuntime that runs the scripts of a scene's ScriptComponents.
 *
 * Start compiles each script once and constructs one object per ScriptComponent entry; OnStart runs
 * at the next Tick. A script that does not compile stays off until it is fixed. An error in a running script is logged
 * with file and line and pauses the run after the Tick; the script is called again after Resume.
 *
 * A Tick: instances of destroyed entities are dropped, clones made last Tick are constructed and
 * OnStart runs; then the fixed updates; then due timers, OnUpdate, events and destroys. So nothing a
 * script asks for runs or destroys anything inside the call. An event goes to every script with
 * OnEvent; what OnEvent or OnDestroy sends or destroys waits for the next Tick.
 *
 * Hot reload: when a script asset's code changes, the next Tick (a paused one too) compiles it and
 * replaces its objects before anything runs. Public variables of the saved types and timers are
 * kept; other state starts over, constructors run again, OnStart and OnDestroy don't. If the new code
 * does not compile, has no class to run or a constructor fails, the old code keeps running.
 *
 * Input: scripts read keys, buttons, mouse, controllers and the project's actions only while the host has input enabled and
 * the window has focus. The cursor mode they ask for applies only then; it is released on Esc, Pause
 * (error pause too), Stop, or when input closes. After Esc or a lost window focus it is taken again
 * only when the host calls CaptureCursor() (or a new run starts): input reopening, as when a dialog
 * closes, does not.
 */

#include "Core/Base.hpp"
#include "Core/UUID.hpp"
#include "ECS/Components.hpp"
#include "Platform/InputActions.hpp"
#include "Scene/SceneRuntime.hpp"
#include "Script/ScriptEngine.hpp"

#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace Echelon {

    /** @brief The public variables of a script that a scene saves, in declaration order, with their
     *         default values as ScriptField text. Or why they can't be read. */
    struct ScriptDefaults {
        std::string Error;
        std::vector<ScriptField> Fields;
    };

    /**
     * @brief Compile @p code and construct its class, outside Play: for the Inspector. It runs script code
     *        (globals, constructor) under the time and stack limits, with `entity` a scratch entity and
     *        every Play call refused. Not for every frame: keep the result until the code changes.
     */
    ENGINE_API ScriptDefaults ReadScriptDefaults(const std::string& name, const std::string& code);

    class ENGINE_API ScriptRuntime : public SceneRuntime, private ScriptHost {
    public:
        // Caps, so that a script which clones, sends or invokes without end can't take the editor down.
        static constexpr size_t kMaxClonesPerTick = 1000;    ///< entities, not calls
        static constexpr size_t kMaxEntities      = 10000;   ///< clones stop here
        static constexpr size_t kMaxEventsPerTick = 1000;
        static constexpr size_t kMaxEventCalls    = 20000;   ///< events times receivers, per tick
        static constexpr size_t kMaxTimers        = 64;      ///< per script instance

        ~ScriptRuntime() override { Stop(); }

        using MaterialWriteHook = std::function<void(const Ref<Material>&, const UUID& handle, const std::string& source)>;
        /**
         * @brief Called before a script changes a material, which every user of it shares. The editor
         *        keeps what the material was, to take it back at Stop and to save that. None: no-op.
         */
        void SetMaterialWriteHook(MaterialWriteHook hook) { m_MaterialHook = std::move(hook); }

        /**
         * @brief For a host with no Resume button: an error never pauses the run; the script that
         *        failed is logged and not called again (OnDestroy neither), until it is hot reloaded.
         */
        void SetSwitchOffFailed(bool enabled) { m_SwitchOffFailed = enabled; }
        /** @brief The editor: while the viewport has focus. A runner: always. */
        void SetInputEnabled(bool enabled) { m_InputEnabled = enabled; RefreshInput(); }
        /** @brief The host passes every input event on; scripts' presses and scroll come from these. */
        void OnInputEvent(const Echelon::Event& event);
        /** @brief Where the game's picture starts in the window, for Input::mousePosition. */
        void SetMouseOrigin(const glm::vec2& origin) { m_MouseOrigin = origin; }
        /** @brief Take the cursor back: the host saw a click in the game's picture. */
        void CaptureCursor() { m_CursorReleased = false; ApplyCursor(); }
        /** @brief What the cursor is now, not what a script asked for. */
        CursorMode GetCursorMode() const { return m_Cursor; }

    protected:
        void Started() override;
        void Stopping() override;
        void BetweenTicks() override;   // hot reload
        void BeginTick(float dt) override;
        void Update(float dt) override;
        void FixedUpdate() override;
        void PauseChanged() override;

    private:
        enum Callback { OnStart, OnUpdate, OnFixedUpdate, OnDestroy, OnEvent, CallbackCount };

        struct Timer {
            uint64_t    Id;
            std::string Method;     // by name, so it can outlive the compiled code
            double      Due;
            float       Interval;   // below 0: once
        };

        struct Instance {
            entt::entity       Owner{ entt::null };
            size_t             Slot = 0;   ///< in the entity's ScriptComponent
            UUID               Script = UUID::Null();
            asIScriptObject*   Object = nullptr;
            asIScriptFunction* Methods[CallbackCount] = {};
            bool               Started = false;
            bool               Failed  = false;   ///< not called again until the next Tick
            std::vector<Timer> Timers;
        };

        /** @brief A script of this run, by asset. */
        struct Class {
            asITypeInfo* Type = nullptr;   ///< nullptr: it never compiled, which was reported
            std::string  Running;          ///< the code of Type
            std::string  Seen;             ///< the code last compiled, working or not
        };

        /** @brief A slot without an object: retried when its script changes. */
        struct Missing {
            entt::entity Owner;
            size_t       Slot;
            UUID         Script;
        };

        struct Event {
            std::string  Name;
            entt::entity Sender;
            float        Value;
        };

        ScriptEntity Clone(const ScriptEntity& source) override;
        void Destroy(const ScriptEntity& entity) override;
        ScriptEntity Find(const std::string& name) override;
        void SendEvent(const std::string& name, float value) override;
        void Invoke(const std::string& method, float delay, float interval) override;
        void CancelInvoke(const std::string* method) override;
        bool BeforeMaterialWrite(const Ref<Material>& material, const UUID& handle) override;

        // The running scene's.
        Ref<EntityRegistry> Registry() const;
        Entity Wrap(entt::entity handle) const;
        /** @brief The ScriptSlot, or nullptr if the entity or the slot is gone. */
        ScriptSlot* FindSlot(entt::entity owner, size_t slot) const;

        /** @brief Construct the script objects of @p entities' slots, in order. */
        void Instantiate(const std::vector<entt::entity>& entities);
        void Add(entt::entity owner, size_t slot);
        /** @brief The class to run, or nullptr with the reason logged. */
        asITypeInfo* Compile(const std::string& name, const std::string& code);
        /** @brief An object for @p owner holding @p fields, or nullptr with the reason logged. */
        asIScriptObject* Construct(asITypeInfo* type, entt::entity owner, const std::vector<ScriptField>& fields);
        static void Bind(Instance& instance, asIScriptObject* object);
        /** @brief Replace the class of @p script by its new code, or keep it if that does not work. */
        void Reload(const UUID& script);
        /** @brief Objects for the slots that got none, now that @p script works. */
        void RetryMissing(const UUID& script);
        void Run(Instance& instance, asIScriptFunction* method, const char* name,
                 const std::function<void(asIScriptContext&)>& arguments = {});
        void Run(Instance& instance, Callback callback,
                 const std::function<void(asIScriptContext&)>& arguments = {});
        /** @brief An error keeps an instance off only until the next Tick, unless it is switched off. */
        void Revive(Instance& instance) const { if (!m_SwitchOffFailed) instance.Failed = false; }
        /** @brief Save the public variables of @p owner's running scripts into its component. */
        void StoreFields(entt::entity owner);
        /** @brief After a logged error: pause, unless failed scripts are switched off instead. */
        void PauseOnError() { if (!m_SwitchOffFailed) RequestPause(); }
        void RunTimers();
        void DeliverEvents();
        void DestroyPending();
        void ReleaseDead();
        void RefreshInput();
        /** @brief The project's actions as they are now; none without a file that was ever readable. */
        void LoadActions();
        void ApplyCursor();
        void SetCursor(CursorMode mode);

        MaterialWriteHook     m_MaterialHook;   // the host's; outlives a run
        Scope<ScriptEngine>   m_Scripts;     // one per run, so no script state outlives it
        std::vector<Instance> m_Instances;   // never changed while a script runs
        std::unordered_map<UUID, Class> m_Classes;
        std::vector<Missing>  m_Missing;

        std::vector<entt::entity> m_Cloned;      // to construct at the next Tick
        std::vector<entt::entity> m_Destroyed;
        std::vector<Event>        m_Events;
        Instance* m_Current    = nullptr;        // the one whose callback is running
        size_t    m_TickClones = 0;
        size_t    m_TickEvents = 0;
        uint64_t  m_NextTimer  = 0;

        bool       m_InputEnabled   = false;   // the host's; outlives a run
        bool       m_InputOpen      = false;
        bool       m_CursorReleased = false;   // by Esc or a lost focus
        CursorMode m_Cursor         = CursorMode::Normal;
        InputState m_Input;                     // controller numbers outlive a run
        InputActions m_Actions;
        UUID         m_ActionsFile = UUID::Null();
        bool         m_ActionsRefused = false;
        glm::vec2  m_MouseOrigin{ 0.0f };
        double     m_Elapsed        = 0.0;
        bool       m_SwitchOffFailed = false;  // the host's; outlives a run
        bool       m_FloodLogged     = false;
    };

} // namespace Echelon
