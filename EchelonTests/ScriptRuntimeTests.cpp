#include <doctest.h>

#include "ScriptCall.hpp"
#include "CountLogged.hpp"
#include "TempDir.hpp"

#include "Asset/AssetManager.hpp"
#include "Asset/Mesh/Mesh.hpp"
#include "Asset/Importers/Script/ScriptImporter.hpp"
#include "Asset/Importers/Input/InputImporter.hpp"
#include "Core/Version.hpp"
#include "ECS/Components.hpp"
#include "Logger/LogBuffer.hpp"
#include "Platform/Input.hpp"
#include "Project/Project.hpp"
#include "Scene/Scene.hpp"
#include "Scene/SceneSerializer.hpp"
#include "Script/ScriptEngine.hpp"
#include "Script/ScriptRuntime.hpp"
#include "../EchelonEditor/ScriptFiles.hpp"
#include "FakeInput.hpp"
#include "Echelon/Events/KeyEvents.hpp"
#include "Echelon/Events/MouseEvent.hpp"

#include <chrono>
#include <cstdlib>
#include <fstream>
#include <optional>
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
        int Logged(const std::string& part) const { return CountLogged(Before, part); }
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

TEST_CASE("scripts: presses, releases, scroll, mouse position and controllers reach a script") {
    FakeInput input;
    Fixture f;
    // Counts into the transform, so that a press seen in two ticks would show.
    f.Write("Edges.as", R"(class Edges {
        void OnUpdate(float) {
            if (Input::GetKeyDown(Key::Space)) entity.transform.position.x += 1;
            if (Input::GetKeyUp(Key::Space)) entity.transform.position.y += 1;
            if (Input::GetMouseButtonDown(Mouse::Left)) entity.transform.position.z += 1;
            if (Input::GetMouseButtonUp(Mouse::Left)) entity.transform.position.z += 10;
            if (Input::GetKeyDown(-1) || Input::GetKeyUp(100000) || Input::IsGamepadConnected(-1)) Debug::LogError("no");
            entity.transform.rotation = vec3(Input::mousePosition.x, Input::mousePosition.y, Input::scroll.y);
            entity.transform.scale.x = Input::IsGamepadConnected(0) ? 2 : 3;
        }
    })");
    Entity edges = f.Add("edges", { "Edges.as" });

    ScriptRuntime runtime;
    runtime.SetInputEnabled(true);
    const Ref<Scene> play = Scene::Copy(f.Edit);
    runtime.Start(play);
    const TransformComponent& at = Twin(play, edges);
    const auto tap = [&] {
        runtime.OnInputEvent(KeyPressedEvent(Key::Space, 0));
        runtime.OnInputEvent(KeyReleasedEvent(Key::Space));
        runtime.OnInputEvent(MouseButtonPressedEvent(Mouse::ButtonLeft));
        runtime.OnInputEvent(MouseButtonReleasedEvent(Mouse::ButtonLeft));
        runtime.OnInputEvent(MouseScrolledEvent(0, 1));
    };

    tap();                      // what started the run
    input.X = 30;
    input.Y = 20;
    runtime.SetMouseOrigin({ 10, 5 });
    runtime.SetInputEnabled(false);
    runtime.Tick(kFrame);
    CHECK(at.Rotation == glm::vec3(0.0f));   // no position before the game first has input
    runtime.SetInputEnabled(true);
    runtime.Tick(kFrame);
    CHECK(at.Position == glm::vec3(0.0f));
    CHECK(at.Rotation == glm::vec3(20, 15, 0));
    CHECK(at.Scale.x == 3.0f);

    input.Pads[2] = {};
    tap();
    runtime.Tick(kFrame);
    CHECK(at.Position == glm::vec3(1, 1, 11));
    CHECK(at.Rotation.z == 1.0f);
    CHECK(at.Scale.x == 2.0f);
    runtime.Tick(kFrame);
    CHECK(at.Position == glm::vec3(1, 1, 11));
    CHECK(at.Rotation.z == 0.0f);

    // Focus lost while held: released once; held again is not pressed again.
    input.Keys = { Key::Space };
    runtime.OnInputEvent(KeyPressedEvent(Key::Space, 0));
    runtime.Tick(kFrame);
    CHECK(at.Position == glm::vec3(2, 1, 11));
    input.Focused = false;
    input.X = 90;
    runtime.Tick(kFrame);
    CHECK(at.Position == glm::vec3(2, 2, 11));
    CHECK(at.Rotation.x == 20.0f);   // the last position
    tap();                      // nothing while closed
    runtime.Tick(kFrame);
    CHECK(at.Position == glm::vec3(2, 2, 11));
    input.Focused = true;
    runtime.Tick(kFrame);
    CHECK(at.Position == glm::vec3(2, 2, 11));

    runtime.SetPaused(true);
    tap();                      // not saved up for Resume
    runtime.SetPaused(false);
    runtime.Tick(kFrame);
    CHECK(at.Position == glm::vec3(2, 3, 11));   // pausing released the held Space

    // First held during a pause: no release for what the game never saw down.
    input.Keys.clear();
    runtime.Tick(kFrame);
    runtime.SetPaused(true);
    input.Keys = { Key::Space };
    input.Buttons = { Mouse::ButtonLeft };
    runtime.SetInputEnabled(false);   // the click on Resume takes the focus away
    input.Buttons.clear();
    runtime.SetInputEnabled(true);
    runtime.SetPaused(false);
    runtime.Tick(kFrame);
    CHECK(at.Position == glm::vec3(2, 3, 11));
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
    fs::remove(f.Dir.Path() / "Project/Assets/Input.ehinput");   // bound keys are polled too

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

namespace {
    int Count(Scene& scene) {
        return static_cast<int>(scene.GetEntityRegistry().lock()->view<IDComponent>().size());
    }
}

TEST_CASE("scene: a clone gets new IDs, its own links, and references inside it point at the copy") {
    Scene scene("S");
    Entity outside = scene.AddEntity("outside"), parent = scene.AddEntity("parent"), root = scene.AddEntity("root");
    Entity child = scene.AddEntity("child"), grandchild = scene.AddEntity("grandchild");
    scene.SetParent(root, parent);
    scene.SetParent(child, root);
    scene.SetParent(grandchild, child);
    const auto id = [](Entity e) { return e.GetComponent<IDComponent>().ID; };
    const auto links = [](Entity e) -> RelationshipComponent& { return e.GetComponent<RelationshipComponent>(); };
    child.GetComponent<TransformComponent>().Position.x = 7;
    root.AddComponent<ScriptComponent>().Scripts = { { UUID::Null(), "a.as", {
        { "inside", "Entity", id(grandchild).ToString() }, { "self", "", id(root).ToString() },
        { "out", "Entity", id(outside).ToString() }, { "text", "string", id(child).ToString() } } } };

    Entity copy = scene.CloneSubtree(scene.GetSubtree(root)).front();
    const std::vector<Entity> tree = scene.GetSubtree(copy);
    REQUIRE(tree.size() == 3);
    Entity copyChild = tree[1], copyGrandchild = tree[2];
    CHECK(Count(scene) == 8);
    CHECK(id(copy) != id(root));
    CHECK(links(copy).Parent == id(parent));
    CHECK(links(parent).Children == std::vector<UUID>{ id(root), id(copy) });
    CHECK(links(copy).Children == std::vector<UUID>{ id(copyChild) });
    CHECK(links(copyChild).Parent == id(copy));
    CHECK(links(copyGrandchild).Parent == id(copyChild));
    CHECK(copyChild.GetComponent<TransformComponent>().Position.x == 7);
    CHECK(links(root).Children == std::vector<UUID>{ id(child) });   // the original is as it was

    const auto& fields = copy.GetComponent<ScriptComponent>().Scripts[0].Fields;
    CHECK(fields[0].Value == id(copyGrandchild).ToString());
    CHECK(fields[1].Value == id(copy).ToString());
    CHECK(fields[2].Value == id(outside).ToString());
    CHECK(fields[3].Value == id(child).ToString());   // a string is not a reference
}

TEST_CASE("scripts: a clone is usable at once, starts next tick, and carries the values of now") {
    Fixture f;
    f.Write("Item.as", R"(
        class Item {
            float speed = 1; vec3 v; string s; Entity mate; Entity cleared; bool cloner = false;
            private int hidden = 0;
            void OnStart() {
                entity.transform.position.y += 1;
                if (!cloner) return;
                cloner = false;
                speed = 0.1f; v = vec3(1.5, -2, 3); s = "null"; hidden = 9;
                mate = entity;
                cleared = Entity();
                Entity copy = entity.Clone();
                copy.transform.position.x = 100;
            }
            void OnUpdate(float) {
                if (entity.transform.position.x < 50) return;
                bool ok = speed == 0.1f && v == vec3(1.5, -2, 3) && s == "null" && hidden == 0 && !cloner
                          && mate.transform.position.x == 100 && !cleared.valid;
                entity.transform.position.z = ok ? 1 : -1;
            }
        })");
    Entity item = f.Add("item", { "Item.as" });
    item.GetComponent<ScriptComponent>().Scripts[0].Fields = {
        { "cloner", "bool", "true" }, { "cleared", "Entity", item.GetComponent<IDComponent>().ID.ToString() } };

    ScriptRuntime runtime;
    const Ref<Scene> play = Scene::Copy(f.Edit);
    runtime.Start(play);
    runtime.Tick(kFrame);
    auto registry = play->GetEntityRegistry().lock();
    REQUIRE(Count(*play) == 2);
    CHECK(Twin(play, item).Position.x == 0.0f);
    float y = 0;
    for (auto&& [e, t] : registry->view<TransformComponent>().each())
        if (t.Position.x == 100) y = t.Position.y;
    CHECK(y == 1.0f);   // copied after OnStart moved the original, not started yet
    runtime.Tick(kFrame);
    for (auto&& [e, t] : registry->view<TransformComponent>().each())
        if (t.Position.x == 100) {
            CHECK(t.Position.y == 2.0f);
            CHECK(t.Position.z == 1.0f);
        }
    CHECK_FALSE(runtime.IsPaused());
}

TEST_CASE("scripts: destroy waits for the end of the tick, takes the children, and runs OnDestroy once") {
    Fixture f;
    // The counter is outside: x counts OnDestroy, y the updates after the Destroy call.
    f.Write("Dier.as", R"(
        class Dier {
            void OnUpdate(float) {
                if (entity.transform.position.x != 1) return;
                Entity me = entity;
                me.Destroy();
                me.Destroy();
                Find("child").Destroy();
                Entity copy = me.Clone();
                copy.transform.position.x = 0;
                copy.Destroy();
                if (me.valid) Find("counter").transform.position.y += 1;
            }
            void OnDestroy() {
                Find("counter").transform.position.x += 1;
                entity.Destroy();
            }
        })");
    Entity counter = f.Add("counter", {});
    Entity parent = f.Add("parent", { "Dier.as" });
    Entity child = f.Add("child", { "Dier.as" });
    f.Edit->SetParent(child, parent);
    parent.GetComponent<TransformComponent>().Position.x = 1;

    ScriptRuntime runtime;
    const Ref<Scene> play = Scene::Copy(f.Edit);
    runtime.Start(play);
    runtime.Tick(kFrame);
    CHECK(Count(*play) == 1);   // the two clones too
    CHECK(Twin(play, counter).Position.x == 2.0f);
    CHECK(Twin(play, counter).Position.y == 1.0f);
    runtime.Tick(kFrame);
    runtime.Stop();
    CHECK(f.Logged("Scripts/Dier.as") == 0);
}

TEST_CASE("scripts: events reach every OnEvent after the tick's updates; replies wait a tick") {
    Fixture f;
    f.Write("Ear.as", R"(
        class Ear {
            void OnEvent(const string &in name, Entity sender, float value) {
                if (name == "hit") {
                    entity.transform.position.x += value;
                    entity.transform.position.y = sender.transform.position.z;
                    SendEvent("echo");
                } else {
                    entity.transform.position.z += 1;
                }
            }
        })");
    f.Write("Mouth.as", "class Mouth { void OnUpdate(float) { if (entity.transform.position.z == 0) { "
                        "SendEvent(\"hit\", 2); entity.transform.position.z = 5; } } }");
    Entity ear = f.Add("ear", { "Ear.as" });   // updated before the sender
    Entity mouth = f.Add("mouth", { "Mouth.as" });

    ScriptRuntime runtime;
    const Ref<Scene> play = Scene::Copy(f.Edit);
    runtime.Start(play);
    runtime.Tick(kFrame);
    CHECK(Twin(play, ear).Position == glm::vec3(2, 5, 0));
    runtime.Tick(kFrame);
    CHECK(Twin(play, ear).Position == glm::vec3(2, 5, 1));
    CHECK_FALSE(runtime.IsPaused());
}

TEST_CASE("scripts: timers follow Play time, stop while paused, and end with their entity") {
    Fixture f;
    f.Write("Timed.as", R"(
        class Timed {
            void OnStart() {
                Invoke("Once", 0.1f);
                InvokeRepeating("Again", 0.05f, 0.05f);
                Invoke("Never", 0.05f);
                CancelInvoke("Never");
                Invoke("Die", 0.22f);
                Invoke("Once", 0.3f);
            }
            void Once() { entity.transform.position.x += 1; }
            private void Again() { entity.transform.position.y += 1; }
            void Never() { entity.transform.position.z += 1; }
            void Die() { entity.Destroy(); }
        })");
    Entity e = f.Add("e", { "Timed.as" });

    ScriptRuntime runtime;
    const Ref<Scene> play = Scene::Copy(f.Edit);
    runtime.Start(play);
    const auto run = [&](int ticks) { for (int i = 0; i < ticks; ++i) runtime.Tick(kFrame); };
    run(4);   // 0.067 s
    CHECK(Twin(play, e).Position == glm::vec3(0, 1, 0));
    runtime.SetPaused(true);
    run(60);
    CHECK(Twin(play, e).Position == glm::vec3(0, 1, 0));
    runtime.SetPaused(false);
    run(3);   // 0.117 s
    CHECK(Twin(play, e).Position == glm::vec3(1, 2, 0));
    run(30);
    CHECK(Count(*play) == 0);
    CHECK(f.Logged("Scripts/Timed.as") == 0);
}

TEST_CASE("scripts: clones, events and timers without end are capped, logged and pause") {
    std::string body, what;
    SUBCASE("clones") { body = "while (true) entity.Clone();"; what = "Too many clones"; }
    SUBCASE("events") { body = "while (true) SendEvent(\"e\");"; what = "Too many events"; }
    SUBCASE("timers") { body = "while (true) Invoke(\"OnStart\", 1);"; what = "Too many timers"; }
    SUBCASE("event calls") { body = "for (int i = 0; i < 1000; ++i) SendEvent(\"e\"); "
                                    "for (int i = 0; i < 30; ++i) entity.Clone();"; what = "Too many event calls"; }
    SUBCASE("no such method") { body = "Invoke(\"Nope\", 1);"; what = "no method 'void Nope()'"; }
    SUBCASE("interval") { body = "InvokeRepeating(\"OnStart\", 1, 0);"; what = "interval must be above 0"; }
    Fixture f;
    f.Write("Greedy.as", "class Greedy { void OnStart() { " + body + " } void OnEvent(const string &in, Entity, float) {} }");
    f.Add("e", { "Greedy.as" });

    ScriptRuntime runtime;
    const Ref<Scene> play = Scene::Copy(f.Edit);
    runtime.Start(play);
    runtime.Tick(kFrame);
    if (what == "Too many event calls") {   // 30 clones and the original, 1000 events each
        CHECK_FALSE(runtime.IsPaused());
        runtime.Tick(kFrame);               // the clones start and send 1000 events each, over the cap
        CHECK(f.Logged("Too many events:") >= 1);
        CHECK(f.Logged("Too many event calls") == 1);
    } else {
        CHECK(f.Logged(what) == 1);
    }
    CHECK(runtime.IsPaused());
    CHECK(Count(*play) <= 1 + static_cast<int>(ScriptRuntime::kMaxClonesPerTick));
}

TEST_CASE("scripts: math, and new temporaries passed where the compiler has had trouble") {
    Fixture f;
    f.Write("Math.as", R"(
        class Math {
            void OnStart() {
                bool ok = length(vec3(0, 3, 4)) == 5 && distance(vec2(1, 1), vec2(4, 5)) == 5
                          && normalize(vec3(0, 0, 2)) == vec3(0, 0, 1) && normalize(vec4()) == vec4()
                          && sqrt(4) == 2 && abs(-1) == 1 && closeTo(sin(0), 0) && floor(1.5) == 1;
                int a = parseInt("7", 10);
                double b = parseFloat("1", Find("e").transform.position.x);
                double c = parseFloat("1", entity.Clone().transform.position.x);
                entity.transform.position = entity.Clone().transform.position;
                entity.transform.position = Find("e").transform.position + vec3(0, 0, 0);
                entity.transform.position = vec3();   // parseFloat wrote its count into x
                entity.transform.position.x += ok && a == 7 ? 1 : -1;
            }
        })");
    Entity e = f.Add("e", { "Math.as" });
    ScriptRuntime runtime;
    const Ref<Scene> play = Scene::Copy(f.Edit);
    runtime.Start(play);
    runtime.Tick(kFrame);
    CHECK(Twin(play, e).Position.x == 1.0f);
    CHECK_FALSE(runtime.IsPaused());

    ScriptEngine engine;   // outside a run
    REQUIRE(engine.Build("a", "Entity target = Find(\"e\"); void f(Entity e, float) { e.Destroy(); }"));
    CHECK_FALSE(Call(engine, "a", "f", {}, 0.0f));
    CHECK(engine.GetError().find("Only a running game") != std::string::npos);
}

TEST_CASE("scripts: OnDestroy at Stop may clone and use the copy") {
    Fixture f;
    f.Write("Debris.as", "class Debris { void OnDestroy() { Entity d = entity.Clone(); d.transform.position.x = 1; "
                         "d.Destroy(); SendEvent(\"gone\"); } void OnUpdate(float) {} }");
    f.Add("e", { "Debris.as" });
    ScriptRuntime runtime;
    runtime.Start(Scene::Copy(f.Edit));
    runtime.Tick(kFrame);
    runtime.Stop();
    CHECK(f.Logged("Scripts/Debris.as") == 0);
}

TEST_CASE("scripts: entities compare by identity, destroyed and empty ones too") {
    Fixture f;
    f.Write("Same.as", R"(
        class Same {
            Entity old; int tick = 0;
            void OnUpdate(float) {
                if (++tick == 1) {
                    old = Find("other");
                    bool ok = entity == Find("e") && !(entity != Find("e")) && entity != old && entity != Entity()
                              && Entity() == Entity() && Find("nobody") == Entity() && entity.Clone() != entity;
                    entity.transform.position.x = ok ? 1 : -1;
                    old.Destroy();
                } else {
                    bool ok = !old.valid && old == old && old != Entity() && old != entity && old != entity.Clone();
                    entity.transform.position.y = ok ? 1 : -1;
                }
            }
            void OnEvent(const string &in name, Entity sender, float) {
                if (sender == entity) entity.transform.position.z += 1;
            }
            void OnStart() { SendEvent("hi"); }
        })");
    Entity e = f.Add("e", { "Same.as" });
    f.Add("other", {});
    ScriptRuntime runtime;
    const Ref<Scene> play = Scene::Copy(f.Edit);
    runtime.Start(play);
    runtime.Tick(kFrame);
    runtime.Tick(kFrame);
    CHECK(Twin(play, e).Position == glm::vec3(1, 1, 1));
    CHECK_FALSE(runtime.IsPaused());
}

TEST_CASE("scripts: Find keeps returning the original after older entities are destroyed") {
    Fixture f;
    f.Write("Finder.as", R"(
        class Finder {
            Entity orb; int tick = 0;
            void OnUpdate(float) {
                if (++tick == 1) {
                    orb = Find("orb");
                    orb.Clone();
                    Find("junk").Destroy();
                } else {
                    entity.transform.position.x = Find("orb") == orb ? 1 : -1;
                }
            }
        })");
    f.Add("junk", {});
    Entity orb = f.Add("orb", {});
    Entity d = f.Add("d", { "Finder.as" });

    ScriptRuntime runtime;
    const Ref<Scene> play = Scene::Copy(f.Edit);
    runtime.Start(play);
    runtime.Tick(kFrame);
    runtime.Tick(kFrame);
    CHECK(Twin(play, d).Position.x == 1.0f);

    // The pools are reordered now; a copy keeps who is older.
    const Ref<Scene> copy = Scene::Copy(play);
    const UUID original = orb.GetComponent<IDComponent>().ID;
    auto registry = copy->GetEntityRegistry().lock();
    const auto order = [&](entt::entity e) { return registry->get<CreationOrderComponent>(e).Index; };
    int orbs = 0;
    for (auto&& [entity, tag] : registry->view<TagComponent>().each())
        if (tag.Tag == "orb" && registry->get<IDComponent>(entity).ID != original) {
            ++orbs;
            CHECK(order(entity) > order(copy->FindEntityByUUID(original)));
        }
    CHECK(orbs == 1);
    CHECK(order(copy->AddEntity("new")) > order(copy->FindEntityByUUID(d.GetComponent<IDComponent>().ID)));
}

// ---- What the editor does: read defaults, make and open script files ----

TEST_CASE("script editor: defaults are read by type, in order, without touching a scene") {
    const ScriptDefaults read = ReadScriptDefaults("Scripts/All.as", R"(
        class All {
            bool b = true; int i = -3; uint u = 4; float f = 1.5f; double d = 2.5;
            string s = "null"; vec2 v2; vec3 v3 = vec3(1, 2, 3); vec4 v4;
            Entity target; Entity self = entity; Mesh mesh; Material material;
            private int hidden = 1; protected int alsoHidden = 2;
            float startX = entity.transform.position.x;
            All() { entity.transform.position.x = 5; }
        })");
    REQUIRE(read.Error == "");
    std::string got;
    for (const ScriptField& field : read.Fields) got += field.Type + " " + field.Name + "=" + field.Value + ";";
    CHECK(got == "bool b=true;int i=-3;uint u=4;float f=1.5;double d=2.5;string s=null;vec2 v2=[0, 0];"
                 "vec3 v3=[1, 2, 3];vec4 v4=[0, 0, 0, 0];Entity target=;Entity self=;Mesh mesh=;Material material=;"
                 "float startX=0;");
}

TEST_CASE("script editor: a script whose defaults can't be read says why and ends") {
    CHECK(ReadScriptDefaults("Scripts/Bad.as", "class Bad { int x = ; }").Error.find("Scripts/Bad.as:1") == 0);
    CHECK(ReadScriptDefaults("Scripts/Loop.as", "class Loop { int x; Loop() { while (true) {} } }").Error.find("too long")
          != std::string::npos);
    CHECK(ReadScriptDefaults("Scripts/G.as", "int F() { while (true) {} return 0; } int g = F(); class G {}").Error != "");
    CHECK(ReadScriptDefaults("Scripts/Play.as", "class Play { Play() { SendEvent(\"x\"); } }").Error != "");
}

TEST_CASE("script editor: New > Script writes a template that compiles") {
    Fixture f;
    fs::path first, second;
    REQUIRE(CreateScript(first) == "");
    REQUIRE(CreateScript(second) == "");
    CHECK(first.filename() == "NewScript.as");
    CHECK(second.filename() == "NewScript1.as");
    std::ifstream file(second);
    const std::string code{ std::istreambuf_iterator<char>(file), {} };
    const ScriptDefaults read = ReadScriptDefaults("Scripts/NewScript1.as", code);
    CHECK(read.Error == "");
    REQUIRE(read.Fields.size() == 1);
    CHECK(read.Fields[0].Name == "speed");

    f.Add("one", { "NewScript1.as" });
    ScriptRuntime runtime;
    runtime.Start(Scene::Copy(f.Edit));
    runtime.Tick(kFrame);
    CHECK_FALSE(runtime.IsPaused());
    CHECK(f.Logged("[Script]") == 0);   // neither an error nor a callback declared wrongly
}

TEST_CASE("script editor: values and references hold after save and reopen") {
    Fixture f;
    f.Write("Ref.as", "class Ref { Entity other; Mesh mesh; float speed = 1; string s = \"d\";"
                      " void OnStart() { if (other.valid && mesh.valid) entity.transform.position.x = speed; } }");
    Entity target = f.Add("target", {});
    Entity one = f.Add("one", { "Ref.as" });
    const std::string id = target.GetComponent<IDComponent>().ID.ToString();
    const std::string cube = f.Manager.RegisterPrimitive("Cube", AssetType::Mesh, [] { return CreateRef<Mesh>(); }).ToString();
    one.GetComponent<ScriptComponent>().Scripts[0].Fields = {
        { "other", "Entity", id }, { "mesh", "Mesh", cube }, { "speed", "float", "7" }, { "s", "string", "[1, 2]" } };

    const fs::path file = f.Dir.Path() / "Project/Assets/held.ehscene";
    REQUIRE(SceneSerializer(f.Edit).Serialize(file));
    const Ref<Scene> reopened = CreateRef<Scene>();
    REQUIRE(SceneSerializer(reopened).Deserialize(file));
    const auto saved = reopened->FindEntityByUUID(one.GetComponent<IDComponent>().ID).GetComponent<ScriptComponent>();
    REQUIRE(saved.Scripts.size() == 1);
    REQUIRE(saved.Scripts[0].Fields.size() == 4);
    CHECK(saved.Scripts[0].Fields[0].Value == id);
    CHECK(saved.Scripts[0].Fields[3].Value == "[1, 2]");

    ScriptRuntime runtime;
    const Ref<Scene> play = Scene::Copy(reopened);
    runtime.Start(play);
    runtime.Tick(kFrame);
    CHECK(Twin(play, one).Position.x == doctest::Approx(7.0f));
}

#if defined(ECHELON_PLATFORM_LINUX) || defined(__linux__)
namespace {
    struct EnvironmentGuard {
        std::string Name;
        std::optional<std::string> Old;
        EnvironmentGuard(const char* name, const std::string& value) : Name(name) {
            if (const char* old = std::getenv(name)) Old = old;
            ::setenv(name, value.c_str(), 1);
        }
        ~EnvironmentGuard() {
            if (Old) ::setenv(Name.c_str(), Old->c_str(), 1);
            else ::unsetenv(Name.c_str());
        }
    };
}

TEST_CASE("script editor: opening passes the file as one argument and keeps the AppImage's environment back") {
    Fixture f;
    const fs::path script = f.Write("-a b;$(touch pwned) 'q'.as", "class A {}");
    const fs::path tools = f.Dir.Path() / "tools", out = f.Dir.Path() / "out";
    f.Dir.Write("tools/xdg-mime", "#!/bin/sh\necho fake.desktop\n");
    f.Dir.Write("tools/gtk-launch", "#!/bin/sh\n{ for a; do echo \"arg:$a\"; done; echo \"appimage:${APPIMAGE-unset}\";"
                                    " echo \"libs:$LD_LIBRARY_PATH\"; } > '" + out.string() + ".part'\n"
                                    "/bin/mv '" + out.string() + ".part' '" + out.string() + "'\n");
    for (const char* tool : { "xdg-mime", "gtk-launch" })
        fs::permissions(tools / tool, fs::perms::owner_all);

    // As inside an AppImage mounted where this binary is.
    const fs::path mount = fs::read_symlink("/proc/self/exe").parent_path();
    const EnvironmentGuard path("PATH", tools.string());
    const EnvironmentGuard image("APPIMAGE", script.string()), appdir("APPDIR", mount.string());
    const EnvironmentGuard libs("LD_LIBRARY_PATH", (mount / "lib").string() + ":/keep");

    CHECK(OpenScript(tools / "gtk-launch") != "");   // not a script
    f.Dir.Write("outside.as", "class A {}");
    fs::create_symlink(f.Dir.Path() / "outside.as", f.Dir.Path() / "Project/Assets/Scripts/link.as");
    CHECK(OpenScript(f.Dir.Path() / "Project/Assets/Scripts/link.as") != "");
    CHECK_FALSE(fs::exists(out));

    REQUIRE(OpenScript(script) == "");
    for (int i = 0; i < 500 && !fs::exists(out); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    std::ifstream file(out);
    const std::string got{ std::istreambuf_iterator<char>(file), {} };
    CHECK(got == "arg:fake.desktop\narg:" + fs::canonical(script).string() + "\nappimage:unset\nlibs:/keep\n");
}
#endif

// ---- Hot reload ----

namespace {
    /** @brief A save, as the file watcher reports it. */
    void Save(Fixture& f, const std::string& name, const std::string& code) {
        f.Write(name, code);
        REQUIRE(f.Manager.ReloadAsset(f.Manager.GetHandle("Scripts/" + name)));
    }

    // x: what OnUpdate shows, y: OnStart calls, z: OnDestroy calls.
    std::string Counter(const std::string& show, const std::string& extra = "") {
        return "class Counter { int n = 0; " + extra + "\n"
               "void OnStart() { entity.transform.position.y += 1; }\n"
               "void OnUpdate(float) { n += 1; entity.transform.position.x = " + show + "; }\n"
               "void OnDestroy() { entity.transform.position.z += 1; } }";
    }
}

TEST_CASE("reload: new code, same values, no OnStart or OnDestroy; a broken edit keeps the old code") {
    Fixture f;
    f.Write("Counter.as", Counter("n"));
    f.Write("Other.as", "class Other { private int n = 0; void OnUpdate(float) { entity.transform.rotation.x = ++n; } }");
    Entity e = f.Add("e", { "Counter.as", "Other.as" });

    ScriptRuntime runtime;
    const Ref<Scene> play = Scene::Copy(f.Edit);
    runtime.Start(play);
    const TransformComponent& at = Twin(play, e);
    runtime.Tick(kFrame);
    runtime.Tick(kFrame);
    CHECK(at.Position.x == 2.0f);

    Save(f, "Counter.as", Counter("n * 100"));
    runtime.Tick(kFrame);
    CHECK(at.Position == glm::vec3(300.0f, 1.0f, 0.0f));
    CHECK(at.Rotation.x == 3.0f);   // another script keeps even its private state

    // Each of these is reported once and changes nothing.
    float expected = 300.0f;
    for (const std::string& broken : {
             std::string("class Counter {\n\n nonsense; }"),
             std::string("void f() {}"),
             std::string("class Counter { int zero = 0;\n Counter() { int x = 1 / zero; } }"),
             std::string("class Counter {\n ~Counter() {} }") }) {
        CAPTURE(broken);
        const int before = f.Logged("the old code keeps running");
        const int errors = f.Logged("Scripts/Counter.as");
        Save(f, "Counter.as", broken);
        runtime.Tick(kFrame);
        runtime.Tick(kFrame);
        CHECK(f.Logged("the old code keeps running") == before + 1);
        CHECK(f.Logged("Scripts/Counter.as") >= errors + 2);   // why, and the line above
        CHECK(at.Position.x == (expected += 200.0f));
        CHECK_FALSE(runtime.IsPaused());
    }
    CHECK(f.Logged("Scripts/Counter.as:3: ") >= 1);

    Save(f, "Counter.as", Counter("-n"));
    runtime.Tick(kFrame);
    CHECK(at.Position == glm::vec3(-(expected / 100.0f + 1.0f), 1.0f, 0.0f));
    runtime.Stop();
    CHECK(at.Position.z == 1.0f);
}

TEST_CASE("reload: a script that never compiled, or failed to construct, starts once fixed") {
    Fixture f;
    f.Write("Counter.as", "class Counter { nonsense; }");
    f.Write("Ctor.as", "class Ctor { int zero = 0; Ctor() { int x = 1 / zero; } }");
    Entity e = f.Add("e", { "Counter.as" });
    Entity c = f.Add("c", { "Ctor.as" });

    ScriptRuntime runtime;
    const Ref<Scene> play = Scene::Copy(f.Edit);
    runtime.Start(play);
    runtime.Tick(kFrame);
    CHECK(runtime.IsPaused());   // the constructor

    // Fixed while paused: compiled there, and nothing runs before Resume.
    Save(f, "Counter.as", Counter("n"));
    Save(f, "Ctor.as", "class Ctor { void OnStart() { entity.transform.position.y += 1; } }");
    runtime.Tick(kFrame);
    CHECK(Twin(play, e).Position == glm::vec3(0.0f));
    runtime.SetPaused(false);
    runtime.Tick(kFrame);
    runtime.Tick(kFrame);
    CHECK_FALSE(runtime.IsPaused());
    CHECK(Twin(play, e).Position == glm::vec3(2.0f, 1.0f, 0.0f));
    CHECK(Twin(play, c).Position.y == 1.0f);

    // Failing while it runs: the fix takes over, and Resume does not pause again.
    Save(f, "Counter.as", Counter("n / (n - n)"));
    runtime.Tick(kFrame);
    CHECK(runtime.IsPaused());
    Save(f, "Counter.as", Counter("n + 10"));
    runtime.SetPaused(false);
    runtime.Tick(kFrame);
    CHECK_FALSE(runtime.IsPaused());
    CHECK(Twin(play, e).Position == glm::vec3(14.0f, 1.0f, 0.0f));
}

TEST_CASE("reload: fields, methods, timers, events and clones that change under it") {
    Fixture f;
    const std::string v1 = R"(
        class A {
            float kept = 0; int retyped = 0; string removed = "no"; Entity target;
            void OnStart() { kept = 5; retyped = 7; removed = "yes"; }
            void Tick() { entity.transform.position.x += 1; }
            void Once() { entity.transform.position.y += 1; }
            bool asked = false;
            void OnUpdate(float) {
                if (asked) return;
                asked = true;
                target = Find("target");
                InvokeRepeating("Tick", 0, 0.001f);
                InvokeRepeating("Once", 0, 0.001f);
                SendEvent("ping", 3);
                if (entity == Find("e")) entity.Clone();
            }
            void OnEvent(const string &in name, Entity sender, float value) {
                if (name == "ping") SendEvent("pong", value);
                else entity.transform.rotation.z += value;
            }
        })";
    f.Write("A.as", v1);
    Entity target = f.Add("target", {});
    Entity e = f.Add("e", { "A.as" });

    ScriptRuntime runtime;
    const Ref<Scene> play = Scene::Copy(f.Edit);
    runtime.Start(play);
    runtime.Tick(kFrame);   // a clone and a "pong" are waiting
    const TransformComponent& at = Twin(play, e);

    Save(f, "A.as", R"(
        class A {
            float kept = 0; string retyped = "new"; Entity target; bool asked = false; int added = 4;
            void Tick() { entity.transform.position.x += 10; }
            void OnEvent(const string &in name, Entity sender, float value) {
                if (name == "pong") entity.transform.rotation.z += value;
            }
            void OnDestroy() {
                if (kept == 5 && retyped == "new" && added == 4 && asked && target.valid)
                    entity.transform.scale.x = 2;
            }
        })");
    runtime.Tick(kFrame);
    runtime.Tick(kFrame);
    CHECK_FALSE(runtime.IsPaused());
    CHECK(at.Position.x == 20.0f);   // the timer goes on, with the new method
    CHECK(at.Position.y == 0.0f);    // its method is gone
    CHECK(at.Rotation.z == 3.0f);    // the event sent before the reload
    CHECK(f.Logged("does not fit 'retyped'") >= 1);

    int entities = 0;
    for (const auto entity : play->GetEntityRegistry().lock()->view<ScriptComponent>()) { (void)entity; ++entities; }
    CHECK(entities == 3);   // e, its clone and target (with no scripts)
    runtime.Stop();
    CHECK(at.Scale.x == 2.0f);
}

TEST_CASE("reload: a save that renames a file over the script is seen") {
    Fixture f;
    f.Manager.Init();   // starts the watcher
    f.Write("Counter.as", Counter("n"));
    Entity e = f.Add("e", { "Counter.as" });
    ScriptRuntime runtime;
    const Ref<Scene> play = Scene::Copy(f.Edit);
    runtime.Start(play);
    runtime.Tick(kFrame);

    for (const char* show : { "n * 100", "n * 1000" }) {   // twice: the watch outlives the old file
        const int before = f.Logged("Hot-reloaded");
        const fs::path temp = f.Write("Counter.as.tmp", Counter(show));
        fs::rename(temp, temp.parent_path() / "Counter.as");
        for (int i = 0; i < 200 && f.Logged("Hot-reloaded") == before; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            f.Manager.Update();
        }
        runtime.Tick(kFrame);
    }
    CHECK(Twin(play, e).Position == glm::vec3(3000.0f, 1.0f, 0.0f));
    runtime.Stop();
    f.Manager.Shutdown();
}

TEST_CASE("scripts: the sample project's demo can be played to the end") {
    Fixture f;
    const fs::path project = f.Dir.Path() / "Sample";
    fs::copy(fs::path(ECHELON_REPO_DIR) / "DefaultProject", project, fs::copy_options::recursive);
    f.Manager.Shutdown();
    f.Manager.RegisterImporter(CreateRef<ScriptImporter>());
    f.Manager.RegisterImporter(CreateRef<InputImporter>());
    REQUIRE(Project::Open(project));
    const Ref<Scene> scene = CreateRef<Scene>("Sample");
    REQUIRE(SceneSerializer(scene).Deserialize(project / "Scenes/Default.ehscene"));

    Entity monkey, spot;
    std::vector<std::pair<UUID, glm::vec3>> spheres;
    for (auto&& [handle, tag] : scene->GetEntityRegistry().lock()->view<TagComponent>().each()) {
        Entity entity(handle, CreateWeakRef(scene));
        if (tag.Tag == "Monkey") monkey = entity;
        if (tag.Tag == "Spot") spot = entity;
        if (tag.Tag.starts_with("Sphere_"))
            spheres.emplace_back(entity.GetComponent<IDComponent>().ID, entity.GetComponent<TransformComponent>().Position);
    }
    REQUIRE(monkey);
    REQUIRE(spot);
    REQUIRE(spheres.size() == 5);

    FakeInput input;
    ScriptRuntime runtime;
    runtime.SetInputEnabled(true);
    runtime.Start(scene);
    runtime.Tick(kFrame);
    runtime.Tick(kFrame);
    // Player.as moves by the Move action: W is away from the camera, D to the right.
    const glm::vec3 before = monkey.GetComponent<TransformComponent>().Position;
    input.Keys = { Key::W, Key::D };
    runtime.Tick(kFrame);
    const glm::vec3 step = monkey.GetComponent<TransformComponent>().Position - before;
    CHECK(step.x == doctest::Approx(6.0f * kFrame * 0.70710678f));
    CHECK(step.z == doctest::Approx(-6.0f * kFrame * 0.70710678f));
    input.Keys.clear();
    const float rest = spot.GetComponent<LightComponent>().Intensity;
    for (const auto& [id, at] : spheres) {
        monkey.GetComponent<TransformComponent>().Position = { at.x, 1.0f, at.z };
        runtime.Tick(kFrame);
        CHECK_FALSE(static_cast<bool>(scene->FindEntityByUUID(id)));
    }
    CHECK(spot.GetComponent<LightComponent>().Intensity > rest * 3);
    for (int i = 0; i < 2; ++i) runtime.Tick(kFrame);   // Won is sent from OnEvent, so it waits a tick
    CHECK(f.Logged("collected them all") == 1);
    const glm::vec3 colour = spot.GetComponent<LightComponent>().Color;
    for (int i = 0; i < 20; ++i) runtime.Tick(kFrame);
    CHECK(spot.GetComponent<LightComponent>().Color != colour);
    CHECK_FALSE(runtime.IsPaused());
    runtime.Stop();
}
