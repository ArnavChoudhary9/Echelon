#include "Asset/Importers/Material/MaterialImporter.hpp"
#include "Asset/Material/Material.hpp"
#include "Core/FileUtils.hpp"
#include "Core/Log.hpp"
#include "Core/Version.hpp"

#include "yaml-cpp/yaml.h"

#include <exception>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace Echelon {

    // A MaterialParam is stored as { Type: <name>, Value: [floats...] }.
    static void EmitParam(YAML::Emitter& out, const std::string& name, const MaterialParam& p) {
        const uint32_t floats = p.ByteSize() / 4;
        out << YAML::Key << name << YAML::Value << YAML::BeginMap;
        out << YAML::Key << "Type"  << YAML::Value << MaterialParamTypeToString(p.Type);
        out << YAML::Key << "Value" << YAML::Value << YAML::Flow << YAML::BeginSeq;
        for (uint32_t i = 0; i < floats; ++i) {
            if (p.Type == MaterialParamType::Int) {
                int v; std::memcpy(&v, &p.Data[i], sizeof(int));  // avoid strict-aliasing UB
                out << v;
            } else {
                out << p.Data[i];
            }
        }
        out << YAML::EndSeq;
        out << YAML::EndMap;
    }

    static MaterialParam ParseParam(const YAML::Node& node) {
        MaterialParam p;
        p.Type = MaterialParamTypeFromString(node["Type"].as<std::string>("Float4"));
        const uint32_t floats = p.ByteSize() / 4;
        const YAML::Node values = node["Value"];
        if (values && values.IsSequence()) {
            for (uint32_t i = 0; i < floats && i < values.size(); ++i) {
                if (p.Type == MaterialParamType::Int) {
                    int v = values[i].as<int>(0);
                    std::memcpy(&p.Data[i], &v, sizeof(int));
                } else {
                    p.Data[i] = values[i].as<float>(0.0f);
                }
            }
        }
        return p;
    }

    ImportResult MaterialImporter::Import(const ImportContext& ctx) {
        const std::string path = ctx.GetPathString();
        try {
            std::ifstream in(ctx.GetPathString(), std::ios::binary);
            if (!in) throw std::runtime_error("the file can't be read");
            const std::string text{ std::istreambuf_iterator<char>(in), {} };   // read once: the hash matches what is parsed
            YAML::Node root = YAML::Load(text);
            WarnIfNewer(root, path);
            YAML::Node node = root["Material"] ? root["Material"] : root;

            auto mat = CreateRef<Material>();
            mat->OnDisk         = std::hash<std::string>{}(text);
            mat->TemplateSource = node["Template"].as<std::string>("");
            mat->Transparent    = node["Transparent"].as<bool>(false);
            mat->AutoEmissive   = node["AutoEmissive"].as<bool>(false);
            // An empty value or `~` is no value; as<std::string>() would call it "null".
            if (const YAML::Node renderer = node["Renderer"]; renderer && !renderer.IsNull())
                mat->RendererName = renderer.IsScalar() ? renderer.Scalar() : Material::kUnreadableRenderer;

            if (const YAML::Node params = node["Params"]) {
                for (const auto& kv : params)
                    mat->Params[kv.first.as<std::string>()] = ParseParam(kv.second);
            }
            if (const YAML::Node texs = node["Textures"]) {
                for (const auto& kv : texs)
                    mat->Textures[kv.first.as<std::string>()] = kv.second.as<std::string>("");
            }

            ECHELON_LOG_INFO("[MaterialImporter] Loaded '{}' (template '{}', {} params, {} textures).",
                             path, mat->TemplateSource, mat->Params.size(), mat->Textures.size());
            return ImportResult(mat);
        }
        catch (const std::exception& e) {
            ECHELON_LOG_ERROR("[MaterialImporter] Exception loading '{}': {}", path, e.what());
            return ImportResult(std::string("Exception: ") + e.what());
        }
    }

    bool SaveMaterial(const Ref<Material>& material, const fs::path& path) {
        if (!material) return false;
        if (material->RendererName == Material::kUnreadableRenderer) {
            ECHELON_LOG_ERROR("[MaterialImporter] Not saving '{}': its Renderer value cannot be read and would be lost.",
                              path.string());
            return false;
        }

        YAML::Emitter out;
        out << YAML::BeginMap;
        out << YAML::Key << "Version" << YAML::Value << kFileVersion;
        out << YAML::Key << "Material" << YAML::Value << YAML::BeginMap;
        if (!material->RendererName.empty())   // an older file stays without the key
            out << YAML::Key << "Renderer" << YAML::Value << material->RendererName;
        out << YAML::Key << "Template" << YAML::Value << material->TemplateSource;
        if (material->Transparent)
            out << YAML::Key << "Transparent" << YAML::Value << true;
        if (material->AutoEmissive)
            out << YAML::Key << "AutoEmissive" << YAML::Value << true;

        out << YAML::Key << "Params" << YAML::Value << YAML::BeginMap;
        for (const auto& [name, p] : material->Params)
            EmitParam(out, name, p);
        out << YAML::EndMap;

        if (!material->Textures.empty()) {
            out << YAML::Key << "Textures" << YAML::Value << YAML::BeginMap;
            for (const auto& [name, tex] : material->Textures)
                out << YAML::Key << name << YAML::Value << tex;
            out << YAML::EndMap;
        }

        out << YAML::EndMap; // Material
        out << YAML::EndMap;

        if (!BackupIfNewer(path) || !WriteFileAtomic(path, out.c_str())) {
            ECHELON_LOG_ERROR("[MaterialImporter] Could not write '{}'", path.string());
            return false;
        }
        return true;
    }

} // namespace Echelon
