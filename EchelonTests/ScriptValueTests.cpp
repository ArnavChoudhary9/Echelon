#include <doctest.h>

#include "TempDir.hpp"

#include "Echelon/Platform/OS.hpp"
using namespace Echelon;   // the editor headers expect their includer to do this
#include "MaterialEdits.hpp"
#include "Recovery.hpp"

#include "Asset/AssetManager.hpp"
#include "Asset/Mesh/Mesh.hpp"
#include "ECS/Components.hpp"
#include "Logger/LogBuffer.hpp"
#include "Scene/Scene.hpp"
#include "Scene/SceneAssets.hpp"
#include "Script/ScriptRuntime.hpp"

namespace {
    constexpr float kFrame = SceneRuntime::kFixedStep;

    const std::string kTemplate =
        "MaterialTemplate:\n  Shader: shader:none.slang\n  Params:\n"
        "    Metallic:  { Type: Float,  Default: [0.0] }\n"
        "    Mode:      { Type: Int,    Default: [0] }\n"
        "    Tint:      { Type: Float3, Default: [0.0, 0.0, 0.0] }\n"
        "    BaseColor: { Type: Float4, Default: [1.0, 1.0, 1.0, 1.0] }\n";
    const std::string kMaterial =
        "Material:\n  Template: Materials/t.ehmaterialtype\n  Params:\n    Metallic: { Type: Float, Value: [0.25] }\n";

    struct Fixture {
        TempDir       Dir;
        Ref<Project>  Previous = Project::GetActive();
        AssetManager& Manager  = AssetManager::Get();
        Ref<Project>  Game;
        Ref<Scene>    Edit     = CreateRef<Scene>("S");
        uint64_t      Before   = LogBuffer::Get().LatestSeq();
        fs::path      File;
        UUID          Red, Blue;

        MaterialEdits Edits;
        ScriptRuntime Runtime;
        Ref<Scene>    Play;

        Fixture() {
            Manager.Shutdown();
            Manager.Init();
            Game = Project::Create(Dir.Path() / "Project", "Project");
            Dir.Write("Project/Assets/Materials/t.ehmaterialtype", kTemplate);
            File = Dir.Write("Project/Assets/Materials/red.ehmaterial", kMaterial);
            Dir.Write("Project/Assets/Materials/blue.ehmaterial", kMaterial);
            Red  = Manager.GetHandle("Materials/red.ehmaterial");
            Blue = Manager.GetHandle("Materials/blue.ehmaterial");
        }
        ~Fixture() {
            Runtime.Stop();
            Project::SetActive(Previous);
        }

        /** @brief As the editor does it. */
        void Hook() {
            Runtime.SetMaterialWriteHook([this](const Ref<Material>& m, const UUID& handle, const std::string& source) {
                Edits.BeforeScriptWrite(m, handle, source);
            });
        }
        Ref<Material> Load(const UUID& handle) { return Manager.GetAssetAs<Material>(handle); }

        /** @brief An entity with a cube and the red material, running @p code. */
        Entity Add(const std::string& name, const std::string& code, std::vector<ScriptField> fields = {}) {
            Dir.Write("Project/Assets/Scripts/" + name + ".as", code);
            Entity e = Edit->AddEntity(name);
            auto& mesh = e.AddComponent<MeshComponent>();
            mesh.MeshHandle = Manager.GetHandle("Cube");
            mesh.MeshSource = "Cube";
            auto& material = e.AddComponent<MaterialComponent>();
            material.MaterialHandle = Red;
            material.MaterialSource = "Materials/red.ehmaterial";
            e.AddComponent<ScriptComponent>().Scripts.push_back(
                { Manager.GetHandle("Scripts/" + name + ".as"), "Scripts/" + name + ".as", std::move(fields) });
            return e;
        }
        void Start() {
            Play = Scene::Copy(Edit);
            Runtime.Start(Play);
        }
        Entity Twin(Entity source) { return Play->FindEntityByUUID(source.GetComponent<IDComponent>().ID); }
        void Stop() {   // the editor's order
            Runtime.Stop();
            Edits.EndPlay();
        }

        int Logged(const std::string& part) const {
            std::vector<LogEntry> entries;
            LogBuffer::Get().ReadSince(Before, entries);
            int count = 0;
            for (const LogEntry& entry : entries)
                if (entry.Message.find(part) != std::string::npos) ++count;
            return count;
        }
    };

    float Metallic(const Ref<Material>& m) { return m->Params.at("Metallic").Data[0]; }
    std::string Text(const fs::path& path) { return Recovery::Read(path); }

    const char* kPaint = R"(
        class Paint {
            void OnUpdate(float) { entity.material.SetFloat("Metallic", 0.9); }
            void OnDestroy() {
                entity.material.SetFloat("Metallic", 0.8);
                entity.material.transparent = true;
            }
        })";
}

TEST_CASE_FIXTURE(Fixture, "script values: a material is shared, and Save, recovery and Stop never keep a script's value") {
    Hook();
    Add("Paint", kPaint);
    const auto material = Load(Red);
    float inspector = 0.25f;
    SUBCASE("clean before Play") {}
    SUBCASE("edited in the Inspector before Play") {
        inspector = 0.5f;
        material->Params["Metallic"] = MaterialParam::Make(inspector);
        Edits.Edited(material, Red, "Materials/red.ehmaterial");
    }
    const fs::path folder = Recovery::New(Recovery::Folder(Dir.Path() / "state", Game->GetRootDirectory()));

    Start();
    Runtime.Tick(kFrame);
    CHECK(Metallic(material) == 0.9f);   // the one object every user of it holds

    // A crash during Play.
    const bool unsaved = inspector != 0.25f;
    CHECK(Edits.Unsaved() == (unsaved ? "red.ehmaterial" : ""));
    CHECK(Recovery::Write(folder, *Game, Edits) == unsaved);
    if (unsaved) {
        CHECK(Text(folder / "material0.ehmaterial").find("0.5") != std::string::npos);
        CHECK(Text(folder / "material0.ehmaterial").find("0.9") == std::string::npos);
    }
    // Ctrl+S during Play.
    std::string error;
    REQUIRE(Edits.SaveAll(error));
    CHECK(Text(File).find("0.9") == std::string::npos);
    CHECK((Text(File) == kMaterial) == !unsaved);

    Stop();   // OnDestroy writes too
    CHECK(Metallic(material) == inspector);
    CHECK_FALSE(material->Transparent);
    CHECK(Edits.Unsaved().empty());
    REQUIRE(Edits.SaveAll(error));
    CHECK(Text(File).find("0.9") == std::string::npos);
    CHECK(Text(File).find("0.8") == std::string::npos);
}

TEST_CASE_FIXTURE(Fixture, "script values: parameters by type; without a hook the write still happens") {
    Entity e = Add("Set", R"(
        class Set {
            void OnStart() {
                Material m = entity.material;
                m.SetInt("Mode", 3);
                m.SetVector("Tint", vec3(1, 2, 3));
                m.SetVector("BaseColor", vec4(4, 5, 6, 7));
                m.SetFloat("Metallic", m.GetFloat("Metallic") + 0.5);
                m.transparent = !m.transparent;
                entity.transform.position = vec3(m.GetInt("Mode"), m.GetVector("Tint").z, m.GetVector("BaseColor").w);
                entity.transform.rotation.x = m.valid && m == entity.material ? 1 : 0;
            }
        })");
    const auto material = Load(Red);
    const uint64_t version = material->Version;
    Start();
    Runtime.Tick(kFrame);
    CHECK(Twin(e).GetComponent<TransformComponent>().Position == glm::vec3(3, 3, 7));
    CHECK(Twin(e).GetComponent<TransformComponent>().Rotation.x == 1.0f);
    CHECK(Metallic(material) == 0.75f);
    CHECK(material->Params.at("Tint").Type == MaterialParamType::Float3);
    CHECK(material->Transparent);
    CHECK(material->Version > version);
}

TEST_CASE_FIXTURE(Fixture, "script values: a refused material write changes nothing") {
    Hook();
    std::string body, what;
    SUBCASE("unknown name") { body = "entity.material.SetFloat(\"Metalic\", 1);"; what = "no parameter 'Metalic'"; }
    SUBCASE("wrong type") { body = "entity.material.SetFloat(\"BaseColor\", 1);"; what = "is of type Float4"; }
    SUBCASE("wrong read") { body = "entity.material.GetInt(\"Metallic\");"; what = "is of type Float"; }
    SUBCASE("no material") { body = "Material().SetFloat(\"Metallic\", 1);"; what = "not valid"; }
    SUBCASE("assigning nothing") { body = "entity.material = Material();"; what = "not valid"; }
    Add("Bad", "class Bad { void OnStart() { " + body + " } }");
    Start();
    Runtime.Tick(kFrame);
    CHECK(Runtime.IsPaused());
    CHECK(Logged(what) == 1);
    CHECK(Metallic(Load(Red)) == 0.25f);
    CHECK(Edits.All().empty());
}

TEST_CASE_FIXTURE(Fixture, "script values: a constructor cannot change a material") {
    Hook();
    Add("Early", "class Early { Early() { entity.material.SetFloat(\"Metallic\", 1); } }");
    Start();
    CHECK(Logged("only in a callback") == 1);
    CHECK(Metallic(Load(Red)) == 0.25f);
}

TEST_CASE_FIXTURE(Fixture, "script values: asset fields resolve, clone and are assigned to an entity") {
    Hook();
    Dir.Write("Project/Assets/Meshes/tri.obj", "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n");
    Dir.Write("outside.ehmaterial", kMaterial);
    const UUID tri = Manager.GetHandle("Meshes/tri.obj");
    REQUIRE_FALSE(tri.IsNull());

    const char* code = R"(
        class Swap {
            Mesh mesh;
            Material byHandle;
            Material bySource;
            Material wrong;
            Material gone;
            Material outside;
            void OnStart() {
                entity.transform.position = vec3(bySource.valid ? 1 : 0, wrong.valid ? 1 : 0,
                                                 gone.valid || outside.valid ? 1 : 0);
                if (entity.mesh == mesh) return;   // the clone
                entity.mesh = mesh;
                entity.material = byHandle;
                entity.Clone();
            }
        })";
    Entity e = Add("Swap", code, {
        { "mesh", "Mesh", tri.ToString() },
        { "byHandle", "Material", Blue.ToString() },
        { "bySource", "Material", "Materials/blue.ehmaterial" },
        { "wrong", "Material", tri.ToString() },
        { "gone", "Material", UUID().ToString() },
        { "outside", "Material", "../../outside.ehmaterial" },
    });
    Start();
    ResolveSceneAssets(*Play);
    const uint64_t meshVersion = Twin(e).GetComponent<MeshComponent>().Version;
    const uint64_t materialVersion = Twin(e).GetComponent<MaterialComponent>().Version;
    Runtime.Tick(kFrame);
    ResolveSceneAssets(*Play);

    CHECK(Twin(e).GetComponent<TransformComponent>().Position == glm::vec3(1, 0, 0));
    const auto mesh = Twin(e).GetComponent<MeshComponent>();
    CHECK(mesh.MeshHandle == tri);
    CHECK(mesh.MeshSource == "Meshes/tri.obj");
    CHECK(mesh.RuntimeMesh == Manager.GetMesh(tri));
    CHECK(mesh.Version > meshVersion);
    const auto material = Twin(e).GetComponent<MaterialComponent>();
    CHECK(material.MaterialHandle == Blue);
    CHECK(material.MaterialSource == "Materials/blue.ehmaterial");
    CHECK(material.RuntimeMaterial == Load(Blue));
    CHECK(material.Version > materialVersion);
    CHECK(e.GetComponent<MeshComponent>().MeshSource == "Cube");   // the edited scene is untouched

    int clones = 0;
    const auto registry = Play->GetEntityRegistry().lock();
    for (auto&& [entity, scripts] : registry->view<ScriptComponent>().each()) {
        if (entity == static_cast<entt::entity>(Twin(e))) continue;
        ++clones;
        const auto& fields = scripts.Scripts.at(0).Fields;
        const auto value = [&](const std::string& name) {
            for (const ScriptField& field : fields)
                if (field.Name == name) return field.Value;
            return std::string("?");
        };
        CHECK(value("mesh") == tri.ToString());
        CHECK(value("byHandle") == Blue.ToString());
        CHECK(value("bySource") == Blue.ToString());
    }
    CHECK(clones == 1);
    Runtime.Tick(kFrame);
    CHECK_FALSE(Runtime.IsPaused());
}

TEST_CASE_FIXTURE(Fixture, "script values: light and camera") {
    Entity e = Add("Lamp", R"(
        class Lamp {
            void OnStart() {
                Light l = entity.light;
                l.color = vec3(1, 0, 0);
                entity.light.color.y = 0.5;
                entity.light.intensity = 2;
                entity.light.intensity = entity.light.intensity + 1;
                entity.light.range = -1;
                l.innerAngle = 10; l.outerAngle = 200;
                l.enabled = false; l.castsShadows = false;

                entity.camera.fov = 500;
                entity.camera.nearClip = -1;
                entity.camera.farClip = 50;
                entity.camera.orthographicSize = 4;
                entity.camera.primary = false;
                entity.transform.position.x = entity.camera.orthographic ? 1 : 0;
                entity.camera.orthographic = true;
                entity.camera.nearClip = -3;
                entity.transform.position.y = entity.camera.fov + entity.light.intensity;
                entity.transform.position.z = entity.light.valid && entity.camera.valid ? 1 : 0;
            }
        })");
    e.AddComponent<LightComponent>();
    e.AddComponent<CameraComponent>();
    Start();
    Runtime.Tick(kFrame);
    CHECK_FALSE(Runtime.IsPaused());
    const auto light = Twin(e).GetComponent<LightComponent>();
    CHECK(light.Color == glm::vec3(1.0f, 0.5f, 0.0f));
    CHECK(light.Intensity == 3.0f);
    CHECK(light.Range == 0.0f);
    CHECK(light.InnerAngle == 10.0f);
    CHECK(light.OuterAngle == 89.0f);
    CHECK_FALSE(light.Enabled);
    CHECK_FALSE(light.CastsShadows);
    const auto camera = Twin(e).GetComponent<CameraComponent>();
    CHECK(camera.Cam.GetFOV() == 179.0f);
    CHECK(camera.Cam.GetNearClip() == doctest::Approx(0.001f));
    CHECK(camera.Cam.GetFarClip() == 50.0f);
    CHECK(camera.Cam.GetOrthoSize() == 4.0f);
    CHECK(camera.Cam.GetOrthoNearClip() == -3.0f);
    CHECK(camera.Cam.GetProjectionType() == ProjectionType::Orthographic);
    CHECK_FALSE(camera.Primary);
    CHECK(Twin(e).GetComponent<TransformComponent>().Position == glm::vec3(0, 182, 1));
    CHECK(e.GetComponent<LightComponent>().Intensity == 1.0f);
}

TEST_CASE_FIXTURE(Fixture, "script values: a missing component is an error, and entity.light can't be replaced") {
    std::string body, what;
    SUBCASE("no light") { body = "entity.light.intensity = 1;"; what = "no light"; }
    SUBCASE("no camera") { body = "entity.camera.fov = 1;"; what = "no camera"; }
    SUBCASE("no transform of a gone entity") { body = "Entity().mesh.valid;"; what = "no longer exists"; }
    SUBCASE("replaced") { body = "Light l = entity.light; entity.light = l;"; what = "Scripts/Bad.as:1"; }
    Add("Bad", "class Bad { void OnStart() { " + body + " } }");
    Start();
    Runtime.Tick(kFrame);
    CHECK(Logged(what) >= 1);
}

// AngelScript frees a temporary twice for some `&out` arguments, and parseFloat has one. Each of these is an
// assertion in its compiler if `Light` or `Camera` can be made out of nothing.
TEST_CASE_FIXTURE(Fixture, "script values: numeric properties survive an &out argument") {
    Entity e = Add("Out", R"(
        class Out {
            void OnStart() {
                for (int i = 0; i < 100; ++i) {
                    parseFloat("1", entity.light.intensity);
                    parseFloat("1", entity.light.color.x);
                    parseUInt("1", 10, entity.camera.fov);
                    parseFloat("1", Find("Out").light.intensity);
                    parseFloat("1", Find("Out").camera.fov);
                }
            }
        })");
    e.AddComponent<LightComponent>();
    e.AddComponent<CameraComponent>();
    Start();
    Runtime.Tick(kFrame);
    CHECK_FALSE(Runtime.IsPaused());
    CHECK(Logged("Scripts/Out.as") == 0);
}

TEST_CASE_FIXTURE(Fixture, "script values: NaN and infinity are ignored") {
    Hook();
    Entity e = Add("Nan", R"(
        class Nan {
            void OnStart() {
                float nan = sqrt(-1.0f), inf = 1.0f, zero = 0.0f;
                for (int i = 0; i < 200; ++i) inf = inf * 10.0f;
                entity.light.intensity = nan;
                entity.light.range = inf;
                entity.light.color = vec3(nan, 0, 0);
                entity.camera.fov = nan;
                entity.camera.nearClip = nan;
                entity.camera.farClip = inf;
                entity.camera.orthographicSize = nan;
                entity.material.SetFloat("Metallic", nan);
                entity.material.SetVector("Tint", vec3(0, inf, 0));
                entity.transform.position.x = 1;
            }
        })");
    Entity c = Add("Clamp", R"(
        class Clamp {
            void OnStart() {
                entity.light.color = vec3(-1, 0.5, 9);
                entity.camera.orthographicSize = -4;
            }
        })");
    for (Entity* entity : { &e, &c }) {
        entity->AddComponent<LightComponent>();
        entity->AddComponent<CameraComponent>();
    }
    Start();
    Runtime.Tick(kFrame);
    CHECK_FALSE(Runtime.IsPaused());
    CHECK(Twin(e).GetComponent<TransformComponent>().Position.x == 1.0f);
    const LightComponent light = Twin(e).GetComponent<LightComponent>();
    CHECK(light.Intensity == 1.0f);
    CHECK(light.Range == 10.0f);
    CHECK(light.Color == glm::vec3(1.0f));
    const Camera camera = Twin(e).GetComponent<CameraComponent>().Cam;
    CHECK(camera.GetFOV() == 60.0f);
    CHECK(camera.GetNearClip() == 0.1f);
    CHECK(camera.GetFarClip() == 1000.0f);
    CHECK(camera.GetOrthoSize() == 10.0f);
    CHECK(Metallic(Load(Red)) == 0.25f);
    CHECK(Load(Red)->Params.count("Tint") == 0);
    CHECK(Edits.All().empty());
    CHECK(Twin(c).GetComponent<LightComponent>().Color == glm::vec3(0.0f, 0.5f, 1.0f));
    CHECK(Twin(c).GetComponent<CameraComponent>().Cam.GetOrthoSize() == doctest::Approx(0.001f));
}

TEST_CASE_FIXTURE(Fixture, "reload: mesh and material references are kept") {
    Entity e = Add("Keep", R"(
        class Keep {
            Mesh shape; Material paint;
            void OnStart() { shape = entity.mesh; paint = entity.material; }
        })");
    Start();
    Runtime.Tick(kFrame);
    Dir.Write("Project/Assets/Scripts/Keep.as", R"(
        class Keep {
            Mesh shape; Material paint;
            void OnUpdate(float) {
                if (shape.valid && shape == entity.mesh && paint == entity.material)
                    entity.transform.position.x = 1;
            }
        })");
    REQUIRE(Manager.ReloadAsset(Manager.GetHandle("Scripts/Keep.as")));
    Runtime.Tick(kFrame);
    CHECK(Twin(e).GetComponent<TransformComponent>().Position.x == 1.0f);
}
