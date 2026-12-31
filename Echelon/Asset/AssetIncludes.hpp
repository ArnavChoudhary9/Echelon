#pragma once

/**
 * @file AssetIncludes.hpp
 * @brief Umbrella header exposing the asset system (pulled in by Echelon.hpp).
 */

// ---- Core ----
#include "Asset/Asset.hpp"
#include "Asset/AssetMetadata.hpp"
#include "Asset/Registry.hpp"
#include "Asset/AssetManager.hpp"

// ---- Mesh ----
#include "Asset/Mesh/MeshVertex.hpp"
#include "Asset/Mesh/StandardVertex.hpp"
#include "Asset/Mesh/Mesh.hpp"
#include "Asset/Mesh/Primitives.hpp"

// ---- Shader ----
#include "Asset/Shader/ShaderAsset.hpp"

// ---- Texture ----
#include "Asset/Texture/TextureAsset.hpp"

// ---- Material (pure data; the renderer turns it into GPU objects) ----
#include "Asset/Material/MaterialParam.hpp"
#include "Asset/Material/Material.hpp"

// ---- Render Pipeline (multipass pass graph) ----
#include "Asset/RenderPipeline/RenderPipelineDesc.hpp"
#include "Asset/RenderPipeline/RenderPipelineAsset.hpp"

// ---- Importers ----
#include "Asset/Importers/ImportContext.hpp"
#include "Asset/Importers/ImportResult.hpp"
#include "Asset/Importers/Importer.hpp"
#include "Asset/Importers/OBJ/OBJImporter.hpp"
#include "Asset/Importers/Scene/SceneImporter.hpp"
#include "Asset/Importers/Shader/ShaderImporter.hpp"
#include "Asset/Importers/Material/MaterialImporter.hpp"
#include "Asset/Importers/Texture/TextureImporter.hpp"
#include "Asset/Importers/RenderPipeline/RenderPipelineImporter.hpp"
#include "Asset/Importers/Input/InputImporter.hpp"
