#include <doctest.h>

#include "TempDir.hpp"

#include "Echelon/Asset/AssetManager.hpp"
#include "Echelon/Asset/Importers/Material/MaterialImporter.hpp"
#include "Echelon/Asset/Material/Material.hpp"
#include "Echelon/Asset/Mesh/Primitives.hpp"
#include "Echelon/ECS/Components.hpp"
#include "Echelon/Project/Project.hpp"
#include "Echelon/Scene/Scene.hpp"
#include "Echelon/Scene/SceneAssets.hpp"

#include <string>

using namespace Echelon;

namespace {

    /** @brief A built-in asset that counts how often it is loaded. A failed load is not cached,
     *  so while it is broken the count is the number of attempts to resolve it. */
    struct CountedAsset {
        std::string Name;
        UUID        Handle;
        Ref<int>    Loads  = CreateRef<int>(0);
        Ref<bool>   Broken = CreateRef<bool>(false);

        // Loaded assets stay cached for the whole run, so every instance needs its own name.
        CountedAsset(const std::string& name, AssetType type) {
            static int count = 0;
            Name   = name + std::to_string(count++);
            Handle = AssetManager::Get().RegisterPrimitive(Name, type,
                [type, loads = Loads, broken = Broken]() -> Ref<Asset> {
                    ++*loads;
                    if (*broken) return nullptr;
                    if (type == AssetType::Mesh) return MeshPrimitives::CreateCube();
                    return CreateRef<Material>();
                });
        }
    };

    /** @brief Hot-reload an asset that no test scene uses. */
    void NextEpoch() {
        auto& assets = AssetManager::Get();
        assets.RegisterImporter(CreateRef<MaterialImporter>());
        TempDir dir;
        const auto previous = Project::GetActive();
        Project::Create(dir.Path(), "Epoch");
        dir.Write("Assets/Reloaded.ehmaterial", "Material:\n  Template: a\n");
        const uint64_t epoch = assets.GetEpoch();
        assets.ReloadAsset(assets.GetHandle("Reloaded.ehmaterial"));
        Project::SetActive(previous);
        REQUIRE(assets.GetEpoch() == epoch + 1);
    }

    /** @brief One view of both components, so every rule is checked for meshes and materials. */
    struct MeshRef {
        using Component = MeshComponent;
        static constexpr AssetType Type = AssetType::Mesh;
        static auto& Handle(Component& c)  { return c.MeshHandle; }
        static auto& Source(Component& c)  { return c.MeshSource; }
        static auto& Runtime(Component& c) { return c.RuntimeMesh; }
    };
    struct MaterialRef {
        using Component = MaterialComponent;
        static constexpr AssetType Type = AssetType::Material;
        static auto& Handle(Component& c)  { return c.MaterialHandle; }
        static auto& Source(Component& c)  { return c.MaterialSource; }
        static auto& Runtime(Component& c) { return c.RuntimeMaterial; }
    };

} // namespace

TEST_CASE_TEMPLATE("ResolveSceneAssets: handle, source and self-healing", R, MeshRef, MaterialRef) {
    CountedAsset asset("ResolveBasic", R::Type);
    auto scene = CreateRef<Scene>("Resolve");
    auto& c = scene->AddEntity("E").template AddComponent<typename R::Component>();

    SUBCASE("by handle") { R::Handle(c) = asset.Handle; }
    SUBCASE("by source") { R::Source(c) = asset.Name; }
    SUBCASE("a stale handle is replaced by the source's") {
        R::Handle(c) = UUID();
        R::Source(c) = asset.Name;
    }

    ResolveSceneAssets(*scene);
    REQUIRE(R::Runtime(c));
    CHECK((R::Handle(c) == asset.Handle));
    CHECK(c.Version == 1);

    // Nothing changed: the draw list must not be rebuilt, not even after a hot reload elsewhere.
    ResolveSceneAssets(*scene);
    NextEpoch();
    ResolveSceneAssets(*scene);
    CHECK(R::Runtime(c));
    CHECK(c.Version == 1);
    CHECK(*asset.Loads == 1);
}

TEST_CASE_TEMPLATE("ResolveSceneAssets: a failure is tried once per epoch", R, MeshRef, MaterialRef) {
    CountedAsset asset("ResolveRetry", R::Type);
    *asset.Broken = true;
    const UUID stale;
    auto scene = CreateRef<Scene>("Resolve");
    auto& c = scene->AddEntity("E").template AddComponent<typename R::Component>();
    R::Handle(c) = stale;
    R::Source(c) = asset.Name;

    for (int frame = 0; frame < 3; ++frame) ResolveSceneAssets(*scene);
    CHECK(*asset.Loads == 1);
    CHECK_FALSE(R::Runtime(c));
    CHECK((R::Handle(c) == stale));
    CHECK(c.Version == 0);

    NextEpoch();
    for (int frame = 0; frame < 3; ++frame) ResolveSceneAssets(*scene);
    CHECK(*asset.Loads == 2);

    *asset.Broken = false;
    ResolveSceneAssets(*scene);
    CHECK_FALSE(R::Runtime(c));   // still the same epoch
    NextEpoch();
    ResolveSceneAssets(*scene);
    CHECK(R::Runtime(c));
    CHECK((R::Handle(c) == asset.Handle));
}

TEST_CASE_TEMPLATE("ResolveSceneAssets: a changed component", R, MeshRef, MaterialRef) {
    CountedAsset first("ResolveFirst", R::Type), second("ResolveSecond", R::Type);
    auto scene = CreateRef<Scene>("Resolve");
    auto& c = scene->AddEntity("E").template AddComponent<typename R::Component>();
    R::Source(c) = first.Name;
    ResolveSceneAssets(*scene);
    const auto before = R::Runtime(c);
    REQUIRE(before);

    // The reset the Inspector does.
    const auto change = [&](const std::string& source) {
        R::Source(c)   = source;
        R::Handle(c)   = UUID::Null();
        c.ResolveEpoch = UINT64_MAX;
        if constexpr (std::is_same_v<R, MeshRef>) R::Runtime(c) = nullptr;   // a material needs no reset
    };
    const uint64_t version = c.Version;
    change(second.Name);
    ResolveSceneAssets(*scene);
    REQUIRE(R::Runtime(c));
    CHECK(R::Runtime(c) != before);
    CHECK((R::Handle(c) == second.Handle));
    CHECK(c.Version != version);

    change("");
    ResolveSceneAssets(*scene);
    CHECK_FALSE(R::Runtime(c));
}

TEST_CASE("ResolveSceneAssets: empty references") {
    auto scene = CreateRef<Scene>("Resolve");
    auto entity = scene->AddEntity("E");

    // A mesh made in code has no reference and stays.
    auto& mesh = entity.AddComponent<MeshComponent>();
    const auto custom = MeshPrimitives::CreateCube();
    mesh.RuntimeMesh = custom;

    // A material whose reference was cleared goes, and a source set later is found in the same epoch.
    CountedAsset asset("ResolveEmptyMaterial", AssetType::Material);
    auto& material = entity.AddComponent<MaterialComponent>();
    material.RuntimeMaterial = CreateRef<Material>();

    ResolveSceneAssets(*scene);
    CHECK(mesh.RuntimeMesh == custom);
    CHECK_FALSE(material.RuntimeMaterial);

    material.MaterialSource = asset.Name;
    ResolveSceneAssets(*scene);
    CHECK(material.RuntimeMaterial);

    // The same reference cleared and set again, without touching ResolveEpoch.
    material.MaterialSource.clear();
    material.MaterialHandle = UUID::Null();
    ResolveSceneAssets(*scene);
    CHECK_FALSE(material.RuntimeMaterial);
    material.MaterialSource = asset.Name;
    ResolveSceneAssets(*scene);
    CHECK(material.RuntimeMaterial);
}

TEST_CASE("ResolveSceneAssets: needs neither a transform nor a mesh") {
    CountedAsset mesh("ResolveAloneMesh", AssetType::Mesh), material("ResolveAloneMaterial", AssetType::Material);
    auto scene = CreateRef<Scene>("Resolve");
    auto noTransform = scene->AddEntity("NoTransform");
    if (noTransform.HasComponent<TransformComponent>()) noTransform.RemoveComponent<TransformComponent>();
    noTransform.AddComponent<MeshComponent>().MeshSource = mesh.Name;
    auto noMesh = scene->AddEntity("NoMesh");
    noMesh.AddComponent<MaterialComponent>().MaterialSource = material.Name;

    ResolveSceneAssets(*scene);
    CHECK(noTransform.GetComponent<MeshComponent>().RuntimeMesh);
    CHECK(noMesh.GetComponent<MaterialComponent>().RuntimeMaterial);
}

TEST_CASE("ResolveSceneAssets: a reference that can't be resolved is saved as it was") {
    TempDir dir;
    const auto previous = Project::GetActive();
    Project::Create(dir.Path(), "Unresolved");
    auto scene = CreateRef<Scene>("Unresolved");
    auto& c = scene->AddEntity("E").AddComponent<MaterialComponent>();
    const UUID handle;
    c.MaterialHandle = handle;
    c.MaterialSource = "missing.ehmaterial";

    ResolveSceneAssets(*scene);
    Project::SetActive(previous);

    CHECK_FALSE(c.RuntimeMaterial);
    CHECK(c.MaterialHandle == handle);
    CHECK(c.MaterialSource == "missing.ehmaterial");
}
