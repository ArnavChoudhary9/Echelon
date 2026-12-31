#include <doctest.h>

#include "TempDir.hpp"

#include "Asset/AssetManager.hpp"
#include "Asset/Importers/Script/ScriptImporter.hpp"
#include "Core/Version.hpp"
#include "ECS/Components.hpp"
#include "Logger/LogBuffer.hpp"
#include "Platform/Input.hpp"
#include "Project/Project.hpp"
#include "Scene/Scene.hpp"
#include "Scene/SceneSerializer.hpp"
#include "Script/ScriptEngine.hpp"
#include "Script/ScriptRuntime.hpp"

#include <chrono>
#include <set>
#include <thread>

using namespace Echelon;

namespace {
    constexpr float kFrame = SceneRuntime::kFixedStep;

    /** @brief A temp project whose Assets/Scripts the asset manager loads from. */
    struct Fixture {
        TempDir       Dir;
        Ref<Project>  Previous = Project::GetActive();
        AssetManager& Manager  = AssetManager::Get();
        Ref<Scene>    Edit     = CreateRef<Scene>("S");
        uint64_t      Before   = LogBuffer::Get().LatestSeq();

        Fixture() {
            Manager.Shutdown();
            Manager.RegisterImporter(CreateRef<ScriptImporter>());
            Project::Create(Dir.Path() / "Project", "Project");
        }
        ~Fixture() { Project::SetActive(Previous); }

        fs::path Write(const std::string& name, const std::string& code) {
            return Dir.Write("Project/Assets/Scripts/" + name, code);
        }
        Entity Add(const std::string& entity, const std::vector<std::string>& scripts) {
            Entity e = Edit->AddEntity(entity);
            auto& component = e.AddComponent<ScriptComponent>();
            for (const std::string& name : scripts)
                component.Scripts.push_back({ Manager.GetHandle("Scripts/" + name), "Scripts/" + name, {} });
            return e;
        }
        /** @brief Log lines since the start that contain @p part. */
        int Logged(const std::string& part) const {
            std::vector<LogEntry> entries;
            LogBuffer::Get().ReadSince(Before, entries);
            int count = 0;
            for (const LogEntry& entry : entries)
                if (entry.Message.find(part) != std::string::npos) ++count;
            return count;
        }
    };

    TransformComponent& Twin(const Ref<Scene>& scene, Entity source) {
        return scene->FindEntityByUUID(source.GetComponent<IDComponent>().ID).GetComponent<TransformComponent>();
    }

    // x: OnUpdate, y: OnStart, z: OnFixedUpdate, scale.x: OnDestroy.
    const char* kMover = R"(
        class Mover {
            float speed = 60;
            void OnStart() { entity.transform.position.y += 1; }
            void OnUpdate(float dt) { entity.transform.position.x += speed * dt; }
            void OnFixedUpdate() { entity.transform.position.z += 1; }
            void OnDestroy() { entity.transform.scale.x += 1; }
        })";
}

TEST_CASE("scripts: callbacks move the play copy, instances keep their own state, Stop restores") {
    Fixture f;
    f.Write("Mover.as", kMover);
    f.Write("Count.as", "class Count { int n = 0; void OnUpdate(float) { entity.transform.rotation.x = ++n; } }");
    Entity one = f.Add("one", { "Mover.as", "Count.as" });
    Entity two = f.Add("two", { "Count.as" });

    ScriptRuntime runtime;
    const Ref<Scene> play = Scene::Copy(f.Edit);
    runtime.Start(play);
    CHECK(Twin(play, one).Position == glm::vec3(0.0f));   // OnStart waits for the first tick
    runtime.Tick(kFrame);
    runtime.Tick(kFrame);
    CHECK(Twin(play, one).Position.x == doctest::Approx(2.0f));
    CHECK(Twin(play, one).Position.y == 1.0f);
    CHECK(Twin(play, one).Position.z == 2.0f);
    CHECK(Twin(play, one).Rotation.x == 2.0f);
    CHECK(Twin(play, two).Rotation.x == 2.0f);   // not 4: its own n

    CHECK(Twin(play, one).Scale.x == 1.0f);
    runtime.Stop();
    CHECK(Twin(play, one).Scale.x == 2.0f);   // OnDestroy
    CHECK(Twin(f.Edit, one).Position == glm::vec3(0.0f));
    CHECK(Twin(f.Edit, one).Scale == glm::vec3(1.0f));
}

TEST_CASE("scripts: an error or endless loop pauses after the tick with file and line; Resume calls again") {
    std::string body;
    std::string what;
    SUBCASE("thrown") { body = "int zero = 0;\n        int x = 1 / zero;"; what = "Divide by zero"; }
    SUBCASE("endless") { body = "while (true) {\n        }"; what = "too long"; }
    std::string method;
    for (const char* declaration : { "void OnStart()", "void OnUpdate(float)", "void OnFixedUpdate()" }) {
        method = declaration;
        CAPTURE(method);
        Fixture f;
        // The statement that fails starts on line 3 and ends on line 4; x counts the calls.
        f.Write("Bad.as", "class Bad { " + method + " {\n        entity.transform.position.x += 1;\n        " + body +
                              "\n} }");
        f.Write("Mover.as", kMover);
        Entity bad = f.Add("bad", { "Bad.as" });
        Entity good = f.Add("good", { "Mover.as" });

        ScriptRuntime runtime;
        const Ref<Scene> play = Scene::Copy(f.Edit);
        runtime.Start(play);
        runtime.Tick(3 * kFrame);
        CHECK(runtime.IsPaused());
        CHECK(f.Logged("Scripts/Bad.as:") == 1);   // once, though three fixed steps were due
        CHECK(f.Logged(what) == 1);
        if (what == "Divide by zero") CHECK(f.Logged("Scripts/Bad.as:4: ") == 1);
        else CHECK(f.Logged("Scripts/Bad.as:3: ") + f.Logged("Scripts/Bad.as:4: ") == 1);
        CHECK(Twin(play, bad).Position.x == 1.0f);
        CHECK(Twin(play, good).Position.z == 3.0f);   // the tick was finished
        CHECK(Twin(play, good).Position.x > 0.0f);

        runtime.Tick(kFrame);
        CHECK(Twin(play, good).Position.z == 3.0f);
        runtime.SetPaused(false);
        runtime.Tick(kFrame);
        const bool again = method != "void OnStart()";
        CHECK(Twin(play, bad).Position.x == (again ? 2.0f : 1.0f));
        CHECK(runtime.IsPaused() == again);
    }
}

TEST_CASE("scripts: a constructor or global that fails or never ends is stopped, in Play and without it") {
    ScriptEngine engine;
    engine.SetTimeLimit(std::chrono::milliseconds(20));
    CHECK_FALSE(engine.Build("g.as", "int spin() { while (true) {} return 0; }\nint g = spin();"));
    CHECK(engine.GetError().find("g.as:") != std::string::npos);
    CHECK_FALSE(engine.Build("e.as", "float x = entity.transform.position.x;"));   // no entity here

    REQUIRE(engine.Build("c.as", "class C {\n C() { while (true) {} } }"));
    asITypeInfo* type = engine.FindScriptClass("c.as", "c");
    REQUIRE(type);
    CHECK_FALSE(engine.Create(type, {}));
    CHECK(engine.GetError().find("c.as:2: Script ran too long") != std::string::npos);

    Fixture f;
    f.Write("Ctor.as", "class Ctor {\n int zero = 0;\n Ctor() { int x = 1 / zero; } }");
    f.Add("e", { "Ctor.as" });
    ScriptRuntime runtime;
    runtime.Start(Scene::Copy(f.Edit));
    CHECK(f.Logged("Scripts/Ctor.as:3: Divide by zero") == 1);
    runtime.Tick(kFrame);
    CHECK(runtime.IsPaused());
}

TEST_CASE("scripts: one that does not compile stays off, is logged once, and is watched") {
    Fixture f;
    f.Manager.Init();   // starts the watcher
    const fs::path file = f.Write("Mover.as", "class Mover { void OnUpdate(float) { nothing; } }");
    Entity one = f.Add("one", { "Mover.as" });
    f.Add("two", { "Mover.as" });
    f.Add("three", { "Missing.as" });

    ScriptRuntime runtime;
    Ref<Scene> play = Scene::Copy(f.Edit);
    runtime.Start(play);
    CHECK(runtime.IsRunning());
    runtime.Tick(kFrame);
    CHECK_FALSE(runtime.IsPaused());
    CHECK(f.Logged("Scripts/Mover.as:1: ") == 1);
    CHECK(f.Logged("Scripts/Missing.as' on 'three' can't be loaded") == 1);
    runtime.Stop();

    f.Write("Mover.as", kMover);
    for (int i = 0; i < 200 && f.Logged("Hot-reloaded") == 0; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        f.Manager.Update();
    }
    play = Scene::Copy(f.Edit);
    runtime.Start(play);
    runtime.Tick(kFrame);
    CHECK(Twin(play, one).Position.y == 1.0f);
    runtime.Stop();
    f.Manager.Shutdown();
}

TEST_CASE("scripts: saved values reach public variables; an unknown handle falls back to the source") {
    Fixture f;
    f.Write("Values.as", R"(
        class Helper {}
        class Values {
            float f = 0; int i = 0; bool b = false; string s; vec2 v2; vec3 v3; vec4 v4; Entity target;
            private float hidden = 1;
            int wrong = 7;
            void OnStart() {
                bool ok = f == 1.5 && i == -3 && b && s == "true" && v2 == vec2(1, 2) && v3 == vec3(1, 2, 3)
                          && v4 == vec4(1, 2, 3, 4) && hidden == 1 && wrong == 7;
                if (ok) target.transform.position.x = 5;
            }
        })");
    Entity target = f.Add("target", {});
    Entity e = f.Add("e", { "Values.as" });
    ScriptSlot& slot = e.GetComponent<ScriptComponent>().Scripts[0];
    slot.Script = UUID();
    slot.Fields = { { "f", "float", "1.5" }, { "i", "int", "-3" }, { "b", "bool", "true" }, { "s", "string", "true" },
                    { "v2", "vec2", "[1, 2]" }, { "v3", "", "[1, 2, 3]" }, { "v4", "vec4", "[1, 2, 3, 4]" },
                    { "target", "Entity", target.GetComponent<IDComponent>().ID.ToString() },
                    { "hidden", "float", "9" }, { "wrong", "int", "abc" }, { "gone", "float", "1" } };

    ScriptRuntime runtime;
    const Ref<Scene> play = Scene::Copy(f.Edit);
    runtime.Start(play);
    runtime.Tick(kFrame);
    CHECK(Twin(play, target).Position.x == 5.0f);
    CHECK(f.Logged("does not fit 'wrong'") == 1);
}

TEST_CASE("scripts: the class to run is the only one, or the one named like the file") {
    ScriptEngine engine;
    REQUIRE(engine.Build("a", "interface I {} class A {} class B {}"));
    CHECK(engine.FindScriptClass("a", "B") != nullptr);
    CHECK_FALSE(engine.FindScriptClass("a", "C"));
    REQUIRE(engine.Build("a", "class Only {}"));
    CHECK(engine.FindScriptClass("a", "C") != nullptr);
    REQUIRE(engine.Build("a", "void f() {}"));
    CHECK_FALSE(engine.FindScriptClass("a", "C"));
}

TEST_CASE("scripts: a missing script and its values survive save, load and copy; only such scenes are version 2") {
    Fixture f;
    Entity e = f.Edit->AddEntity("e");
    const std::vector<ScriptField> fields = {
        { "a", "float", "3" },   { "b", "string", "null" }, { "c", "string", "~" },     { "d", "string", "" },
        { "e", "vec3", "[1, 2, 3]" }, { "g", "Material", "x: [" }, { "h", "", "two\nlines" } };
    const UUID handle;
    e.AddComponent<ScriptComponent>().Scripts = { { handle, "Scripts/Gone.as", fields },
                                                  { UUID::Null(), "Scripts/Other.as", {} } };

    const auto check = [&](const Ref<Scene>& scene) {
        Entity twin = scene->FindEntityByUUID(e.GetComponent<IDComponent>().ID);
        const auto& scripts = twin.GetComponent<ScriptComponent>().Scripts;
        REQUIRE(scripts.size() == 2);
        CHECK(scripts[0].Script == handle);
        CHECK(scripts[0].Source == "Scripts/Gone.as");
        CHECK(scripts[1].Script.IsNull());
        REQUIRE(scripts[0].Fields.size() == fields.size());
        for (size_t i = 0; i < fields.size(); ++i) {
            CAPTURE(i);
            CHECK(scripts[0].Fields[i].Name == fields[i].Name);
            CHECK(scripts[0].Fields[i].Type == fields[i].Type);
            CHECK(scripts[0].Fields[i].Value == fields[i].Value);
        }
    };

    const fs::path file = f.Dir.Path() / "a.ehscene";
    REQUIRE(SceneSerializer(f.Edit).Serialize(file));
    const auto loaded = CreateRef<Scene>();
    REQUIRE(SceneSerializer(loaded).Deserialize(file));
    check(loaded);
    CHECK(f.Logged("newer version") == 0);
    REQUIRE(SceneSerializer(loaded).Serialize(file));   // over a version 2 file: nothing to back up
    CHECK_FALSE(fs::exists(file.string() + ".bak"));
    check(Scene::Copy(loaded));

    const auto copy = Scene::Copy(f.Edit);
    copy->FindEntityByUUID(e.GetComponent<IDComponent>().ID).GetComponent<ScriptComponent>().Scripts[0].Fields[0].Value = "9";
    check(f.Edit);

    // A hand-written list is kept as its text.
    const auto hand = f.Dir.Write("b.ehscene", "Version: 2\nScene: B\nEntities:\n  - IDComponent: {ID: " +
                                  UUID().ToString() + "}\n    ScriptComponent:\n      Scripts:\n        - Fields:\n"
                                  "            - {Name: v, Value: [1, 2]}\n");
    REQUIRE(SceneSerializer(loaded).Deserialize(hand));
    auto registry = loaded->GetEntityRegistry().lock();
    for (auto&& [entity, component] : registry->view<ScriptComponent>().each())
        CHECK(component.Scripts.at(0).Fields.at(0).Value == "[1, 2]");

    const auto version = [&] { return YAML::LoadFile(file.string())["Version"].as<int>(); };
    REQUIRE(SceneSerializer(f.Edit).Serialize(file));
    CHECK(version() == kSceneFileVersion);
    e.GetComponent<ScriptComponent>().Scripts.clear();
    REQUIRE(SceneSerializer(f.Edit).Serialize(file));
    CHECK(version() == kFileVersion);
}

TEST_CASE("Runtime: a stop or pause inside FixedUpdate ends the tick there") {
    struct Halting : SceneRuntime {
        bool StopIt = false;
        int Fixed = 0, Updates = 0;
        void FixedUpdate() override { ++Fixed; StopIt ? Stop() : SetPaused(true); }
        void Update(float) override { ++Updates; }
    } runtime;

    for (const bool stop : { false, true }) {
        CAPTURE(stop);
        runtime.StopIt = stop;
        runtime.Fixed = runtime.Updates = 0;
        runtime.Start(CreateRef<Scene>("S"));
        runtime.Tick(3 * kFrame);
        CHECK(runtime.Fixed == 1);
        CHECK(runtime.Updates == 0);
    }
    runtime.Start(CreateRef<Scene>("S"));   // stopping in a single step
    runtime.SetPaused(true);
    runtime.Step();
    runtime.Updates = 0;
    runtime.Tick(kFrame);
    CHECK(runtime.Updates == 0);
    CHECK_FALSE(runtime.IsRunning());
}

namespace {
    struct FakeInput : Input {
        std::set<int> Keys, Buttons;
        float X = 0, Y = 0;
        bool Focused = true;
        CursorMode Cursor = CursorMode::Normal;
        mutable int Queried = 0;

        bool  IsKeyPressedImpl(KeyCode key) const override { ++Queried; return Keys.count(key) != 0; }
        bool  IsMouseButtonPressedImpl(MouseCode button) const override { ++Queried; return Buttons.count(button) != 0; }
        float GetMouseXImpl() const override { return X; }
        float GetMouseYImpl() const override { return Y; }
        std::pair<float, float> GetMousePositionImpl() const override { return { X, Y }; }
        bool  IsWindowFocusedImpl() const override { return Focused; }
        void  SetCursorModeImpl(CursorMode mode) override { Cursor = mode; }
    };

    const char* kWasd = R"(
        class Walker {
            void OnUpdate(float dt) {
                if (Input::GetKey(Key::W)) entity.transform.position.z -= 60 * dt;
                if (Input::GetKey(Key::S)) entity.transform.position.z += 60 * dt;
                if (Input::GetKey(Key::A)) entity.transform.position.x -= 60 * dt;
                if (Input::GetKey(Key::D)) entity.transform.position.x += 60 * dt;
                if (Input::GetMouseButton(Mouse::Right)) entity.transform.position.y += 1;
                entity.transform.rotation.y += Input::mouseDelta.x;
                entity.transform.rotation.x += Input::mouseDelta.y;
                entity.transform.scale.x = Time::time;
                entity.transform.scale.y = Time::deltaTime;
            }
        })";
}

TEST_CASE("scripts: keys, buttons and mouse movement reach a script only while input is enabled and focused") {
    FakeInput input;
    Fixture f;
    f.Write("Walker.as", kWasd);
    Entity walker = f.Add("walker", { "Walker.as" });

    ScriptRuntime runtime;
    const Ref<Scene> play = Scene::Copy(f.Edit);
    runtime.Start(play);
    const TransformComponent& at = Twin(play, walker);

    input.Keys = { Key::W, Key::D };
    input.Buttons = { Mouse::ButtonRight };
    runtime.Tick(kFrame);
    CHECK(at.Position == glm::vec3(0.0f));   // not enabled: as when the viewport has no focus

    runtime.SetInputEnabled(true);
    runtime.Tick(kFrame);
    CHECK(at.Position.x == doctest::Approx(1.0f));
    CHECK(at.Position.y == 1.0f);
    CHECK(at.Position.z == doctest::Approx(-1.0f));
    CHECK(at.Rotation == glm::vec3(0.0f));   // the first tick has nothing to measure from

    input.Keys = { Key::A, Key::S };
    input.Buttons.clear();
    input.X = 5;
    input.Y = 3;
    runtime.Tick(kFrame);
    CHECK(at.Position.x == doctest::Approx(0.0f));
    CHECK(at.Position.z == doctest::Approx(0.0f));
    CHECK(at.Rotation.y == 5.0f);
    CHECK(at.Rotation.x == 3.0f);

    input.Focused = false;                    // the window lost focus
    runtime.Tick(kFrame);
    CHECK(at.Position.x == doctest::Approx(0.0f));
    input.Focused = true;
    input.X = 500;                            // moved while away: no jump
    runtime.Tick(kFrame);
    CHECK(at.Rotation.y == 5.0f);

    const float elapsed = at.Scale.x;
    CHECK(elapsed == doctest::Approx(5 * kFrame));
    CHECK(at.Scale.y == doctest::Approx(kFrame));
    runtime.SetPaused(true);
    runtime.Tick(1.0f);
    runtime.SetPaused(false);
    runtime.Tick(1.0f);                       // one long frame counts as the cap
    CHECK(at.Scale.x == doctest::Approx(elapsed + SceneRuntime::kMaxDelta));
}

TEST_CASE("scripts: the cursor is locked only while the game has input, and Esc, pause and Stop release it") {
    FakeInput input;
    Fixture f;
    // Asks every frame, which must not undo Esc.
    f.Write("Lock.as", R"(class Lock {
        void OnStart() { Cursor::visible = false; }
        void OnUpdate(float) { if (Input::GetKey(Key::Q)) Cursor::locked = false; else Cursor::locked = true; }
        void OnDestroy() { Cursor::locked = true; }
    })");
    f.Add("lock", { "Lock.as" });

    ScriptRuntime runtime;
    runtime.Start(Scene::Copy(f.Edit));
    runtime.Tick(kFrame);
    CHECK(input.Cursor == CursorMode::Normal);
    runtime.SetInputEnabled(true);
    runtime.Tick(kFrame);
    CHECK(input.Cursor == CursorMode::Locked);

    input.Keys = { Key::Q };
    runtime.Tick(kFrame);
    CHECK(input.Cursor == CursorMode::Hidden);
    input.Keys = { Key::Escape };
    runtime.Tick(kFrame);
    input.Keys.clear();
    runtime.Tick(kFrame);
    CHECK(input.Cursor == CursorMode::Normal);
    // A dialog closing and input reopening don't take it back (Cancel in the close prompt).
    runtime.SetInputEnabled(false);
    runtime.SetInputEnabled(true);
    runtime.Tick(kFrame);
    CHECK(input.Cursor == CursorMode::Normal);
    runtime.CaptureCursor();
    CHECK(input.Cursor == CursorMode::Locked);

    runtime.SetPaused(true);
    CHECK(input.Cursor == CursorMode::Normal);
    runtime.CaptureCursor();
    CHECK(input.Cursor == CursorMode::Normal);
    runtime.SetPaused(false);
    runtime.Tick(kFrame);
    CHECK(input.Cursor == CursorMode::Locked);

    runtime.SetInputEnabled(false);
    CHECK(input.Cursor == CursorMode::Normal);
    runtime.SetInputEnabled(true);
    CHECK(input.Cursor == CursorMode::Locked);

    // A lost window focus keeps the cursor free until the host says otherwise.
    input.Focused = false;
    runtime.Tick(kFrame);
    CHECK(input.Cursor == CursorMode::Normal);
    input.Focused = true;
    runtime.SetInputEnabled(true);
    runtime.Tick(kFrame);
    CHECK(input.Cursor == CursorMode::Normal);
    runtime.CaptureCursor();
    CHECK(input.Cursor == CursorMode::Locked);
    runtime.Stop();
    CHECK(input.Cursor == CursorMode::Normal);
}

TEST_CASE("scripts: an error pause releases the cursor") {
    FakeInput input;
    Fixture f;
    f.Write("Bad.as", "class Bad { int zero = 0; void OnUpdate(float) { Cursor::locked = true; int x = 1 / zero; } }");
    f.Add("bad", { "Bad.as" });

    ScriptRuntime runtime;
    runtime.SetInputEnabled(true);
    runtime.Start(Scene::Copy(f.Edit));
    runtime.Tick(kFrame);
    CHECK(runtime.IsPaused());
    CHECK(input.Cursor == CursorMode::Normal);
}

TEST_CASE("scripts: Debug logs as source Script with file and line; out-of-range codes never reach the backend") {
    FakeInput input;
    Fixture f;
    f.Write("Say.as", "class Say { void OnStart() {\n"
                      "Debug::Log(\"hello {} \" + 2);\n"
                      "Debug::LogWarning(\"careful\"); Debug::LogError(\"bad\");\n"
                      "if (Input::GetKey(-1) || Input::GetKey(100000) || Input::GetMouseButton(-1) || Input::GetMouseButton(8))\n"
                      "    Debug::Log(\"pressed\"); } }");
    f.Add("say", { "Say.as" });

    ScriptRuntime runtime;
    runtime.SetInputEnabled(true);
    runtime.Start(Scene::Copy(f.Edit));
    runtime.Tick(kFrame);
    CHECK(input.Queried == 1);   // the runtime's own look for Esc

    std::vector<LogEntry> entries;
    LogBuffer::Get().ReadSince(f.Before, entries);
    std::vector<LogEntry> said;
    for (const LogEntry& entry : entries)
        if (entry.Source == "Script") said.push_back(entry);
    REQUIRE(said.size() == 3);
    CHECK(said[0].Message == "hello {} 2");
    CHECK(said[0].Level == LogLevel::Info);
    CHECK(said[0].File == "Scripts/Say.as");
    CHECK(said[0].Line == 2);
    CHECK(said[1].Level == LogLevel::Warn);
    CHECK(said[2].Level == LogLevel::Error);
}

TEST_CASE("scripts: taking the cursor is not mouse movement, even when the position follows a poll later") {
    FakeInput input;
    Fixture f;
    f.Write("Look.as", "class Look { void OnUpdate(float) { Cursor::locked = true;"
                       " entity.transform.rotation.y += Input::mouseDelta.x; } }");
    Entity look = f.Add("look", { "Look.as" });

    ScriptRuntime runtime;
    const Ref<Scene> play = Scene::Copy(f.Edit);
    runtime.Start(play);
    runtime.SetInputEnabled(true);
    runtime.Tick(kFrame);
    input.Keys = { Key::Escape };
    runtime.Tick(kFrame);
    input.Keys.clear();

    input.X = 100;            // where the click was
    runtime.CaptureCursor();
    runtime.Tick(kFrame);     // the backend still says so
    input.X = 400;            // the window's centre, after the next poll
    runtime.Tick(kFrame);
    CHECK(Twin(play, look).Rotation.y == 0.0f);
    input.X = 405;
    runtime.Tick(kFrame);
    CHECK(Twin(play, look).Rotation.y == 5.0f);
}
