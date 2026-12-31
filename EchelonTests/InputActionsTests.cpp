#include <doctest.h>

#include "CountLogged.hpp"
#include "FakeInput.hpp"
#include "TempDir.hpp"

#include "Asset/AssetManager.hpp"
#include "Asset/Importers/Input/InputImporter.hpp"
#include "Asset/Importers/Script/ScriptImporter.hpp"
#include "Echelon/Events/KeyEvents.hpp"
#include "Echelon/Events/MouseEvent.hpp"
#include "Core/FileUtils.hpp"
#include "ECS/Components.hpp"
#include "Logger/LogBuffer.hpp"
#include "Project/Project.hpp"
#include "Scene/Scene.hpp"
#include "Script/ScriptRuntime.hpp"

#include <chrono>
#include <thread>

using namespace Echelon;

namespace {
    constexpr float kDt = 1.0f / 60.0f;

    InputBinding Bind(const std::string& name, InputDirection as = InputDirection::None) {
        InputBinding binding;
        bool found = false;
        for (const NamedInput& input : NamedInputs())
            if (input.Name == name) { binding.Input = input.Source; found = true; }
        REQUIRE(found);
        binding.As = as;
        return binding;
    }

    /** @brief A backend, the frame's input and one action called "a". */
    struct Rig {
        FakeInput    Backend;
        InputState   State;
        InputActions Actions;

        void Use(ActionType type, std::vector<InputBinding> bindings) {
            Actions.SetActions({ { "a", type, std::move(bindings) } });
        }
        void Frame(float dt = kDt) { State.Update(); Actions.Update(State, dt); }
        void Down(KeyCode key) { Backend.Keys.insert(key); State.OnEvent(KeyPressedEvent(key, 0)); }
        void Up(KeyCode key)   { Backend.Keys.erase(key);  State.OnEvent(KeyReleasedEvent(key)); }

        // "PHR": pressed, held, released; '-' for not.
        std::string Is(int pad = -1) const {
            return { Actions.Pressed("a", pad) ? 'P' : '-', Actions.Held("a", pad) ? 'H' : '-',
                     Actions.Released("a", pad) ? 'R' : '-' };
        }
    };
}

TEST_CASE("actions: a button is pressed, held and released; a tap inside a frame is both") {
    Rig r;
    r.Use(ActionType::Button, { Bind("Space") });
    r.Frame();
    CHECK(r.Is() == "---");
    r.Down(Key::Space); r.Frame();
    CHECK(r.Is() == "PH-");
    r.Frame();
    CHECK(r.Is() == "-H-");
    r.Up(Key::Space); r.Frame();
    CHECK(r.Is() == "--R");
    r.Frame();
    CHECK(r.Is() == "---");
    r.Down(Key::Space); r.Up(Key::Space); r.Frame();
    CHECK(r.Is() == "P-R");
    CHECK_FALSE(r.Actions.Pressed("nothing"));
    CHECK(r.Actions.Axis("a") == 0.0f);   // a button is no axis
    CHECK_FALSE(r.Actions.Pressed("a", 4));
    CHECK_FALSE(r.Actions.Pressed("a", -2));
}

TEST_CASE("actions: a second binding neither presses again nor releases while the first is held") {
    Rig r;
    r.Use(ActionType::Button, { Bind("Space"), Bind("W") });
    r.Down(Key::Space); r.Frame();
    r.Down(Key::W); r.Frame();
    CHECK(r.Is() == "-H-");
    r.Up(Key::W); r.Down(Key::W); r.Up(Key::W); r.Frame();   // tapped beside it
    CHECK(r.Is() == "-H-");
    r.Down(Key::W); r.Frame();
    r.Up(Key::Space); r.Frame();
    CHECK(r.Is() == "-H-");
    r.Up(Key::W); r.Frame();
    CHECK(r.Is() == "--R");
}

TEST_CASE("actions: closed input releases; what is still held on reopening is held, not pressed") {
    Rig r;
    r.Use(ActionType::Button, { Bind("Space") });
    r.Down(Key::Space); r.Frame();
    r.State.SetOpen(false); r.Frame();
    CHECK(r.Is() == "--R");
    r.State.SetOpen(true); r.Frame();
    CHECK(r.Is() == "-H-");

    r.State.SetOpen(false); r.State.SetOpen(true); r.Frame();   // closed and reopened between frames
    CHECK(r.Is() == "-HR");
    r.Up(Key::Space); r.Frame();
    CHECK(r.Is() == "--R");
}

TEST_CASE("actions: Hold counts after its time, only for a press it saw") {
    Rig r;
    InputBinding hold = Bind("E");
    hold.Trigger = InputTrigger::Hold;   // Time 0: 0.4 s
    r.Use(ActionType::Button, { hold });
    r.Down(Key::E); r.Frame();
    for (int i = 1; i < 24; ++i) { r.Frame(); CHECK(r.Is() == "---"); }
    r.Frame();
    CHECK(r.Is() == "PH-");
    r.Frame();
    CHECK(r.Is() == "-H-");
    r.Up(Key::E); r.Frame();
    CHECK(r.Is() == "--R");

    r.Down(Key::E); r.Frame(0.3f); r.Up(Key::E); r.Frame(0.3f);   // too short
    CHECK(r.Is() == "---");
    r.Down(Key::E); r.Frame(); r.Frame(0.5f);
    CHECK(r.Is() == "PH-");
    r.State.SetOpen(false); r.State.SetOpen(true);
    r.Frame(1.0f);
    CHECK(r.Is() == "--R");
    r.Frame(1.0f);
    CHECK(r.Is() == "---");   // still down, but no press
}

TEST_CASE("actions: DoubleTap counts the second press within its time") {
    Rig r;
    InputBinding twice = Bind("D");
    twice.Trigger = InputTrigger::DoubleTap;
    twice.Time = 0.3f;
    r.Use(ActionType::Button, { twice });
    const auto tap = [&](float dt) { r.Down(Key::D); r.Up(Key::D); r.Frame(dt); };

    tap(kDt);
    CHECK(r.Is() == "---");
    r.Down(Key::D); r.Frame(0.2f);
    CHECK(r.Is() == "PH-");
    r.Frame();
    CHECK(r.Is() == "-H-");
    r.Up(Key::D); r.Frame();
    CHECK(r.Is() == "--R");

    r.Down(Key::D); r.Frame(0.1f);   // the third press starts over
    CHECK(r.Is() == "---");
    r.Up(Key::D); r.Frame(0.4f);
    tap(kDt);                        // too late after the last one
    CHECK(r.Is() == "---");
    tap(0.1f);                       // two taps, each inside a frame
    CHECK(r.Is() == "P-R");
}

TEST_CASE("actions: keys add up to at most length 1; invert, sensitivity and Negative apply") {
    Rig r;
    r.Use(ActionType::Axis2, { Bind("W", InputDirection::Up), Bind("D", InputDirection::Right),
                               Bind("S", InputDirection::Down) });
    r.Down(Key::W); r.Down(Key::D); r.Frame();
    CHECK(r.Actions.Axis2("a").x == doctest::Approx(0.70710678f));
    CHECK(r.Actions.Axis2("a").y == doctest::Approx(0.70710678f));
    r.Down(Key::S); r.Frame();
    CHECK(r.Actions.Axis2("a") == glm::vec2(1.0f, 0.0f));

    InputBinding fast = Bind("W", InputDirection::Negative);
    fast.Sensitivity = 3.0f;
    InputBinding back = Bind("S");
    back.Invert = true;
    r.Backend.Keys.clear();
    r.Use(ActionType::Axis1, { fast, back });
    r.Down(Key::W); r.Frame();
    CHECK(r.Actions.Axis("a") == doctest::Approx(-3.0f));
    r.Up(Key::W); r.Down(Key::S); r.Frame();
    CHECK(r.Actions.Axis("a") == doctest::Approx(-1.0f));
}

TEST_CASE("actions: mouse and wheel times dt give the distance; up is +y; dt 0 is nothing") {
    Rig r;
    r.Use(ActionType::Axis2, { Bind("Mouse"), Bind("Wheel", InputDirection::Right) });
    r.Frame();
    r.Backend.X = 30; r.Backend.Y = 40;
    r.State.OnEvent(MouseScrolledEvent(0, 2));
    r.Frame(0.1f);
    CHECK(r.Actions.Axis2("a").x * 0.1f == doctest::Approx(32.0f));
    CHECK(r.Actions.Axis2("a").y * 0.1f == doctest::Approx(-40.0f));   // the mouse moved down
    r.Backend.X = 60; r.Frame(0.0f);
    CHECK(r.Actions.Axis2("a") == glm::vec2(0.0f));
}

TEST_CASE("actions: the dead zone is round for a stick, and starts from zero") {
    Rig r;
    auto& axes = r.Backend.Pads[0].Axes;
    r.Use(ActionType::Axis2, { Bind("GamepadLeftStick") });
    r.Frame();
    axes[Gamepad::LeftX] = 0.1f; axes[Gamepad::LeftY] = 0.1f;   // length 0.14
    r.Frame();
    CHECK(r.Actions.Axis2("a") == glm::vec2(0.0f));
    axes[Gamepad::LeftX] = 0.575f; axes[Gamepad::LeftY] = 0.0f;
    r.Frame();
    CHECK(r.Actions.Axis2("a").x == doctest::Approx(0.5f));
    axes[Gamepad::LeftX] = 1.0f; axes[Gamepad::LeftY] = 1.0f;
    r.Frame();
    CHECK(glm::length(r.Actions.Axis2("a")) == doctest::Approx(1.0f));

    InputBinding trigger = Bind("GamepadLeftTrigger");
    trigger.DeadZone = 0.5f;
    r.Use(ActionType::Axis1, { trigger });
    axes[Gamepad::LeftTrigger] = 0.75f;
    r.Frame();
    CHECK(r.Actions.Axis("a") == doctest::Approx(0.5f));
}

TEST_CASE("actions: a controller number reads that controller only; no number reads everything") {
    Rig r;
    r.Backend.Pads[2] = {};
    r.Backend.Pads[5] = {};
    r.Use(ActionType::Button, { Bind("Space"), Bind("GamepadA") });
    r.Frame();
    r.Down(Key::Space); r.Frame();
    CHECK(r.Is() == "PH-");
    CHECK(r.Is(0) == "---");
    r.Up(Key::Space); r.Frame();
    r.Backend.Pads[5].Buttons[Gamepad::A] = true;
    r.Frame();
    CHECK(r.Is() == "PH-");
    CHECK(r.Is(0) == "---");
    CHECK(r.Is(1) == "PH-");
    r.Backend.Pads.erase(5);   // unplugged while held
    r.Frame();
    CHECK(r.Is() == "--R");
    CHECK(r.Is(1) == "--R");

    // Two controllers on one axis add up to at most 1; each number has its own.
    r.Backend.Pads[5] = {};
    r.Use(ActionType::Axis1, { Bind("GamepadLeftStickX") });
    r.Frame();
    r.Backend.Pads[2].Axes[Gamepad::LeftX] = 1.0f;
    r.Backend.Pads[5].Axes[Gamepad::LeftX] = 1.0f;
    r.Frame();
    CHECK(r.Actions.Axis("a") == doctest::Approx(1.0f));
    CHECK(r.Actions.Axis("a", 1) == doctest::Approx(1.0f));
    CHECK(r.Actions.Axis("a", 3) == 0.0f);
}

TEST_CASE("actions: two controllers are not one double tap") {
    Rig r;
    r.Backend.Pads[0] = {};
    r.Backend.Pads[1] = {};
    InputBinding twice = Bind("GamepadA");
    twice.Trigger = InputTrigger::DoubleTap;
    r.Use(ActionType::Button, { twice });
    r.Frame();
    r.Backend.Pads[0].Buttons[Gamepad::A] = true;  r.Frame();
    r.Backend.Pads[0].Buttons[Gamepad::A] = false; r.Frame();
    r.Backend.Pads[1].Buttons[Gamepad::A] = true;  r.Frame();
    CHECK(r.Is() == "---");
}

TEST_CASE("actions: a trigger or stick is a button from 0.5, and one pushed already is not a press") {
    Rig r;
    auto& axes = r.Backend.Pads[0].Axes;
    r.Use(ActionType::Button, { Bind("GamepadRightTrigger") });
    r.Frame();
    axes[Gamepad::RightTrigger] = 0.49f; r.Frame();
    CHECK(r.Is() == "---");
    axes[Gamepad::RightTrigger] = 0.5f; r.Frame();
    CHECK(r.Is() == "PH-");
    r.State.SetOpen(false); r.Frame();
    CHECK(r.Is() == "--R");
    r.State.SetOpen(true); r.Frame();
    CHECK(r.Is() == "-H-");
    r.State.SetOpen(false); r.State.SetOpen(true); r.Frame();
    CHECK(r.Is() == "-HR");

    // Other actions: the same.
    r.Use(ActionType::Button, { Bind("GamepadRightStickY", InputDirection::Negative) });
    axes[Gamepad::RightY] = -1.0f;
    r.Frame();
    CHECK(r.Is() == "-H-");
    axes[Gamepad::RightY] = 0.0f; r.Frame();
    CHECK(r.Is() == "--R");
    axes[Gamepad::RightY] = -1.0f; r.Frame();
    CHECK(r.Is() == "PH-");
}

TEST_CASE("input file: what is written reads back; the sample ships the defaults") {
    TempDir dir;
    std::vector<InputAction> actions = DefaultInputActions(), read;
    InputBinding odd = Bind("GamepadLeftTrigger", InputDirection::Negative);
    odd.DeadZone = 0.25f;
    odd.Sensitivity = -2.0f;
    odd.Invert = true;
    InputBinding hold = Bind("Escape");
    hold.Trigger = InputTrigger::Hold;
    hold.Time = 1.5f;
    actions.push_back({ "Odd: \"one\"", ActionType::Axis1, { odd } });
    actions.push_back({ "Charge", ActionType::Button, { hold } });
    actions.push_back({ "Empty", ActionType::Button, {} });

    std::string error;
    const fs::path file = dir.Path() / "Input.ehinput";
    REQUIRE_MESSAGE(WriteInputFile(file, actions, error), error);
    REQUIRE_MESSAGE(ReadInputFile(file, read, error), error);
    CHECK(read == actions);

    REQUIRE_MESSAGE(ReadInputFile(fs::path(ECHELON_REPO_DIR) / "DefaultProject/Assets/Input.ehinput", read, error), error);
    CHECK(read == DefaultInputActions());
}

TEST_CASE("input file: a broken one is refused with its line and never written over") {
    TempDir dir;
    const std::string head = "Version: 1\nActions:\n  - Name: a\n    Type: Button\n    Bindings:\n      - ";
    const std::string broken[] = {
        "", "plain text", "Version: 1\n", "Actions: [", head + "{Input: Nope}", head + "{Input: Mouse}",
        head + "{Input: Space, DeadZone: 1}", head + "{Input: Space, Time: x, Trigger: Hold}",
        head + "{Input: Space, Sensitivity: .nan}", head + "{Input: Space, As: Up}",
        head + "{Input: Space}\n  - Name: a\n    Type: Button", head + "{Input: Space}\n  - Name: b\n    Type: Knob",
        "Actions:\n  - {Name: a, Type: Axis2, Bindings: [{Input: W}]}",
        "Actions:\n  - {Name: a, Type: Axis1, Bindings: [{Input: W, Trigger: Hold}]}",
        "Actions:\n  - {Name: ~, Type: Button}",
        "Actions:\n  - {Name: a, Type: Axis2, Bindings: [{Input: Mouse, Sensitivity: 3e38}]}",
        head + "{Input: GamepadRightTrigger, As: Negative}", head + "{Input: GamepadLeftTrigger, Invert: true}",
    };
    std::vector<InputAction> actions;
    std::string error;
    for (const std::string& text : broken) {
        CAPTURE(text);
        const fs::path file = dir.Write("Input.ehinput", text);
        CHECK_FALSE(ReadInputFile(file, actions, error));
        CHECK_FALSE(WriteInputFile(file, DefaultInputActions(), error));
        CHECK(HashFile(file) == std::hash<std::string>{}(text));
    }
    ReadInputFile(dir.Write("Input.ehinput", head + "{Input: Nope}"), actions, error);
    CHECK(error.find("line 6") != std::string::npos);

    // Actions that could not be read back are not written either.
    const fs::path fresh = dir.Path() / "new.ehinput";
    CHECK_FALSE(WriteInputFile(fresh, { { "a", ActionType::Button, {} }, { "a", ActionType::Button, {} } }, error));
    CHECK_FALSE(fs::exists(fresh));
}

TEST_CASE("input file: too many actions or bindings are refused, however few bytes say so") {
    TempDir dir;
    std::string many = "Actions:\n", shared = "Actions:\n  - Name: a\n    Type: Button\n    Bindings:\n";
    for (int i = 0; i < 257; ++i) many += "  - {Name: a" + std::to_string(i) + ", Type: Button}\n";
    for (int i = 0; i < 65; ++i) shared += "      - {Input: Space}\n";
    std::vector<InputAction> actions;
    std::string error;
    CHECK_FALSE(ReadInputFile(dir.Write("many.ehinput", many), actions, error));
    CHECK(error.find("256 actions") != std::string::npos);
    CHECK_FALSE(ReadInputFile(dir.Write("shared.ehinput", shared), actions, error));
    CHECK(error.find("64 bindings") != std::string::npos);
}

namespace {
    /** @brief A temp project, its actions and a script, run for real. */
    struct Play {
        TempDir       Dir;
        Ref<Project>  Previous = Project::GetActive();
        AssetManager& Manager  = AssetManager::Get();
        uint64_t      Before   = LogBuffer::Get().LatestSeq();
        FakeInput     Backend;
        ScriptRuntime Runtime;
        Ref<Scene>    Scene_ = CreateRef<Scene>("S");
        Entity        E;

        explicit Play(const std::string& update) {
            Manager.Shutdown();
            Manager.RegisterImporter(CreateRef<ScriptImporter>());
            Manager.RegisterImporter(CreateRef<InputImporter>());
            Project::Create(Dir.Path() / "Project", "Project");
            Dir.Write("Project/Assets/Scripts/S.as", "class S { void OnUpdate(float dt) {\n" + update + "\n} }");
            E = Scene_->AddEntity("e");
            E.AddComponent<ScriptComponent>().Scripts.push_back({ Manager.GetHandle("Scripts/S.as"), "Scripts/S.as", {} });
            Runtime.SetInputEnabled(true);
        }
        ~Play() {
            Runtime.Stop();
            Manager.Shutdown();
            Project::SetActive(Previous);
        }
        fs::path File() const { return Dir.Path() / "Project/Assets/Input.ehinput"; }
        glm::vec3& At() { return E.GetComponent<TransformComponent>().Position; }
        void Press(KeyCode key) { Backend.Keys.insert(key); Runtime.OnInputEvent(KeyPressedEvent(key, 0)); }
        int Logged(const std::string& part) const { return CountLogged(Before, part); }
        void Reload() { Manager.ReloadAsset(Manager.GetHandle("Input.ehinput")); Runtime.Tick(kDt); }
    };
}

TEST_CASE("scripts: actions are read, and a changed file takes effect during Play") {
    Play p(R"(
        if (Input::Pressed("Jump")) entity.transform.position.x += 1;
        if (Input::Held("Jump") && Input::Held("Jump", -1) && !Input::Held("Jump", 0)) entity.transform.position.y += 1;
        entity.transform.position.z += Input::Axis2("Move").y;
    )");
    REQUIRE(fs::exists(p.File()));   // a new project has the defaults
    p.Runtime.Start(p.Scene_);
    p.Runtime.Tick(kDt);
    p.Press(Key::Space);
    p.Press(Key::W);
    p.Runtime.Tick(kDt);
    CHECK(p.At() == glm::vec3(1, 1, 1));

    // Jump is now J. The key that is down is held, not pressed.
    std::vector<InputAction> actions = DefaultInputActions();
    actions[2].Bindings = { Bind("J") };
    std::string error;
    p.Backend.Keys = { Key::J };
    REQUIRE(WriteInputFile(p.File(), actions, error));
    p.Reload();
    CHECK(p.At() == glm::vec3(1, 2, 1));

    // Broken: one error with the line, and the last good actions stay.
    p.Dir.Write("Project/Assets/Input.ehinput", "Version: 1\nActions:\n  - Name: [\n");
    p.Reload();
    p.Runtime.Tick(kDt);
    CHECK(p.At().y == 4.0f);
    CHECK(p.Logged("Import failed") == 1);
    CHECK(p.Logged("line ") == 1);
    CHECK_FALSE(p.Runtime.IsPaused());
}

TEST_CASE("input file: a new project gets one while another project is open") {
    Play p("");
    const Ref<Project> other = Project::Create(p.Dir.Path() / "Other", "Other");
    REQUIRE(other);
    CHECK(fs::exists(p.Dir.Path() / "Other/Assets/Input.ehinput"));
}

TEST_CASE("scripts: the file watcher picks up an input file created and changed during Play") {
    Play p("entity.transform.position.x = Input::Axis2(\"Move\").x;");
    p.Manager.Init();   // starts the watcher
    fs::remove(p.File());
    p.Runtime.Start(p.Scene_);
    p.Runtime.Tick(kDt);
    REQUIRE(p.Runtime.IsPaused());   // no file yet

    std::string error;
    std::vector<InputAction> actions = DefaultInputActions();
    REQUIRE(WriteInputFile(p.File(), actions, error));
    p.Runtime.SetPaused(false);
    p.Backend.Keys = { Key::D, Key::L };
    p.Runtime.Tick(kDt);
    CHECK_FALSE(p.Runtime.IsPaused());
    CHECK(p.At().x == 1.0f);

    actions[0].Bindings = { Bind("L", InputDirection::Left) };
    REQUIRE(WriteInputFile(p.File(), actions, error));
    for (int i = 0; i < 200 && p.At().x == 1.0f; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        p.Manager.Update();
        p.Runtime.Tick(kDt);
    }
    CHECK(p.At().x == -1.0f);
}

TEST_CASE("scripts: a wrong name, type or controller number is a script error") {
    const std::pair<const char*, const char*> cases[] = {
        { "Input::Pressed(\"Jmup\");", "There is no input action 'Jmup' in Assets/Input.ehinput" },
        { "Input::Axis2(\"Jump\");", "'Jump' is a button" },
        { "Input::Held(\"Move\");", "'Move' is a 2D axis" },
        { "Input::Axis(\"Move\");", "'Move' is a 2D axis" },
        { "Input::Released(\"Jump\", 4);", "A controller number is 0 to 3" },
    };
    for (const auto& [code, message] : cases) {
        CAPTURE(code);
        Play p(code);
        p.Runtime.Start(p.Scene_);
        p.Runtime.Tick(kDt);
        CHECK(p.Runtime.IsPaused());
        CHECK(p.Logged(message) == 1);
    }
}

TEST_CASE("scripts: without a readable file every action is an error that says so") {
    Play p("Input::Pressed(\"Jump\");");
    fs::remove(p.File());
    p.Runtime.Start(p.Scene_);
    p.Runtime.Tick(kDt);
    CHECK(p.Logged("Assets/Input.ehinput is missing, empty or can't be read") == 1);
    CHECK_FALSE(fs::exists(p.File()));
}

TEST_CASE("scripts: a refused input file is reported once, and read when it is replaced") {
    Play p("if (Input::GetKey(Key::Space) && Input::Pressed(\"a\")) entity.transform.position.x += 1;");
    const fs::path outside = p.Dir.Write("elsewhere.ehinput", "Actions: []\n");
    fs::remove(p.File());
    fs::create_symlink(outside, p.File());
    p.Runtime.Start(p.Scene_);
    for (int i = 0; i < 5; ++i) p.Runtime.Tick(kDt);
    CHECK(p.Logged("not an asset file inside") == 1);

    fs::remove(p.File());
    p.Dir.Write("Project/Assets/Input.ehinput", "Actions:\n  - {Name: a, Type: Button, Bindings: [{Input: Space}]}\n");
    p.Press(Key::Space);
    p.Runtime.Tick(kDt);
    CHECK(p.At().x == 1.0f);
}

TEST_CASE("scripts: the Hold and DoubleTap clocks stop on pause, and input closing drops a Hold") {
    Play p(R"(
        if (Input::Pressed("twice")) entity.transform.position.x += 1;
        if (Input::Pressed("long")) entity.transform.position.y += 1;
    )");
    InputBinding twice = Bind("D"), hold = Bind("E");
    twice.Trigger = InputTrigger::DoubleTap;
    hold.Trigger = InputTrigger::Hold;
    std::string error;
    REQUIRE(WriteInputFile(p.File(), { { "twice", ActionType::Button, { twice } },
                                       { "long", ActionType::Button, { hold } } }, error));
    p.Runtime.Start(p.Scene_);
    p.Runtime.Tick(kDt);
    const auto up = [&](KeyCode key) { p.Backend.Keys.erase(key); p.Runtime.OnInputEvent(KeyReleasedEvent(key)); };
    const auto tap = [&] { p.Press(Key::D); up(Key::D); p.Runtime.Tick(kDt); };
    const auto wait = [&] { for (int i = 0; i < 60; ++i) p.Runtime.Tick(kDt); };

    tap();
    p.Runtime.SetPaused(true);
    wait();
    p.Runtime.SetPaused(false);
    tap();
    CHECK(p.At().x == 1.0f);   // a second paused is not counted

    tap();
    p.Backend.Focused = false;
    wait();
    p.Backend.Focused = true;
    tap();
    CHECK(p.At().x == 1.0f);   // without focus the game runs on, and so does the clock

    for (const bool pause : { true, false }) {
        CAPTURE(pause);
        p.Press(Key::E);
        p.Runtime.Tick(kDt);
        if (pause) p.Runtime.SetPaused(true); else p.Backend.Focused = false;
        wait();
        p.Runtime.SetPaused(false);
        p.Backend.Focused = true;
        wait();
        CHECK(p.At().y == 0.0f);   // still down, but that press is over
        up(Key::E);
        p.Runtime.Tick(kDt);
    }

    p.Press(Key::E);
    for (int i = 0; i < 4; ++i) p.Runtime.Tick(1.0f);
    CHECK(p.At().y == 0.0f);   // a long frame counts as at most 0.1 s
    p.Runtime.Tick(1.0f);
    CHECK(p.At().y == 1.0f);
}

TEST_CASE("scripts: mouse movement times dt is exact on a long and on a stepped frame") {
    Play p("entity.transform.position.x += Input::Axis2(\"Look\").x * dt;");
    p.Runtime.Start(p.Scene_);
    p.Runtime.Tick(kDt);
    p.Backend.X = 1000;
    p.Runtime.Tick(0.5f);   // dt is capped, the distance is not
    CHECK(p.At().x == doctest::Approx(2.0f));
    p.Runtime.SetPaused(true);
    p.Runtime.SetPaused(false);
    p.Runtime.Tick(kDt);
    p.Runtime.SetPaused(true);
    p.Runtime.Step();
    p.Runtime.Tick(kDt);
    p.At().x = 0;
    p.Backend.X = 1500;
    p.Runtime.Step();
    p.Runtime.Tick(0.3f);
    CHECK(p.At().x == doctest::Approx(1.0f));
}
