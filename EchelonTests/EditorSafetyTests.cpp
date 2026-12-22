#include <doctest.h>

#include "TempDir.hpp"

#include "MaterialSavePath.hpp"
#include "Echelon/Asset/Importers/Material/MaterialImporter.hpp"

using namespace Echelon;

TEST_CASE("Save Material targets the registered file, never one outside Assets") {
    TempDir dir;
    const auto previous = Project::GetActive();
    auto& assets = AssetManager::Get();
    assets.RegisterImporter(CreateRef<MaterialImporter>());
    Project::Create(dir.Path() / "Project", "Project");

    const fs::path file    = dir.Write("Project/Assets/Materials/a.ehmaterial", "Material:\n  Template: x\n");
    const fs::path outside = dir.Write("Project/outside.ehmaterial", "Material:\n  Template: x\n");
    const fs::path real    = fs::canonical(file);
    const UUID handle      = assets.GetHandle("Materials/a.ehmaterial");
    REQUIRE_FALSE(handle.IsNull());

    CHECK(MaterialSavePath(handle, "Materials/a.ehmaterial") == real);
    CHECK(MaterialSavePath(handle, "Materials/old_name.ehmaterial") == real);
    CHECK(MaterialSavePath(handle, "../outside.ehmaterial") == real);
    CHECK(MaterialSavePath(handle, outside.string()) == real);
    CHECK(MaterialSavePath(UUID(), "../outside.ehmaterial").empty());
    CHECK(MaterialSavePath(UUID::Null(), "Materials/a.ehmaterial").empty());

    Project::SetActive(previous);
}
