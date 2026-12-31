#include "doctest.h"

#include "ScriptCall.hpp"

#include "ECS/Components.hpp"
#include "Scene/Scene.hpp"
#include "Script/ScriptEngine.hpp"

#include <angelscript.h>

using namespace Echelon;

namespace {
    // Test-only: destroys at once, which no real script function may do.
    Scene* s_Scene = nullptr;
    Entity s_Victim;
    float Kill() { s_Scene->DestroyEntity(s_Victim); return 100; }
    glm::vec3 KillVec() { Kill(); return glm::vec3(100); }

    glm::vec3& Position(Entity entity) { return entity.GetComponent<TransformComponent>().Position; }

    // Build `code` and call its `run`; the error text, empty on success.
    std::string Run(ScriptEngine& scripts, const std::string& code, Entity entity = {}, float dt = 0.5f) {
        if (!scripts.Build("test.as", code) || !Call(scripts, "test.as", "run", entity, dt))
            return scripts.GetError();
        return {};
    }

    bool Contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }
}

TEST_CASE("script: entity.transform changes the real component") {
    ScriptEngine scripts;
    Scene scene;
    Entity e = scene.AddEntity("player");
    Position(e) = { 1.0f, 2.0f, 3.0f };

    CHECK(Run(scripts, R"(
        void run(Entity entity, float dt) {
            float speed = 4;
            entity.transform.position.x += speed * dt;
            entity.transform.position.y -= 1;
            Transform t = entity.transform;
            t.position.z *= 2;
            t.rotation = vec3(10, 20, 30);
            t.scale = t.scale + vec3(1, 2, 3);
        })", e) == "");

    CHECK(Position(e) == glm::vec3(3.0f, 1.0f, 6.0f));
    CHECK(e.GetComponent<TransformComponent>().Rotation == glm::vec3(10, 20, 30));
    CHECK(e.GetComponent<TransformComponent>().Scale == glm::vec3(2, 3, 4));
}

TEST_CASE("script: glm vectors work by value") {
    ScriptEngine scripts;
    Scene scene;
    Entity e = scene.AddEntity("e");

    // Each failed check moves x, so the number says which one.
    CHECK(Run(scripts, R"(
        vec3 twice(vec3 v) { v *= 2; return v; }
        void check(Entity e, bool ok, int n) { if (!ok && e.transform.position.x == 0) e.transform.position.x = n; }
        void run(Entity e, float) {
            vec3 a(1, 2, 3);
            vec3 b = a;
            b.x = 9;
            check(e, a.x == 1 && b.y == 2 && b.z == 3, 1);
            check(e, twice(a) == vec3(2, 4, 6) && a == vec3(1, 2, 3), 2);
            check(e, a + b == vec3(10, 4, 6) && b - a == vec3(8, 0, 0), 3);
            check(e, 2 * a == a * 2 && -a == vec3(-1, -2, -3) && a / 2 == vec3(0.5, 1, 1.5), 4);
            vec2 c = vec2(1, 2) + vec2(10, 20);
            check(e, c.x == 11 && c.y == 22, 5);
            vec4 d = vec4(1, 2, 3, 4) * 2;
            check(e, d.x == 2 && d.y == 4 && d.z == 6 && d.w == 8, 6);
            check(e, vec3() == vec3(0, 0, 0), 7);
            e.transform.position.y = 5;
            vec3 copy = e.transform.position;
            copy.y = 100;
            check(e, e.transform.position.y == 5, 8);
            string s = "vec " + 3;
            check(e, s == "vec 3", 9);
        })", e) == "");

    CHECK(Position(e) == glm::vec3(0.0f, 5.0f, 0.0f));
}

TEST_CASE("script: errors name the file and line") {
    ScriptEngine scripts;
    Scene scene;
    Entity e = scene.AddEntity("e");

    CHECK_FALSE(scripts.Build("bad.as", "void run(Entity e, float dt) {\n  nothing();\n}"));
    CHECK(Contains(scripts.GetError(), "bad.as:2: "));

    CHECK(Contains(Run(scripts, "void run(Entity e, float dt) {\n  int zero = 0;\n  int x = 1 / zero;\n}", e),
                   "test.as:3: Divide by zero"));
}

TEST_CASE("script: an empty file is named in its error") {
    ScriptEngine scripts;
    CHECK_FALSE(scripts.Build("empty.as", ""));
    CHECK(scripts.GetError().starts_with("empty.as:"));
}

TEST_CASE("script: the time limit stops a runaway") {
    ScriptEngine scripts;
    scripts.SetTimeLimit(std::chrono::milliseconds(20));
    Scene scene;
    Entity e = scene.AddEntity("e");

    const std::string cases[] = {
        "void run(Entity, float) {\n  while (true) {}\n}",
        "void run(Entity, float) {\n  while (true) { try { while (true) {} } catch {} }\n}",
        // Global initialiser, run by Build.
        "int spin() { while (true) {} return 0; }\nint g = spin();\nvoid run(Entity, float) {}",
    };
    for (const std::string& code : cases) {
        CAPTURE(code);
        const std::string error = Run(scripts, code, e);
        CHECK(Contains(error, "test.as:"));
        CHECK(Contains(error, "too long"));
    }

    // And the engine still works.
    CHECK(Run(scripts, "void run(Entity, float) {}", e) == "");
}

TEST_CASE("script: the stack limit stops runaway recursion") {
    ScriptEngine scripts;
    scripts.SetTimeLimit(std::chrono::seconds(5));   // so only the stack limit can be what stops it
    Scene scene;
    Entity e = scene.AddEntity("e");

    const std::string error = Run(scripts, "void f() {\n  f();\n}\nvoid run(Entity, float) { f(); }", e);
    CHECK(Contains(error, "test.as:"));
    CHECK(Contains(error, "Stack overflow"));
}

TEST_CASE("script: a stored Transform of a destroyed entity is an error") {
    ScriptEngine scripts;
    auto scene = CreateScope<Scene>();
    Entity victim = scene->AddEntity("victim");
    Entity canary = scene->AddEntity("canary");

    REQUIRE(scripts.Build("test.as", R"(
class Holder { Transform t; Entity e; }
Holder held;
Transform never;
void store(Entity e, float) { held.t = e.transform; held.e = e; }
void use(Entity, float) {
    held.t.position.x += 1;
}
void write(Entity, float) {
    held.e.transform.position = vec3(1, 1, 1);
}
void empty(Entity, float) {
    never.position.x = 1;
}
void valid(Entity other, float) { other.transform.position.x = held.e.valid ? 1 : 2; }
)"));
    REQUIRE(Call(scripts, "test.as", "store", victim, 0));
    REQUIRE(Call(scripts, "test.as", "use", {}, 0));
    CHECK(Position(victim).x == 1);

    CHECK_FALSE(Call(scripts, "test.as", "empty", {}, 0));
    CHECK(Contains(scripts.GetError(), "test.as:13: "));

    scene->DestroyEntity(victim);
    CHECK_FALSE(Call(scripts, "test.as", "use", {}, 0));
    CHECK(Contains(scripts.GetError(), "test.as:7: Transform of an entity that no longer exists"));
    CHECK_FALSE(Call(scripts, "test.as", "write", {}, 0));
    CHECK(Contains(scripts.GetError(), "test.as:10: "));
    CHECK(Position(canary) == glm::vec3(0.0f));

    // The slot is reused under a new version, so the old handle stays dead.
    Entity reused = scene->AddEntity("reused");
    CHECK_FALSE(Call(scripts, "test.as", "use", {}, 0));
    CHECK(Position(reused) == glm::vec3(0.0f));

    REQUIRE(Call(scripts, "test.as", "valid", canary, 0));
    CHECK(Position(canary).x == 2);

    REQUIRE(Call(scripts, "test.as", "store", canary, 0));
    scene.reset();
    CHECK_FALSE(Call(scripts, "test.as", "use", {}, 0));
    CHECK(Contains(scripts.GetError(), "test.as:7: "));
}

TEST_CASE("script: nothing lets a script keep a reference") {
    ScriptEngine scripts;
    const char* attempts[] = {
        "void run(Entity e, float) { vec3@ p = e.transform.position; }",
        "void run(Entity e, float) { vec3@ p = @e.transform.position; }",
        "void run(Entity e, float) { auto@ p = e.transform.position; }",
        "void run(Entity e, float) { Transform@ t = e.transform; }",
        "void run(Entity e, float) { vec3& p = e.transform.position; }",
        "void run(Entity e, float) { auto& p = e.transform.position; }",
        "void run(Entity e, float) { const auto& p = e.transform.position; }",
        "class It { int opForBegin() const { return 0; } bool opForEnd(int k) const { return true; } int opForNext(int k) const { return k; } int opForValue0(int k) const { return 0; } } void run(Entity, float) { It it; foreach (auto& x : it) {} }",
        "class A { vec3@ p; } void run(Entity, float) {}",
        "class A { vec3& p; } void run(Entity, float) {}",
        "vec3@ g; void run(Entity, float) {}",
        "void f(vec3& v) {} void run(Entity e, float) { f(e.transform.position); }",
        "void f(vec3 &inout v) {} void run(Entity e, float) { f(e.transform.position); }",
        // A script function returning a reference, in every place one can be declared.
        "Transform& f(Entity e) { return e.transform; } void run(Entity, float) {}",
        "vec3& f(Entity e) { return e.transform.position; } void run(Entity, float) {}",
        "vec3& f(Transform t) { return t.position; } void run(Entity, float) {}",
        "Transform g; vec3& f() { return g.position; } void run(Entity, float) {}",
        "vec3& f(vec3 v) { return v.opAddAssign(vec3()); } void run(Entity, float) {}",
        "vec3 g; vec3& f() { return g; } void run(Entity, float) {}",
        "class C { vec3 v; vec3& f() { return v; } } void run(Entity, float) {}",
        "class C { vec3 v; vec3& p { get { return v; } } } void run(Entity, float) {}",
        "interface I { vec3& f(); } void run(Entity, float) {}",
        "vec3 g; funcdef vec3& F(); void run(Entity, float) { F@ x = function() { return g; }; }",
    };
    for (const char* code : attempts) {
        CAPTURE(std::string(code));
        CHECK_FALSE(scripts.Build("test.as", code));
    }
}


TEST_CASE("script: no reference outlives a destroy in the same statement") {
    // Each statement destroys the entity whose position it is using. EnTT then moves the last
    // entity's component into that slot, so a dangling reference would write to the canary.
    const char* statements[] = {
        "e.transform.position.x += kill();",
        "e.transform.position.x = kill();",
        "e.transform.position = killVec();",
        "e.transform.position = e.transform.position + killVec();",
        "e.transform.position.opAddAssign(killVec());",
        "e.transform.position.opAddAssign(vec3()).opAddAssign(killVec());",
        "e.transform.position.opAddAssign(vec3()).x = kill();",
        "take(e.transform.position, kill());",
        "held.position.x += kill();",
    };
    for (const char* statement : statements) {
        CAPTURE(statement);
        ScriptEngine scripts;
        Scene scene;
        s_Scene = &scene;
        REQUIRE(scripts.GetNative()->RegisterGlobalFunction("float kill()", asFUNCTION(Kill), asCALL_CDECL) >= 0);
        REQUIRE(scripts.GetNative()->RegisterGlobalFunction("vec3 killVec()", asFUNCTION(KillVec), asCALL_CDECL) >= 0);
        s_Victim = scene.AddEntity("victim");
        Entity canary = scene.AddEntity("canary");
        Position(canary) = { 7.0f, 8.0f, 9.0f };

        const std::string code = std::string(R"(
            Transform held;
            void take(const vec3 &in v, float k) {}
            void run(Entity e, float) { held = e.transform; )") + statement + " }";

        CHECK(Contains(Run(scripts, code, s_Victim), "no longer exists"));
        CHECK(Position(canary) == glm::vec3(7.0f, 8.0f, 9.0f));
    }
}

TEST_CASE("script: &out parameters are refused") {
    ScriptEngine scripts;
    // Compiled, each of these asserts inside AngelScript.
    const char* sources[] = {
        "void f(vec3 &out v) {}\nvoid run(Entity, float) { f(Transform().position); }",
        "void f(vec3 & /* c */ out v) {}\nvoid run(Entity, float) {}",
        "funcdef void F(int &out);\nvoid run(Entity, float) {}",
    };
    for (const char* source : sources) {
        CAPTURE(std::string(source));
        CHECK_FALSE(scripts.Build("test.as", source));
        CHECK(Contains(scripts.GetError(), "test.as:1: Scripts can't declare `&out`"));
    }
    CHECK(scripts.Build("test.as", "// &out\nstring s = \"&out\";\nvoid f(const vec3 &in v) {}"));
}

TEST_CASE("script: deeply nested code is refused before it is compiled") {
    ScriptEngine scripts;
    const auto repeat = [](const std::string& part, int times) {
        std::string out;
        for (int i = 0; i < times; ++i) out += part;
        return out;
    };
    const auto body = [](const std::string& code) { return "void run(Entity, float) {\n" + code + "\n}"; };
    constexpr int n = 100000;   // far past where each one crashed

    const std::string deep[] = {
        body("int x = " + repeat("(", n) + "1" + repeat(")", n) + ";"),
        body(repeat("{", n) + repeat("}", n)),
        body("int x; if (x == 0) {}" + repeat(" else if (x == 0) {}", n)),
        body("int x; if (x == 0) x = 1;" + repeat(" else if (x == 0) x = 1;", n)),
        body("int x; if (x == 0) do ; while (false);" + repeat(" else if (x == 0) do ; while (false);", n)),
        body(repeat("if (true) ", n) + ";"),
        body(repeat("while (true) ", n) + ";"),
        body(repeat("for (;;) ", n) + ";"),
        body("int x = " + repeat("-", n) + "1;"),
        body("bool b = " + repeat("not ", n) + "true;"),
        body("bool b = " + repeat("true ? true : ", n) + "true;"),
        body("int x; " + repeat("x = ", n) + "1;"),
        body("int x = 1" + repeat(" + 1", n) + ";"),
        body("bool b = true" + repeat(" and true", n) + ";"),
        body("bool b = true" + repeat(" or true", n) + ";"),
        body("bool b = true" + repeat(" xor true", n) + ";"),
        body("int x; bool b = @x" + repeat(" is null", n) + ";"),
        body("bool b = function() {}" + repeat(" is function() {}", n) + ";"),
        repeat("array<", n) + "int" + repeat(">", n) + " a;",
        repeat("namespace a { ", n) + repeat("}", n),
        body("int x = " + repeat("f(function() {} = ", n) + "1" + repeat(")", n) + ";"),
        body("int x; x" + repeat(" = function() {}", n) + ";"),
    };
    for (const std::string& code : deep) {
        CAPTURE(code.substr(0, 80));
        CHECK_FALSE(scripts.Build("test.as", code));
        CHECK(Contains(scripts.GetError(), "Code is nested too deeply"));
    }

    // Each pattern just under the cap must compile or fail cleanly, not overflow the stack.
    const std::string near[] = {
        body("int x = " + repeat("(", 250) + "1" + repeat(")", 250) + ";"),
        body(repeat("{", 250) + repeat("}", 250)),
        body("int x; if (x == 0) {}" + repeat(" else if (x == 0) {}", 120)),
        body(repeat("if (true) ", 240) + ";"),
        body(repeat("while (true) ", 120) + ";"),
        body(repeat("for (;;) ", 240) + ";"),
        body("int x = " + repeat("- ", 250) + "1;"),
        body("bool b = " + repeat("not ", 250) + "true;"),
        body("bool b = " + repeat("true ? true : ", 80) + "true;"),
        body("int x; " + repeat("x = ", 250) + "1;"),
        body("int x = 1" + repeat(" + 1", 250) + ";"),
        body("bool b = true" + repeat(" and true", 250) + ";"),
        body("bool b = function() {}" + repeat(" is function() {}", 60) + ";"),
        repeat("namespace a { ", 250) + repeat("}", 250),
    };
    for (const std::string& code : near) {
        CAPTURE(code.substr(0, 80));
        scripts.Build("test.as", code);
        CHECK_FALSE(Contains(scripts.GetError(), "nested too deeply"));
    }

    CHECK_FALSE(scripts.Build("test.as", body(repeat("\n{", 300))));
    CHECK(Contains(scripts.GetError(), "test.as:258: "));

    // Long but flat code, and brackets in strings and comments, are fine.
    const std::string flat = "// " + repeat("(", n) + "\n/* " + repeat("{", n) + " */\nstring s = \"" + repeat("[", n)
        + "\";\nstring h = \"\"\"\n" + repeat("(", n) + "\n\"\"\";\n"
        + body("int x = 0;\n" + repeat("if (x > -1) { x += 1; }\n", 1000) + repeat("if (x > 0) x = -x; else x = -x;\n", 100)
               + repeat("while (x < 0) { x++; }\n", 500));
    CAPTURE(scripts.GetError());
    CHECK(scripts.Build("test.as", flat));
}

TEST_CASE("script: adding entities does not move a component") {
    // Cloning is immediate, so a reference held across it must stay good.
    Scene scene;
    Entity first = scene.AddEntity("first");
    const glm::vec3* position = &Position(first);
    for (int i = 0; i < 5000; ++i) scene.AddEntity("more");
    CHECK(&Position(first) == position);
}

TEST_CASE("script: entity.transform stays good while its holder is dropped") {
    ScriptEngine scripts;
    Scene scene;
    Entity e = scene.AddEntity("e");

    const std::string common = R"(
        class H { Entity e; }
        H@ h;
        float drop() { @h = null; return 1; }
        void take(const Transform &in t) { @h = null; t.position.x += 1; }
        Entity get(Entity e) { return e; }
        void make(Entity e) { @h = H(); h.e = e; }
    )";
    CHECK(Run(scripts, common + R"(void run(Entity e, float) {
            make(e); take(h.e.transform);
            take(get(e).transform);
        })", e) == "");
    CHECK(Position(e).x == 2);
    CHECK(Contains(Run(scripts, common + "void run(Entity e, float) { make(e); h.e.transform.position.y = drop(); }", e),
                   "Null pointer access"));
}

TEST_CASE("script: destructors are refused") {
    ScriptEngine scripts;
    Scene scene;
    Entity e = scene.AddEntity("e");

    // Ran, this frees `g`'s object twice.
    CHECK(Contains(Run(scripts, "class A {\n  ~A() { @g = null; }\n}\nA@ g;\nvoid run(Entity, float) { @g = A(); @g = null; }", e),
                   "test.as:2: Scripts can't declare a destructor: ~A"));
    CHECK(Contains(Run(scripts, "class B {}\nclass A : B { ~A() {} }\nvoid run(Entity, float) {}", e), "destructor"));

    // Refused before a single object exists, so no number of them can stall a rebuild.
    scripts.SetTimeLimit(std::chrono::seconds(10));
    const auto start = std::chrono::steady_clock::now();
    CHECK(Contains(Run(scripts, "class A { ~A() { while (true) {} } }\nA a; A b; A c; A d;\nvoid run(Entity, float) {}", e),
                   "destructor"));
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(5));
}

TEST_CASE("script: rebuilding after a long chain of objects is quick") {
    ScriptEngine scripts;
    scripts.SetTimeLimit(std::chrono::seconds(20));   // only to build the chain

    // Grown at the head, at the tail, through delegates and through a value member.
    const char* chains[] = {
        "class N { N@ next; } N@ head; void run(Entity, float) { for (int i = 0; i < 40000; i++) { N n; @n.next = head; @head = n; } }",
        "class N { N@ next; } N@ head; void run(Entity, float) { @head = N(); N@ tail = head; for (int i = 0; i < 40000; i++) { N n; @tail.next = n; @tail = n; } }",
        "funcdef void F(); class N { F@ next; void m() {} } F@ head; void run(Entity, float) { for (int i = 0; i < 40000; i++) { N n; @n.next = head; @head = F(n.m); } }",
        "class B { N@ n; } class N { B b; } N@ head; void run(Entity, float) { for (int i = 0; i < 40000; i++) { N n; @n.b.n = head; @head = n; } }",
    };
    for (const char* chain : chains) {
        CAPTURE(std::string(chain));
        REQUIRE(Run(scripts, chain, {}) == "");
        const auto start = std::chrono::steady_clock::now();
        REQUIRE(scripts.Build("test.as", "void run(Entity, float) {}"));
        CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(2));

        asUINT alive = 0;
        scripts.GetNative()->GetGCStatistics(&alive);
        CHECK(alive == 0);
    }
}

TEST_CASE("script: a dropped chain doesn't slow another module's rebuild") {
    ScriptEngine scripts;
    scripts.SetTimeLimit(std::chrono::seconds(20));
    REQUIRE(scripts.Build("other.as", "void run(Entity, float) {}"));
    REQUIRE(Run(scripts, "class N { N@ next; } void run(Entity, float) { N@ head; for (int i = 0; i < 40000; i++) { N n; @n.next = head; @head = n; } }", {}) == "");

    const auto start = std::chrono::steady_clock::now();
    REQUIRE(scripts.Build("other.as", "void run(Entity, float) {}"));
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(2));
}

TEST_CASE("script: scripts can't declare properties") {
    ScriptEngine scripts;
    // Compiling either of these asserts inside AngelScript when script properties are allowed.
    CHECK_FALSE(scripts.Build("a.as", "class C { int p { get const { return 1; } set {} } } void f(int &out v) { v = 1; } void run(Entity, float) { f(C().p); }"));
    CHECK_FALSE(scripts.Build("b.as", "class C { int get_p() const property { return 1; } void set_p(int) property {} } void f(int &out v) { v = 1; } void run(Entity, float) { f(C().p); }"));
}

TEST_CASE("script: the add-on's risky functions are refused") {
    ScriptEngine scripts;
    // Compiled, this asserts inside AngelScript.
    CHECK_FALSE(scripts.Build("test.as", "void run(Entity, float) { scan(\"1\", Transform().position); }"));
    CHECK(Contains(scripts.GetError(), "test.as:1: Scripts can't call `scan`"));
    CHECK_FALSE(scripts.Build("test.as", "void run(Entity, float) { string s; s.regexFind (\"(a|b)*\"); }"));
    CHECK(Contains(scripts.GetError(), "`regexFind`"));
}

TEST_CASE("script: rebuilding frees objects the collector does not track") {
    ScriptEngine scripts;
    REQUIRE(Run(scripts, R"(
        class Leaf { int a; }
        class N { N@ next; Leaf@ leaf; }
        N@ head;
        void run(Entity, float) { for (int i = 0; i < 20; i++) { N n; @n.leaf = Leaf(); @n.next = head; @head = n; } }
    )", {}) == "");
    CHECK(scripts.Build("test.as", "void run(Entity, float) {}"));
}

TEST_CASE("script: shared classes are refused, so a rebuild leaves other modules alone") {
    ScriptEngine scripts;
    const char* shared = "shared class N { N@ next; }\nN@ head;\nvoid run(Entity, float) {}";
    CHECK_FALSE(scripts.Build("a.as", shared));
    CHECK(Contains(scripts.GetError(), "a.as: Scripts can't declare `shared` classes: N"));

    const char* code = "class N { N@ next; } N@ head; void run(Entity, float) { if (head is null) { @head = N(); @head.next = N(); } else { @head.next.next = null; } }";
    REQUIRE(scripts.Build("a.as", code));
    REQUIRE(scripts.Build("b.as", code));
    REQUIRE(Call(scripts, "b.as", "run", {}, 0));
    REQUIRE(scripts.Build("a.as", code));
    CHECK(Call(scripts, "b.as", "run", {}, 0));   // b's chain is still linked
}

TEST_CASE("script: string formatting errors are script errors") {
    Scene scene;
    const char* statements[] = {
        "string s = format(\"{}\", vec3());",
        "string s = format(\"{}\");",
        "string s = format(\"{\");",
        "string s = \"a\" + format(\"{}\", vec3()) + \"b\";",
    };
    for (const char* statement : statements) {
        CAPTURE(std::string(statement));
        ScriptEngine scripts;
        CHECK(Contains(Run(scripts, std::string("void run(Entity, float) { ") + statement + " }", {}), "test.as:1:"));
    }

    // Widths that wrap the add-on's buffer size to nothing.
    ScriptEngine scripts;
    CHECK(Run(scripts, "void run(Entity, float) { string s = formatInt(1, \"\", 4294967266); s = formatFloat(1, \"\", 4294967246, 0); }", {}) == "");
}

TEST_CASE("script: reference parameters are refused") {
    ScriptEngine scripts;
    const std::string common = "class E { int hp; string s; }\nE@ g;\n";
    // Each frees `g`'s object while the parameter still points at it.
    const char* declarations[] = {
        "void f(E& e) { @g = null; e.hp -= 1; }",
        "void f(E &inout e) {}",
        "void f(const E& e) {}",
        "void f(int a, E& e) {}",
        "class C { void f(E& e) {} }",
        "class C { C(E& e) {} }",
        "class C { bool opEquals(const E& e) const { return true; } }",
        "interface I { void f(E& e); }",
        "funcdef void F(E& e);",
        "class C { funcdef void F(E& e); }",
    };
    for (const char* declaration : declarations) {
        CAPTURE(std::string(declaration));
        CHECK_FALSE(scripts.Build("test.as", common + declaration + "\nvoid run(Entity, float) {}"));
        CHECK(Contains(scripts.GetError(), "Scripts can't take a parameter by `&`"));
    }
    CHECK_FALSE(scripts.Build("test.as", common + "void run(Entity, float) { F@ x = function(e) {}; }\nfuncdef void F(E& e);"));

    // What stays, with the compiler's own copy constructor and assignment.
    CHECK(Run(scripts, common + R"(
        class C { C() {} C(E@ e, int a) {} void f(const E &in e, E@ h, int &in i) {} }
        class D { E e; string s; }
        void run(Entity, float) { D a; D b = a; b = a; C c; C d(c); c.f(E(), null, 1); })", {}) == "");
}

TEST_CASE("script: a name starting with _ begins a statement like any other") {
    ScriptEngine scripts;
    std::string code = "class _T {}\n";
    for (int i = 0; i < 400; ++i) code += "void f" + std::to_string(i) + "() { if (true) {} }\n_T@ g" + std::to_string(i) + "() { return null; }\n";
    code += "void run(Entity, float) { _T@ t; int _x = 0;\n";
    for (int i = 0; i < 400; ++i) code += "if (_x == 0) {} _x = 1;\nif (_x == 1) {} _T@ u" + std::to_string(i) + ";\n";
    CHECK(Run(scripts, code + "}", {}) == "");
}

TEST_CASE("script: opAssign and copy constructors are refused") {
    ScriptEngine scripts;
    // `W c = w;` runs the member's copy, which drops `w` while the rest is still read from it.
    const std::string rest = "\nclass W { Y y; string s = \"a string long enough to live on the heap\"; }\nW@ w;\n"
                             "void run(Entity, float) { @w = W(); W c = w; W d(w); }";
    const char* declarations[] = {
        "class Y { void opAssign(const Y &in o) { @w = null; } }",
        "class Y { Y() {} Y(const Y &in o) { @w = null; } }",
        "class Y { void opAssign(int o) {} }",
    };
    for (const char* declaration : declarations) {
        CAPTURE(std::string(declaration));
        CHECK_FALSE(scripts.Build("test.as", declaration + rest));
        CHECK(Contains(scripts.GetError(), "test.as:1: Scripts can't declare `opAssign` or a copy constructor"));
    }
    // Passing a `C` by value then used freed memory, with nothing dropped.
    CHECK_FALSE(scripts.Build("test.as", "class C { C() {} C(C@ o) {} }\nvoid f(C c) {}\nvoid run(Entity, float) { C x; f(x); }"));
    CHECK(Contains(scripts.GetError(), "test.as:1: Scripts can't declare `opAssign` or a copy constructor"));

    // `C y(x)` then needs the class to have no constructor with arguments.
    CHECK(Run(scripts, R"(
        class C { int a; C() {} C(int n) { a = n; } }
        class D { C c; }
        C value(C c) { return c; }
        void take(const C &in c) {}
        void run(Entity, float) { C x(1); C y; y = x; take(x); C z; z = value(x); D d; D e; e = d; C@ h = x; })", {}) == "");
    CHECK_FALSE(scripts.Build("test.as", "class C { C() {} C(int n) {} }\nvoid run(Entity, float) { C x; C y(x); }"));
}

TEST_CASE("script: mixins are refused") {
    ScriptEngine scripts;
    const char* sources[] = {
        "mixin class M { void opAssign(const Y &in o) {} } class Y : M {}",   // segfaulted the compiler
        "mixin class X { void f(int a) {} } class C : X {}",
        "mixin /* c */ shared class X {} class C : X {}",
    };
    for (const char* source : sources) {
        CAPTURE(std::string(source));
        CHECK_FALSE(scripts.Build("test.as", source));
        CHECK(Contains(scripts.GetError(), "test.as:1: Scripts can't declare a `mixin`"));
    }
}

TEST_CASE("script: transform directions and world position follow the parents") {
    ScriptEngine scripts;
    Scene scene;
    Entity parent = scene.AddEntity("parent");
    Entity child = scene.AddEntity("child");
    scene.SetParent(child, parent);
    parent.GetComponent<TransformComponent>().Position = { 10, 0, 0 };
    parent.GetComponent<TransformComponent>().Rotation = { 0, 90, 0 };
    parent.GetComponent<TransformComponent>().Scale = { 2, 2, 2 };
    Position(child) = { 0, 0, -1 };

    CHECK(Run(scripts, R"(
        void run(Entity e, float) {
            vec3 f = e.transform.forward, r = e.transform.right, u = e.transform.up;
            vec3 p = e.transform.worldPosition;
            if (f.x > -0.99f || r.z > -0.99f || u.y < 0.99f) e.transform.position.x = 1;
            if (p.x < 7.99f || p.x > 8.01f) e.transform.position.x = 2;
        })", child) == "");
    CHECK(Position(child).x == 0.0f);
}

TEST_CASE("script: the new values don't bring the &out compiler abort back") {
    ScriptEngine scripts;
    Scene scene;
    Entity e = scene.AddEntity("e");
    // Each must compile or be refused with an error; an abort would take the tests down.
    for (const char* value : { "entity.transform.forward.x", "Transform().forward.x", "Transform().worldPosition.x",
                               "Time::time", "Time::deltaTime", "Input::mouseDelta.x", "Input::mousePosition.x",
                               "Input::scroll.y", "Cursor::locked" }) {
        CAPTURE(value);
        Run(scripts, std::string("void run(Entity entity, float) { parseFloat(\"1\", ") + value + "); }", e);
    }
}
