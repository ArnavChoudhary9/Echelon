#include "Asset/Importers/Shader/ShaderImporter.hpp"
#include "Core/FileUtils.hpp"               // IsInside()
#include "Asset/Shader/ShaderAsset.hpp"
#include "Project/Project.hpp"
#include "Renderer/RendererService.hpp"   // the selected renderer's shader folder
#include "Core/Log.hpp"

#include <slang.h>
#include <slang-com-ptr.h>
#include <slang-com-helper.h>

#include <fstream>
#include <sstream>
#include <exception>
#include <vector>
#include <string>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <utility>

namespace Echelon {

    using Slang::ComPtr;

    // ------------------------------------------------------------------
    // Global session — created once, reused across imports and hot-reloads.
    // ------------------------------------------------------------------
    static slang::IGlobalSession* GetGlobalSession() {
        static ComPtr<slang::IGlobalSession> s_Global = [] {
            ComPtr<slang::IGlobalSession> g;
            slang::createGlobalSession(g.writeRef());
            return g;
        }();
        return s_Global.get();
    }

    // ------------------------------------------------------------------
    // What a shader may #include and import. Slang asks this for every file, so a project from
    // someone else can't read the rest of the disk. Resolved paths, or ".." and links would lead out.
    // ------------------------------------------------------------------
    class ShaderFiles final : public ISlangFileSystem {
    public:
        explicit ShaderFiles(const fs::path& shader) {
            std::error_code ec;
            Allow(fs::canonical(shader, ec).parent_path());
            if (const auto project = Project::GetActive())
                Allow(fs::current_path(ec) / project->GetRootDirectory());
            for (const std::string& name : RendererLoader::InstalledRenderers())
                Allow(RendererLoader::RenderersDir() / name / "Shaders");
        }

        SLANG_NO_THROW SlangResult SLANG_MCALL loadFile(const char* path, ISlangBlob** outBlob) override {
            try {
                const FileStamp stamp = FileStamp::Of(path);   // before reading, so a later change shows
                std::error_code ec;
                const fs::path file = fs::canonical(path, ec);
                if (ec) {
                    Inputs.push_back(stamp);
                    return SLANG_E_NOT_FOUND;
                }
                if (fs::is_directory(file, ec)) return SLANG_E_NOT_FOUND;
                if (!fs::is_regular_file(file, ec) ||
                    std::none_of(m_Allowed.begin(), m_Allowed.end(),
                                 [&](const fs::path& folder) { return IsInside(file, folder); })) {
                    Refused = path;
                    return SLANG_E_NOT_FOUND;
                }
                Inputs.push_back(stamp);
                std::ifstream in(file, std::ios::binary);
                if (!in.is_open()) return SLANG_E_CANNOT_OPEN;
                std::stringstream text;
                text << in.rdbuf();
                const std::string bytes = text.str();
                // An empty file is valid, an empty blob is not.
                *outBlob = bytes.empty() ? slang_createBlob("\n", 1) : slang_createBlob(bytes.data(), bytes.size());
                return *outBlob ? SLANG_OK : SLANG_FAIL;
            } catch (...) {
                return SLANG_FAIL;   // no exception may cross into Slang
            }
        }

        // Only the plain interface: Slang then resolves paths itself and reads nothing any other way.
        SLANG_NO_THROW void* SLANG_MCALL castAs(const SlangUUID& guid) override { return getInterface(guid); }
        SLANG_IUNKNOWN_ALL

        std::vector<FileStamp> Inputs;    // read, or looked for and missing; not the refused ones
        std::string            Refused;   // the last file that exists but may not be read

    private:
        void Allow(const fs::path& folder) {
            std::error_code ec;
            const fs::path real = fs::canonical(folder, ec);
            if (!ec) m_Allowed.push_back(real);
        }
        ISlangUnknown* getInterface(const SlangUUID& guid) {
            return guid == ISlangUnknown::getTypeGuid() || guid == ISlangCastable::getTypeGuid() ||
                   guid == ISlangFileSystem::getTypeGuid() ? this : nullptr;
        }

        std::vector<fs::path> m_Allowed;
        std::atomic<uint32_t> m_refCount{ 0 };   // the name SLANG_IUNKNOWN_ALL uses
    };

    // ------------------------------------------------------------------
    // Slang → engine enum/format mapping
    // ------------------------------------------------------------------
    static ShaderStage ToShaderStage(SlangStage stage) {
        switch (stage) {
            case SLANG_STAGE_VERTEX:   return ShaderStage::Vertex;
            case SLANG_STAGE_FRAGMENT: return ShaderStage::Fragment;
            case SLANG_STAGE_GEOMETRY: return ShaderStage::Geometry;
            case SLANG_STAGE_HULL:     return ShaderStage::TessellationControl;
            case SLANG_STAGE_DOMAIN:   return ShaderStage::TessellationEvaluation;
            case SLANG_STAGE_COMPUTE:  return ShaderStage::Compute;
            default:                   return ShaderStage::Vertex;
        }
    }

    // Map a Slang scalar+component count to an engine VertexAttributeFormat.
    static VertexAttributeFormat ToVertexFormat(slang::TypeReflection* type) {
        const unsigned comps = static_cast<unsigned>(type->getElementCount() > 0
                                                     ? type->getElementCount() : 1);
        const auto scalar = type->getScalarType();

        switch (scalar) {
            case slang::TypeReflection::Float32:
                switch (comps) {
                    case 1:  return VertexAttributeFormat::Float;
                    case 2:  return VertexAttributeFormat::Float2;
                    case 3:  return VertexAttributeFormat::Float3;
                    default: return VertexAttributeFormat::Float4;
                }
            case slang::TypeReflection::Int32:
                switch (comps) {
                    case 1:  return VertexAttributeFormat::Int;
                    case 2:  return VertexAttributeFormat::Int2;
                    case 3:  return VertexAttributeFormat::Int3;
                    default: return VertexAttributeFormat::Int4;
                }
            case slang::TypeReflection::UInt32:
                switch (comps) {
                    case 1:  return VertexAttributeFormat::UInt;
                    case 2:  return VertexAttributeFormat::UInt2;
                    case 3:  return VertexAttributeFormat::UInt3;
                    default: return VertexAttributeFormat::UInt4;
                }
            default:
                return VertexAttributeFormat::Float3;
        }
    }

    // Emit vertex inputs from a varying-input variable: recurse structs, else emit one.
    static void CollectVertexInputs(slang::VariableLayoutReflection* var,
                                    std::vector<ReflectedVertexInput>& out) {
        slang::TypeLayoutReflection* tl = var->getTypeLayout();
        if (tl->getKind() == slang::TypeReflection::Kind::Struct) {
            const unsigned fields = tl->getFieldCount();
            for (unsigned f = 0; f < fields; ++f)
                CollectVertexInputs(tl->getFieldByIndex(f), out);
            return;
        }

        ReflectedVertexInput vi;
        vi.Name     = var->getName() ? var->getName() : "";
        vi.Location = static_cast<uint32_t>(var->getOffset(SLANG_PARAMETER_CATEGORY_VARYING_INPUT));
        vi.Format   = ToVertexFormat(var->getType());
        out.push_back(std::move(vi));
    }

    // False for what cannot be bound: separate textures and samplers, typed and append
    // buffers, and 1D, multisampled or cube-array textures.
    static bool ClassifyResource(slang::TypeLayoutReflection* tl, ResourceKind& kind) {
        if (tl->getKind() != slang::TypeReflection::Kind::Resource || tl->getBindingRangeCount() != 1)
            return false;
        slang::TypeReflection* type = tl->getType();
        const auto binding = tl->getBindingRangeType(0);
        if (binding == slang::BindingType::RawBuffer || binding == slang::BindingType::MutableRawBuffer) {
            kind = ResourceKind::StorageBuffer;
            const SlangResourceAccess access = type->getResourceAccess();
            return access != SLANG_RESOURCE_ACCESS_APPEND && access != SLANG_RESOURCE_ACCESS_CONSUME;
        }
        if (binding == slang::BindingType::CombinedTextureSampler) kind = ResourceKind::SampledTexture;
        else if (binding == slang::BindingType::MutableTexture)    kind = ResourceKind::StorageTexture;
        else return false;

        const SlangResourceShape shape = type->getResourceShape();
        const auto base = static_cast<SlangResourceShape>(shape & SLANG_RESOURCE_BASE_SHAPE_MASK);
        const bool isArray = (shape & SLANG_TEXTURE_ARRAY_FLAG) != 0;
        return base != SLANG_TEXTURE_1D && !(shape & SLANG_TEXTURE_MULTISAMPLE_FLAG)
            && !(base == SLANG_TEXTURE_CUBE && isArray);
    }

    // ------------------------------------------------------------------
    // Reflection extraction
    // ------------------------------------------------------------------
    static void ExtractReflection(slang::ProgramLayout* layout, uint32_t programStageMask,
                                  ShaderReflection& refl) {
        // Vertex inputs: from the vertex entry point's parameters.
        const unsigned epCount = layout->getEntryPointCount();
        for (unsigned e = 0; e < epCount; ++e) {
            slang::EntryPointReflection* ep = layout->getEntryPointByIndex(e);
            if (ep->getStage() != SLANG_STAGE_VERTEX) continue;
            for (unsigned p = 0; p < ep->getParameterCount(); ++p) {
                slang::VariableLayoutReflection* param = ep->getParameterByIndex(p);
                if (param->getCategory() != slang::ParameterCategory::VaryingInput) continue;
                CollectVertexInputs(param, refl.VertexInputs);
            }
        }
        std::sort(refl.VertexInputs.begin(), refl.VertexInputs.end(),
                  [](const ReflectedVertexInput& a, const ReflectedVertexInput& b) {
                      return a.Location < b.Location;
                  });

        // Entry-point parameters other than varyings and system values (`uniform` ones).
        for (unsigned e = 0; e < epCount; ++e) {
            slang::EntryPointReflection* ep = layout->getEntryPointByIndex(e);
            for (unsigned p = 0; p < ep->getParameterCount(); ++p) {
                slang::VariableLayoutReflection* param = ep->getParameterByIndex(p);
                const auto category = param->getCategory();
                if (category != slang::ParameterCategory::None &&
                    category != slang::ParameterCategory::VaryingInput &&
                    category != slang::ParameterCategory::VaryingOutput)
                    refl.Unbindable.push_back(param->getName() ? param->getName() : "");
            }
        }

        // Global parameters: constant buffers → UBOs; textures/samplers → samplers.
        const unsigned paramCount = layout->getParameterCount();
        for (unsigned i = 0; i < paramCount; ++i) {
            slang::VariableLayoutReflection* p  = layout->getParameterByIndex(i);
            slang::TypeLayoutReflection*     tl = p->getTypeLayout();
            const auto kind = tl->getKind();

            if (kind == slang::TypeReflection::Kind::ConstantBuffer) {
                slang::TypeLayoutReflection* content = tl->getElementTypeLayout();
                if (p->getCategory() == slang::ParameterCategory::PushConstantBuffer ||
                    (content && content->getBindingRangeCount() > 0))   // resources inside the block
                    refl.Unbindable.push_back(p->getName() ? p->getName() : "");

                ReflectedUniformBuffer ub;
                ub.Name      = p->getName() ? p->getName() : "";
                ub.Binding   = p->getBindingIndex();
                ub.Set       = p->getBindingSpace();
                ub.StageMask = programStageMask;

                slang::TypeLayoutReflection* elem = tl->getElementTypeLayout();
                if (elem) {
                    ub.Size = static_cast<uint32_t>(elem->getSize(SLANG_PARAMETER_CATEGORY_UNIFORM));
                    const unsigned members = elem->getFieldCount();
                    for (unsigned m = 0; m < members; ++m) {
                        slang::VariableLayoutReflection* fld = elem->getFieldByIndex(m);
                        ReflectedUniformMember rm;
                        rm.Name   = fld->getName() ? fld->getName() : "";
                        rm.Offset = static_cast<uint32_t>(fld->getOffset(SLANG_PARAMETER_CATEGORY_UNIFORM));
                        rm.Size   = static_cast<uint32_t>(fld->getTypeLayout()->getSize(SLANG_PARAMETER_CATEGORY_UNIFORM));
                        // Fallback: derive total size if the buffer size came back 0.
                        if (ub.Size == 0) ub.Size = rm.Offset + rm.Size;
                        else              ub.Size = std::max<uint32_t>(ub.Size, rm.Offset + rm.Size);
                        ub.Members.push_back(std::move(rm));
                    }
                }
                refl.UniformBuffers.push_back(std::move(ub));
            }
            else if (kind == slang::TypeReflection::Kind::Resource ||
                     kind == slang::TypeReflection::Kind::SamplerState) {
                ReflectedSampler s;
                s.Name    = p->getName() ? p->getName() : "";
                s.Binding = p->getBindingIndex();
                s.Set     = p->getBindingSpace();

                // Capture the texture dimensionality from Slang's resource shape so the
                // renderer binds the matching texture kind (2D vs cube vs array vs 3D).
                if (kind == slang::TypeReflection::Kind::Resource) {
                    if (slang::TypeReflection* type = tl->getType()) {
                        const SlangResourceShape shape = type->getResourceShape();
                        const SlangResourceShape base  =
                            static_cast<SlangResourceShape>(shape & SLANG_RESOURCE_BASE_SHAPE_MASK);
                        const bool isArray = (shape & SLANG_TEXTURE_ARRAY_FLAG) != 0;
                        switch (base) {
                            case SLANG_TEXTURE_CUBE: s.Dimension = SamplerDimension::TextureCube; break;
                            case SLANG_TEXTURE_3D:   s.Dimension = SamplerDimension::Texture3D;   break;
                            case SLANG_TEXTURE_2D:
                                s.Dimension = isArray ? SamplerDimension::Texture2DArray
                                                      : SamplerDimension::Texture2D;
                                break;
                            default:                 s.Dimension = SamplerDimension::Texture2D;   break;
                        }
                    }
                }
                if (!ClassifyResource(tl, s.Kind))
                    refl.Unbindable.push_back(s.Name);
                refl.Samplers.push_back(std::move(s));
            }
            else if (p->getCategory() != slang::ParameterCategory::SpecializationConstant) {
                // Loose uniforms, ParameterBlock<>, resource arrays, structs holding resources.
                refl.Unbindable.push_back(p->getName() ? p->getName() : "");
            }
        }
    }

    /** @brief True if the SPIR-V declares a push constant block, which is also where entry-point uniforms go. */
    static bool UsesPushConstants(const std::vector<uint8_t>& spirv) {
        constexpr size_t   kHeaderWords  = 5;
        constexpr uint32_t kOpVariable   = 59;
        constexpr uint32_t kPushConstant = 9;   // its storage class, the fourth word
        std::vector<uint32_t> words(spirv.size() / sizeof(uint32_t));
        std::memcpy(words.data(), spirv.data(), words.size() * sizeof(uint32_t));
        for (size_t i = kHeaderWords; i < words.size() && (words[i] >> 16) != 0; i += words[i] >> 16)
            if ((words[i] & 0xFFFF) == kOpVariable && i + 3 < words.size() && words[i + 3] == kPushConstant)
                return true;
        return false;
    }

    // ------------------------------------------------------------------
    // Import
    // ------------------------------------------------------------------
    static ImportResult Compile(const ImportContext& ctx, ShaderFiles& files) {
        const std::string path = ctx.GetPathString();

        try {
            slang::IGlobalSession* global = GetGlobalSession();
            if (!global)
                return ImportResult("Slang: failed to create global session");

            // Target SPIR-V. spirv_1_5 is broadly supported; GL_ARB_gl_spirv ingests it.
            slang::TargetDesc target = {};
            target.format  = SLANG_SPIRV;
            target.profile = global->findProfile("spirv_1_5");

            // Search paths: the shader's own directory + the shader-include directory
            // (the selected renderer's Shaders/), where it ships its shared modules (e.g. Ray.slang)
            // — so any shader anywhere can `import` them (the shared constant system).
            const std::string dir       = ctx.GetPath().parent_path().string();
            const std::string engineDir = Renderer::Get().GetFile("Shaders").string();

            std::vector<const char*> searchPaths;
            if (!dir.empty())       searchPaths.push_back(dir.c_str());
            if (!engineDir.empty()) searchPaths.push_back(engineDir.c_str());

            // Preserve entry-point names in the SPIR-V (Slang emits "main" by
            // default). glSpecializeShader looks up the entry by its emitted name,
            // so this keeps "vertexMain"/"fragmentMain" and lets one module carry
            // multiple distinct entry points.
            slang::CompilerOptionEntry options[1] = {};
            options[0].name             = slang::CompilerOptionName::VulkanUseEntryPointName;
            options[0].value.kind       = slang::CompilerOptionValueKind::Int;
            options[0].value.intValue0  = 1;

            slang::SessionDesc sd = {};
            sd.targets              = &target;
            sd.targetCount          = 1;
            sd.searchPaths          = searchPaths.data();
            sd.searchPathCount      = static_cast<SlangInt>(searchPaths.size());
            sd.fileSystem           = &files;
            sd.compilerOptionEntries    = options;
            sd.compilerOptionEntryCount = 1;
            // Match glm's column-major storage so shaders use the natural mul(M, v).
            sd.defaultMatrixLayoutMode = SLANG_MATRIX_LAYOUT_COLUMN_MAJOR;

            ComPtr<slang::ISession> session;
            if (SLANG_FAILED(global->createSession(sd, session.writeRef())))
                return ImportResult("Slang: failed to create session");

            // Read the source ourselves (robust vs. search-path module resolution).
            std::ifstream fin(path, std::ios::binary);
            if (!fin.is_open())
                return ImportResult("Slang: cannot open '" + path + "'");
            std::stringstream ss;
            ss << fin.rdbuf();
            const std::string source = ss.str();

            // The full path, not the file name: a project's Base.slang must not clash with the
            // renderer's module of that name when it imports it.
            const std::string& moduleName = path;

            ComPtr<slang::IBlob> diagnostics;
            slang::IModule* module = session->loadModuleFromSourceString(
                moduleName.c_str(), path.c_str(), source.c_str(), diagnostics.writeRef());
            if (!module)
                return ImportResult("Slang: failed to load module '" + path + "': " +
                    (diagnostics ? static_cast<const char*>(diagnostics->getBufferPointer()) : "unknown"));
            if (diagnostics && diagnostics->getBufferSize())
                ECHELON_LOG_WARN("[ShaderImporter] '{}': {}", path,
                                 static_cast<const char*>(diagnostics->getBufferPointer()));

            // Gather all [shader(...)] entry points defined in the module.
            const SlangInt32 epCount = module->getDefinedEntryPointCount();
            if (epCount == 0)
                return ImportResult("Slang: no [shader(...)] entry points in '" + path + "'");

            std::vector<ComPtr<slang::IEntryPoint>> entryPoints;
            std::vector<slang::IComponentType*>     components;
            components.push_back(module);
            for (SlangInt32 i = 0; i < epCount; ++i) {
                ComPtr<slang::IEntryPoint> ep;
                if (SLANG_FAILED(module->getDefinedEntryPoint(i, ep.writeRef())) || !ep)
                    return ImportResult("Slang: failed to get entry point");
                entryPoints.push_back(ep);
                components.push_back(ep.get());
            }

            // Compose + link the program.
            ComPtr<slang::IComponentType> composed;
            {
                ComPtr<slang::IBlob> d;
                if (SLANG_FAILED(session->createCompositeComponentType(
                        components.data(), static_cast<SlangInt>(components.size()),
                        composed.writeRef(), d.writeRef()))) {
                    return ImportResult(std::string("Slang: compose failed: ") +
                        (d ? static_cast<const char*>(d->getBufferPointer()) : "unknown"));
                }
            }
            ComPtr<slang::IComponentType> program;
            {
                ComPtr<slang::IBlob> d;
                if (SLANG_FAILED(composed->link(program.writeRef(), d.writeRef()))) {
                    return ImportResult(std::string("Slang: link failed: ") +
                        (d ? static_cast<const char*>(d->getBufferPointer()) : "unknown"));
                }
            }

            slang::ProgramLayout* layout = program->getLayout(0, diagnostics.writeRef());
            if (!layout)
                return ImportResult("Slang: no program layout for '" + path + "'");

            // Compute the union of stages present (used for UBO stage masks).
            uint32_t programStageMask = 0;
            for (unsigned e = 0; e < layout->getEntryPointCount(); ++e)
                programStageMask |= StageBit(ToShaderStage(layout->getEntryPointByIndex(e)->getStage()));

            // Build the ShaderDesc: one SPIR-V stage per entry point.
            ShaderDesc desc;
            desc.DebugName = ctx.GetPath().stem().string();
            for (SlangInt32 i = 0; i < epCount; ++i) {
                ComPtr<slang::IBlob> code, d;
                if (SLANG_FAILED(program->getEntryPointCode(i, 0, code.writeRef(), d.writeRef())) || !code) {
                    return ImportResult(std::string("Slang: SPIR-V codegen failed: ") +
                        (d ? static_cast<const char*>(d->getBufferPointer()) : "unknown"));
                }

                slang::EntryPointReflection* epr = layout->getEntryPointByIndex(i);

                ShaderStageDesc stage;
                stage.Stage      = ToShaderStage(epr->getStage());
                stage.Format     = ShaderSourceFormat::SPIRV;
                stage.EntryPoint = epr->getName() ? epr->getName() : "main";
                const auto* bytes = static_cast<const uint8_t*>(code->getBufferPointer());
                stage.Source.assign(bytes, bytes + code->getBufferSize());
                desc.Stages.push_back(std::move(stage));
            }

            ExtractReflection(layout, programStageMask, desc.Reflection);

            // Refused here, before any upload: OpenGL has no push constants, and AMD's driver ends the
            // process when it is handed one.
            if (std::any_of(desc.Stages.begin(), desc.Stages.end(),
                            [](const ShaderStageDesc& stage) { return UsesPushConstants(stage.Source); })) {
                std::string names;
                for (const auto& name : desc.Reflection.Unbindable)
                    names += (names.empty() ? "'" : ", '") + name + "'";
                return ImportResult("cannot bind " + names + ": entry-point uniforms and push constants are not "
                                    "supported. Use a top-level ConstantBuffer<> instead.");
            }

            auto asset = CreateRef<ShaderAsset>();
            asset->SetDesc(std::move(desc));

            ECHELON_LOG_INFO("[ShaderImporter] Compiled '{}' ({} stages, {} vtx inputs, {} UBOs, {} samplers).",
                             path, epCount, asset->GetReflection().VertexInputs.size(),
                             asset->GetReflection().UniformBuffers.size(),
                             asset->GetReflection().Samplers.size());
            return ImportResult(asset);
        }
        catch (const std::exception& e) {
            ECHELON_LOG_ERROR("[ShaderImporter] Exception compiling '{}': {}", path, e.what());
            return ImportResult(std::string("Exception: ") + e.what());
        }
    }

    ImportResult ShaderImporter::Import(const ImportContext& ctx) {
        const ComPtr<ShaderFiles> files(new ShaderFiles(ctx.GetPath()));
        ImportResult result = Compile(ctx, *files);
        if (!result.IsSuccess() && !files->Refused.empty())
            result = ImportResult("'" + files->Refused + "' is outside the project and the renderers' shader folders, "
                                  "so a shader can't read it. " + result.GetMessage());
        if (const auto shader = result.GetAs<ShaderAsset>())
            for (const FileStamp& input : files->Inputs)
                if (fs::exists(input.Status)) shader->SourceFiles.push_back(input.Path.string());
        result.SetInputs(std::move(files->Inputs));
        return result;
    }

} // namespace Echelon
