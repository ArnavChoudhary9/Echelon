#include "Asset/Importers/RenderPipeline/RenderPipelineImporter.hpp"
#include "Core/FileUtils.hpp"
#include "Asset/RenderPipeline/RenderPipelineAsset.hpp"
#include "Core/Log.hpp"

#include "yaml-cpp/yaml.h"

#include <algorithm>
#include <cctype>
#include <exception>
#include <stdexcept>
#include <string>
#include <utility>

namespace Echelon {

    // ------------------------------------------------------------------
    // String -> enum helpers (case-insensitive)
    // ------------------------------------------------------------------

    static std::string Lower(std::string s) {
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    }

    template<class T>
    struct Named { const char* Name; const char* Alias; T Value; };

    static constexpr Named<TextureFormat> kFormats[] = {
        { "RGBA8_UNORM",        "rgba8",   TextureFormat::RGBA8_UNORM },
        { "RGBA8_SRGB",         "srgb8",   TextureFormat::RGBA8_SRGB },
        { "BGRA8_UNORM",        "bgra8",   TextureFormat::BGRA8_UNORM },
        { "BGRA8_SRGB",         nullptr,   TextureFormat::BGRA8_SRGB },
        { "R8_UNORM",           "r8",      TextureFormat::R8_UNORM },
        { "RG8_UNORM",          "rg8",     TextureFormat::RG8_UNORM },
        { "R16_FLOAT",          "r16f",    TextureFormat::R16_FLOAT },
        { "RG16_FLOAT",         "rg16f",   TextureFormat::RG16_FLOAT },
        { "RGBA16_FLOAT",       "rgba16f", TextureFormat::RGBA16_FLOAT },
        { "R32_FLOAT",          "r32f",    TextureFormat::R32_FLOAT },
        { "RG32_FLOAT",         "rg32f",   TextureFormat::RG32_FLOAT },
        { "RGBA32_FLOAT",       "rgba32f", TextureFormat::RGBA32_FLOAT },
        { "D16_UNORM",          "d16",     TextureFormat::D16_UNORM },
        { "D24_UNORM_S8_UINT",  "d24s8",   TextureFormat::D24_UNORM_S8_UINT },
        { "D32_FLOAT",          "d32",     TextureFormat::D32_FLOAT },
        { "D32_FLOAT_S8_UINT",  "d32s8",   TextureFormat::D32_FLOAT_S8_UINT },
    };

    static constexpr Named<PassType> kPassTypes[] = {
        { "graphics",   nullptr, PassType::Graphics },
        { "fullscreen", nullptr, PassType::Fullscreen },
        { "compute",    nullptr, PassType::Compute },
    };

    static constexpr Named<ResourceSizePolicy> kSizes[] = {
        { "swapchain", nullptr, ResourceSizePolicy::SwapchainRelative },
        { "fixed",     nullptr, ResourceSizePolicy::Fixed },
    };

    static constexpr Named<LoadOp> kLoads[] = {
        { "clear",    nullptr, LoadOp::Clear },
        { "load",     nullptr, LoadOp::Load },
        { "dontcare", nullptr, LoadOp::DontCare },
    };

    static constexpr Named<StoreOp> kStores[] = {
        { "store",    nullptr, StoreOp::Store },
        { "dontcare", nullptr, StoreOp::DontCare },
    };

    /** @brief The value called @p raw; throws, naming @p where and the accepted names, if there is none. */
    template<class T, size_t N>
    static T Parse(const std::string& raw, const Named<T> (&values)[N], const std::string& where) {
        const std::string s = Lower(raw);
        std::string accepted;
        for (const auto& v : values) {
            if (s == Lower(v.Name) || (v.Alias && s == v.Alias)) return v.Value;
            accepted += (accepted.empty() ? "" : ", ") + std::string(v.Name);
        }
        throw std::runtime_error(where + " '" + raw + "' is unknown; use one of: " + accepted);
    }

    /** @brief The text of an optional key: @p def without the key, @p empty without a value. A list or map is no name, so Parse() refuses it. */
    static std::string ReadName(const YAML::Node& n, const char* def, const char* empty) {
        if (!n.IsDefined()) return def;
        if (n.IsNull() || (n.IsScalar() && n.Scalar().empty())) return empty;
        return n.IsScalar() ? n.Scalar() : "(not a name)";
    }

    // ------------------------------------------------------------------
    // Limits: these numbers go straight to the GPU API
    // ------------------------------------------------------------------
    static constexpr double kMaxResourceSide = 16384;   // the usual GPU texture limit
    static constexpr double kMaxScale        = 4;       // of the viewport
    static constexpr double kMaxSamples      = 64;      // the backend lowers it to what the GPU supports
    static constexpr double kMaxGroupCount   = 65535;   // per axis, guaranteed by OpenGL and Vulkan
    static constexpr double kMaxBinding      = 79;      // OpenGL guarantees 80 texture units

    /** @brief Read a number, moving it into [min, max] (with a warning) if it is outside. */
    static double ReadInRange(const YAML::Node& n, const char* what, const std::string& path,
                              uint32_t def, double min, double max) {
        // Read as double so negative, huge and .inf values are seen; the uint32_t fallback keeps hex working.
        const double value   = n.as<double>(n.as<uint32_t>(def));
        const double clamped = value >= min ? std::min(value, max) : min;   // NaN becomes min
        if (clamped != value)
            ECHELON_LOG_WARN("[RenderPipelineImporter] '{}': {} {} is out of range; using {}.",
                             path, what, value, clamped);
        return clamped;
    }

    static uint32_t ReadCount(const YAML::Node& n, const char* what, const std::string& path,
                              uint32_t def, double min, double max) {
        return static_cast<uint32_t>(ReadInRange(n, what, path, def, min, max));
    }

    // ------------------------------------------------------------------
    // Node parsers
    // ------------------------------------------------------------------

    static void ReadOps(const YAML::Node& n, const std::string& pass, AttachmentRef& a) {
        const std::string where = "pass '" + pass + "', output '" + a.Resource + "': ";
        a.Load  = Parse(ReadName(n["load"], "clear", "dontcare"), kLoads, where + "load");
        a.Store = Parse(ReadName(n["store"], "store", "dontcare"), kStores, where + "store");
    }

    static AttachmentRef ParseColor(const YAML::Node& n, const std::string& pass) {
        AttachmentRef a;
        a.Resource = n["resource"].as<std::string>("");
        ReadOps(n, pass, a);
        if (const YAML::Node cl = n["clear"]; cl && cl.IsSequence() && cl.size() >= 4) {
            a.ColorClear = ClearColor{ cl[0].as<float>(0.0f), cl[1].as<float>(0.0f),
                                       cl[2].as<float>(0.0f), cl[3].as<float>(1.0f) };
        }
        return a;
    }

    static AttachmentRef ParseDepth(const YAML::Node& n, const std::string& pass) {
        AttachmentRef a;
        a.Resource = n["resource"].as<std::string>("");
        ReadOps(n, pass, a);
        if (const YAML::Node cl = n["clear"]) {
            a.DepthClear.Depth   = cl["depth"].as<float>(1.0f);
            a.DepthClear.Stencil = cl["stencil"].as<uint32_t>(0u);
        }
        return a;
    }

    // ------------------------------------------------------------------
    // Import
    // ------------------------------------------------------------------

    ImportResult RenderPipelineImporter::Import(const ImportContext& ctx) {
        const std::string path = ctx.GetPathString();
        try {
            YAML::Node root = YAML::LoadFile(path);
            WarnIfNewer(root, path);
            YAML::Node node = root["RenderPipeline"] ? root["RenderPipeline"] : root;

            RenderPipelineDesc d;

            if (const YAML::Node resources = node["resources"]) {
                for (const auto& r : resources) {
                    ResourceDesc rd;
                    rd.Name   = r["name"].as<std::string>("");
                    rd.Format = Parse(ReadName(r["format"], "RGBA8_UNORM", "RGBA8_UNORM"), kFormats,
                                      "resource '" + rd.Name + "': format");
                    rd.SizePolicy = Parse(ReadName(r["size"], "swapchain", "swapchain"), kSizes,
                                          "resource '" + rd.Name + "': size");
                    if (rd.SizePolicy == ResourceSizePolicy::Fixed) {
                        rd.Width  = ReadCount(r["width"], "width", path, 0, 1, kMaxResourceSide);
                        rd.Height = ReadCount(r["height"], "height", path, 0, 1, kMaxResourceSide);
                    } else {
                        rd.Scale  = static_cast<float>(ReadInRange(r["scale"], "scale", path, 1, 0, kMaxScale));
                    }
                    d.Resources.push_back(std::move(rd));
                }
            }

            if (const YAML::Node passes = node["passes"]) {
                for (const auto& p : passes) {
                    PassDesc pd;
                    pd.Name    = p["name"].as<std::string>("");
                    pd.Type    = Parse(ReadName(p["type"], "graphics", "graphics"), kPassTypes,
                                       "pass '" + pd.Name + "': type");
                    pd.Enabled = p["enabled"].as<bool>(true);
                    pd.Shader  = p["shader"].as<std::string>("");
                    pd.Samples = ReadCount(p["samples"], "samples", path, 1, 1, kMaxSamples);

                    if (const YAML::Node cols = p["color"]) {
                        for (const auto& c : cols) pd.ColorOutputs.push_back(ParseColor(c, pd.Name));
                    }
                    if (const YAML::Node dep = p["depth"]) {
                        pd.DepthOutput = ParseDepth(dep, pd.Name);
                    }
                    if (const YAML::Node ins = p["inputs"]) {
                        for (const auto& in : ins) {
                            PassInput pi;
                            pi.Resource       = in["resource"].as<std::string>("");
                            pi.Binding        = ReadCount(in["binding"], "binding", path, 0, 0, kMaxBinding);
                            pi.AsStorageImage  = in["storage"].as<bool>(false);
                            pd.Inputs.push_back(std::move(pi));
                        }
                    }
                    if (const YAML::Node g = p["groups"]; g && g.IsSequence() && g.size() >= 3) {
                        pd.GroupCountX = ReadCount(g[0], "groups", path, 0, 0, kMaxGroupCount);
                        pd.GroupCountY = ReadCount(g[1], "groups", path, 0, 0, kMaxGroupCount);
                        pd.GroupCountZ = ReadCount(g[2], "groups", path, 0, 0, kMaxGroupCount);
                    }

                    d.Passes.push_back(std::move(pd));
                }
            }

            auto asset = CreateRef<RenderPipelineAsset>(std::move(d));
            ECHELON_LOG_INFO("[RenderPipelineImporter] Loaded '{}' ({} resource(s), {} pass(es)).",
                             path, asset->GetDescription().Resources.size(),
                             asset->GetDescription().Passes.size());
            return ImportResult(asset);
        }
        catch (const std::exception& e) {
            return ImportResult(std::string(e.what()));   // logged by the AssetManager, with the file
        }
    }

} // namespace Echelon
