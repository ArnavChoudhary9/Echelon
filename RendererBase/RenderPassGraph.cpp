#include "RenderPassGraph.hpp"

#include "GraphicsAPI/Device.hpp"
#include "GraphicsAPI/RenderPass.hpp"
#include "GraphicsAPI/Framebuffer.hpp"
#include "GraphicsAPI/CommandBuffer.hpp"
#include "GraphicsAPI/Texture.hpp"
#include "RendererLog.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace Echelon {

    // ------------------------------------------------------------------
    // Helpers
    // ------------------------------------------------------------------

    static bool IsBackbuffer(const std::string& resource) {
        return resource == kBackbufferResource;
    }

    // Format of a declared resource (fallback when the name is unknown / $backbuffer).
    static TextureFormat ResourceFormat(const RenderPipelineDesc& desc,
                                        const std::string& resource,
                                        TextureFormat fallback) {
        for (const auto& r : desc.Resources)
            if (r.Name == resource) return r.Format;
        return fallback;
    }

    // The resource a pass sizes itself from: first color output, else depth output.
    static const std::string* PrimaryOutputResource(const PassDesc& pass) {
        if (!pass.ColorOutputs.empty())
            return &pass.ColorOutputs.front().Resource;
        if (pass.DepthOutput)
            return &pass.DepthOutput->Resource;
        return nullptr;
    }

    void RenderPassGraph::ResolveResourceSize(const std::string& resource,
                                              uint32_t& outW, uint32_t& outH) const {
        for (const auto& r : m_Desc.Resources) {
            if (r.Name != resource) continue;
            if (r.SizePolicy == ResourceSizePolicy::Fixed) {
                outW = std::max(1u, r.Width);
                outH = std::max(1u, r.Height);
            } else {
                outW = static_cast<uint32_t>(std::max(1.0f, std::round(m_Width  * r.Scale)));
                outH = static_cast<uint32_t>(std::max(1.0f, std::round(m_Height * r.Scale)));
            }
            return;
        }
        // Unknown / $backbuffer -> output size.
        outW = m_Width;
        outH = m_Height;
    }

    void RenderPassGraph::ComputePassSize(const PassDesc& pass,
                                          uint32_t& outW, uint32_t& outH) const {
        const std::string* primary = PrimaryOutputResource(pass);
        if (!primary || IsBackbuffer(*primary)) {
            outW = m_Width;
            outH = m_Height;
            return;
        }
        ResolveResourceSize(*primary, outW, outH);
    }

    // ------------------------------------------------------------------
    // Compile
    // ------------------------------------------------------------------

    bool RenderPassGraph::CompileFrom(const RenderPipelineDesc& desc,
                                      const Ref<Device>& device) {
        m_Device = device;
        m_Desc   = desc;
        m_Order.clear();
        m_PassIndexByName.clear();
        m_ResourceProducers.clear();
        m_ComputeResources.clear();
        m_ClearPass = nullptr;
        m_ClearFB   = nullptr;

        if (!device) {
            RENDERER_LOG_ERROR("RenderPassGraph: no device");
            return false;
        }

        // ---- Enabled passes only ----
        std::vector<const PassDesc*> passes;
        for (const auto& p : desc.Passes)
            if (p.Enabled) passes.push_back(&p);

        // Pipelines, input sets and callbacks are all keyed by pass name.
        std::unordered_set<std::string> passNames;
        for (const PassDesc* p : passes) {
            if (p->Name.empty()) {
                RENDERER_LOG_ERROR("RenderPassGraph: a pass has no name; every pass needs a unique name");
                return false;
            }
            if (!passNames.insert(p->Name).second) {
                RENDERER_LOG_ERROR("RenderPassGraph: more than one pass is named '{}'; pass names must be unique",
                              p->Name);
                return false;
            }
        }

        // ---- Declared resource names (for validation) ----
        std::unordered_set<std::string> declared;
        for (const auto& r : desc.Resources) {
            if (!declared.insert(r.Name).second) {
                RENDERER_LOG_ERROR("RenderPassGraph: resource '{}' is declared more than once; resource names must be "
                              "unique", r.Name);
                return false;
            }
        }

        // ---- Producer map: resource -> index into `passes` ----
        std::unordered_map<std::string, size_t> producerOf;
        for (size_t i = 0; i < passes.size(); ++i) {
            const PassDesc& p = *passes[i];
            auto record = [&](const std::string& res) -> bool {
                if (IsBackbuffer(res)) return true;          // external sink, no producer edge
                if (!declared.count(res)) {
                    RENDERER_LOG_ERROR("RenderPassGraph: pass '{}' writes undeclared resource '{}'", p.Name, res);
                    return false;
                }
                if (!producerOf.emplace(res, i).second) {
                    RENDERER_LOG_ERROR("RenderPassGraph: resource '{}' written by more than one pass", res);
                    return false;
                }
                return true;
            };
            for (const auto& c : p.ColorOutputs) if (!record(c.Resource)) return false;
            if (p.DepthOutput)                    if (!record(p.DepthOutput->Resource)) return false;
            // A compute pass "produces" the storage images it writes (its AsStorageImage
            // inputs), so a later pass that samples them gets a real dependency edge.
            if (p.Type == PassType::Compute)
                for (const auto& in : p.Inputs) {
                    if (in.AsStorageImage && IsBackbuffer(in.Resource)) {
                        RENDERER_LOG_ERROR("RenderPassGraph: compute pass '{}' cannot write the backbuffer", p.Name);
                        return false;
                    }
                    if (in.AsStorageImage && !record(in.Resource)) return false;
                }
        }

        // ---- Edges + in-degrees (P depends on producer of each input) ----
        std::vector<std::vector<size_t>> adj(passes.size());
        std::vector<int> indeg(passes.size(), 0);
        for (size_t i = 0; i < passes.size(); ++i) {
            for (const auto& in : passes[i]->Inputs) {
                // A compute pass's storage-image input is an OUTPUT it writes, not a read —
                // it must not create a dependency on its own producer (or itself).
                if (passes[i]->Type == PassType::Compute && in.AsStorageImage) continue;
                if (IsBackbuffer(in.Resource)) {
                    RENDERER_LOG_ERROR("RenderPassGraph: pass '{}' cannot sample the backbuffer", passes[i]->Name);
                    return false;
                }
                auto it = producerOf.find(in.Resource);
                if (it == producerOf.end()) {
                    RENDERER_LOG_ERROR("RenderPassGraph: pass '{}' reads resource '{}' that no pass writes",
                                  passes[i]->Name, in.Resource);
                    return false;
                }
                adj[it->second].push_back(i);
                ++indeg[i];
            }
        }

        // ---- Kahn's algorithm; ties broken by declaration order (smallest index) ----
        std::vector<size_t> order;
        order.reserve(passes.size());
        std::vector<bool> emitted(passes.size(), false);
        while (order.size() < passes.size()) {
            size_t pick = passes.size();
            for (size_t i = 0; i < passes.size(); ++i) {
                if (!emitted[i] && indeg[i] == 0) { pick = i; break; }
            }
            if (pick == passes.size()) {
                RENDERER_LOG_ERROR("RenderPassGraph: cycle in pass dependencies");
                m_Order.clear();
                return false;
            }
            emitted[pick] = true;
            order.push_back(pick);
            for (size_t next : adj[pick]) --indeg[next];
        }

        // ---- Materialise compiled passes in resolved order ----
        m_Order.reserve(order.size());
        for (size_t idx : order) {
            const PassDesc& p = *passes[idx];
            CompiledPass cp;
            cp.Desc = p;
            cp.Backbuffer = std::any_of(p.ColorOutputs.begin(), p.ColorOutputs.end(),
                                        [](const AttachmentRef& a){ return IsBackbuffer(a.Resource); });
            ComputePassSize(p, cp.Width, cp.Height);

            // Create the GPU RenderPass (Graphics / Fullscreen only).
            if (p.Type != PassType::Compute) {
                RenderPassDesc rp;
                for (const auto& c : p.ColorOutputs) {
                    ColorAttachmentDesc ca;
                    ca.Format = ResourceFormat(desc, c.Resource, TextureFormat::RGBA8_UNORM);
                    ca.Load  = c.Load;
                    ca.Store = c.Store;
                    ca.Clear = c.ColorClear;
                    rp.ColorAttachments.push_back(ca);
                }
                if (p.DepthOutput) {
                    DepthAttachmentDesc da;
                    da.Format = ResourceFormat(desc, p.DepthOutput->Resource, TextureFormat::D32_FLOAT);
                    da.Load  = p.DepthOutput->Load;
                    da.Store = p.DepthOutput->Store;
                    da.Clear = p.DepthOutput->DepthClear;
                    rp.DepthAttachment    = da;
                    rp.HasDepthAttachment = true;
                }
                rp.DebugName = "PassGraph_" + p.Name;
                cp.Pass = device->CreateRenderPass(rp);
            }

            m_Order.push_back(std::move(cp));
        }

        // Nothing writes $backbuffer (e.g. an empty pipeline): clear it black each frame
        // instead of leaving stale contents in the output.
        if (std::none_of(m_Order.begin(), m_Order.end(), [](const CompiledPass& cp) { return cp.Backbuffer; })) {
            RenderPassDesc rp;
            ColorAttachmentDesc ca;
            ca.Format = TextureFormat::RGBA8_UNORM;
            ca.Load   = LoadOp::Clear;
            ca.Store  = StoreOp::Store;
            ca.Clear  = ClearColor{ 0.0f, 0.0f, 0.0f, 1.0f };
            rp.ColorAttachments.push_back(ca);
            rp.DebugName = "PassGraph_ClearBackbuffer";
            m_ClearPass = device->CreateRenderPass(rp);
        }

        // ---- Name index + resource producer locations (into m_Order) ----
        for (size_t i = 0; i < m_Order.size(); ++i) {
            const CompiledPass& cp = m_Order[i];
            m_PassIndexByName[cp.Desc.Name] = i;
            for (uint32_t c = 0; c < cp.Desc.ColorOutputs.size(); ++c) {
                const std::string& res = cp.Desc.ColorOutputs[c].Resource;
                if (!IsBackbuffer(res))
                    m_ResourceProducers[res] = AttachmentLocation{ i, false, c };
            }
            if (cp.Desc.DepthOutput)
                m_ResourceProducers[cp.Desc.DepthOutput->Resource] = AttachmentLocation{ i, true, 0 };
            if (cp.Desc.Type == PassType::Compute)
                for (const auto& in : cp.Desc.Inputs)
                    if (in.AsStorageImage)
                        m_ResourceProducers[in.Resource] = AttachmentLocation{ i, false, 0 };
        }

        // ---- Resolve each pass's inputs to producing attachment locations ----
        for (auto& cp : m_Order) {
            cp.Inputs.clear();
            cp.Inputs.reserve(cp.Desc.Inputs.size());
            for (const auto& in : cp.Desc.Inputs) {
                auto it = m_ResourceProducers.find(in.Resource);
                cp.Inputs.push_back(it != m_ResourceProducers.end() ? it->second : AttachmentLocation{});
            }
        }

        if (!CreateFramebuffers()) {
            m_Order.clear();
            m_PassIndexByName.clear();
            m_ResourceProducers.clear();
            m_ComputeResources.clear();
            return false;
        }
        CreateComputeResources();

        RENDERER_LOG_INFO("RenderPassGraph: compiled {} pass(es)", m_Order.size());
        for (const auto& cp : m_Order)
            RENDERER_LOG_DEBUG("  pass '{}' type={} backbuffer={}",
                          cp.Desc.Name, static_cast<int>(cp.Desc.Type), cp.Backbuffer);
        return true;
    }

    // ------------------------------------------------------------------
    // Framebuffers
    // ------------------------------------------------------------------

    bool RenderPassGraph::CreateFramebuffers(bool backbufferOnly) {
        const CompiledPass* owner = nullptr;   // the last $backbuffer pass with its own framebuffer
        for (auto& cp : m_Order) {
            if (backbufferOnly && !cp.Backbuffer) continue;
            if (cp.Backbuffer) { cp.Width = m_Width; cp.Height = m_Height; }
            else               ComputePassSize(cp.Desc, cp.Width, cp.Height);

            // Compute passes have no framebuffer; $backbuffer passes get theirs once there is an output.
            if (cp.Desc.Type == PassType::Compute || (cp.Backbuffer && !m_Output)) {
                cp.FB = nullptr;
                continue;
            }

            // Sampling a bound target is undefined, so a pass that reads an attachment of the
            // previous $backbuffer framebuffer must not draw into any of it.
            const Ref<Texture> previousDepth = cp.Backbuffer && owner ? owner->FB->GetDepthAttachment() : nullptr;
            const bool addsToPrevious = cp.Backbuffer && owner &&
                std::none_of(cp.Inputs.begin(), cp.Inputs.end(), [&](const AttachmentLocation& in) {
                    const Ref<Framebuffer>& source = m_Order[in.PassIndex].FB;
                    return source && (source == owner->FB ||
                                      (in.IsDepth && previousDepth && source->GetDepthAttachment() == previousDepth));
                });

            // A later pass that only adds to the picture draws into the previous one's framebuffer:
            // it needs that pass's depth, and its samples from before the resolve.
            if (addsToPrevious && cp.Desc.ColorOutputs.size() == 1 &&
                IsBackbuffer(owner->Desc.ColorOutputs.front().Resource) &&
                (owner->Desc.DepthOutput || !cp.Desc.DepthOutput)) {
                cp.FB = owner->FB;
                continue;
            }

            FramebufferDesc fb;
            fb.Width  = cp.Width;
            fb.Height = cp.Height;
            for (const auto& c : cp.Desc.ColorOutputs) {
                FramebufferAttachment att;       // auto-created (sampleable), except the output
                if (IsBackbuffer(c.Resource)) {
                    att.ExistingTexture = m_Output;
                    att.Format          = m_Output->GetFormat();
                } else {
                    att.Format = ResourceFormat(m_Desc, c.Resource, TextureFormat::RGBA8_UNORM);
                }
                fb.ColorAttachments.push_back(att);
            }
            if (cp.Desc.DepthOutput) {
                fb.DepthAttachment.Format = ResourceFormat(m_Desc, cp.Desc.DepthOutput->Resource,
                                                           TextureFormat::D32_FLOAT);
                fb.HasDepthAttachment     = true;
            }
            fb.CompatiblePass = cp.Pass;
            fb.Samples        = cp.Desc.Samples;   // >1 → MSAA render target, auto-resolved
            // New multisample buffers would not hold the picture so far, and resolving them would erase it.
            if (owner && cp.Backbuffer &&
                std::any_of(cp.Desc.ColorOutputs.begin(), cp.Desc.ColorOutputs.end(), [](const AttachmentRef& a) {
                    return IsBackbuffer(a.Resource) && a.Load == LoadOp::Load; }))
                fb.Samples = 1;
            // Without depth, or to load it, it uses the previous pass's, as if it shared the framebuffer.
            // shortcut: not after an MSAA pass (its depth is no texture), needs a depth resolve in the back end.
            if (addsToPrevious && previousDepth && fb.Samples <= 1 &&
                (!cp.Desc.DepthOutput || cp.Desc.DepthOutput->Load == LoadOp::Load)) {
                fb.DepthAttachment.ExistingTexture = previousDepth;
                fb.DepthAttachment.Format          = previousDepth->GetFormat();
                fb.HasDepthAttachment              = true;
            }
            fb.DebugName      = "PassGraphFB_" + cp.Desc.Name;

            cp.FB = m_Device->CreateFramebuffer(fb);
            if (!cp.FB) {
                RENDERER_LOG_ERROR("RenderPassGraph: failed to create framebuffer for pass '{}'", cp.Desc.Name);
                return false;
            }
            if (cp.Backbuffer) owner = &cp;
        }

        if (m_ClearPass && m_Output) {
            FramebufferDesc fb;
            fb.Width  = m_Width;
            fb.Height = m_Height;
            fb.ColorAttachments.push_back({ m_Output, m_Output->GetFormat() });
            fb.CompatiblePass = m_ClearPass;
            fb.DebugName      = "PassGraphFB_ClearBackbuffer";
            m_ClearFB = m_Device->CreateFramebuffer(fb);
        }
        return true;
    }

    // Standalone storage textures for resources a compute pass writes (and later passes
    // sample). Unlike color/depth attachments these aren't owned by any framebuffer.
    void RenderPassGraph::CreateComputeResources() {
        m_ComputeResources.clear();
        if (!m_Device) return;
        for (const auto& cp : m_Order) {
            if (cp.Desc.Type != PassType::Compute) continue;
            for (const auto& in : cp.Desc.Inputs) {
                if (!in.AsStorageImage || IsBackbuffer(in.Resource)) continue;
                if (m_ComputeResources.count(in.Resource)) continue;

                uint32_t w = m_Width, h = m_Height;
                ResolveResourceSize(in.Resource, w, h);
                TextureDesc td;
                td.Type      = TextureType::StorageTexture;
                td.Format    = ResourceFormat(m_Desc, in.Resource, TextureFormat::RGBA16_FLOAT);
                td.Usage     = TextureUsage::Storage | TextureUsage::Sampled;
                td.Width     = w;
                td.Height    = h;
                td.DebugName = "PassGraphCompute_" + in.Resource;
                m_ComputeResources[in.Resource] = m_Device->CreateTexture(td);
            }
        }
    }

    bool RenderPassGraph::SetOutput(const Ref<Texture>& output) {
        if (!output || output == m_Output) return true;
        m_Output = output;

        const bool resized = output->GetWidth() != m_Width || output->GetHeight() != m_Height;
        m_Width  = output->GetWidth();
        m_Height = output->GetHeight();
        if (!m_Device) return true;   // nothing compiled yet

        const bool created = CreateFramebuffers(!resized);
        if (!created)
            RENDERER_LOG_ERROR("RenderPassGraph: framebuffer creation failed for a new output ({}x{})",
                          m_Width, m_Height);
        if (resized)
            CreateComputeResources();
        return created;
    }

    // ------------------------------------------------------------------
    // Callbacks & execution
    // ------------------------------------------------------------------

    void RenderPassGraph::SetExecuteCallback(const std::string& passName, ExecuteFn fn) {
        m_Callbacks[passName] = std::move(fn);
    }

    void RenderPassGraph::SetDefaultCallback(PassType type, ExecuteFn fn) {
        m_DefaultCallbacks[static_cast<int>(type)] = std::move(fn);
    }

    void RenderPassGraph::Execute(const Ref<CommandBuffer>& cmd) {
        if (!cmd) return;

        if (m_ClearFB) {
            Viewport vp;
            vp.Width  = static_cast<float>(m_Width);
            vp.Height = static_cast<float>(m_Height);
            cmd->SetViewport(vp);
            cmd->BeginRenderPass(m_ClearPass, m_ClearFB);
            cmd->EndRenderPass();
        }

        for (const auto& cp : m_Order) {
            if (cp.Desc.Type != PassType::Compute && !cp.FB) continue;   // null would be the window

            PassContext ctx;
            ctx.Pass   = &cp.Desc;
            ctx.Target = cp.FB;
            ctx.Width  = cp.Width;
            ctx.Height = cp.Height;

            ctx.InputTextures.reserve(cp.Inputs.size());
            for (size_t k = 0; k < cp.Inputs.size(); ++k) {
                const std::string& resName = cp.Desc.Inputs[k].Resource;
                Ref<Texture> tex;
                if (auto cit = m_ComputeResources.find(resName); cit != m_ComputeResources.end()) {
                    tex = cit->second;   // standalone storage texture written by a compute pass
                } else {
                    const auto& loc = cp.Inputs[k];
                    const auto& producer = m_Order[loc.PassIndex];
                    tex = producer.FB
                        ? (loc.IsDepth ? producer.FB->GetDepthAttachment()
                                       : producer.FB->GetColorAttachment(loc.ColorIndex))
                        : nullptr;
                }
                ctx.InputTextures.push_back(tex);
            }

            // Resolve the pass's work: name-specific callback first, else the
            // per-type default handler (e.g. a generic fullscreen/compute handler).
            const ExecuteFn* cb = nullptr;
            if (auto cbIt = m_Callbacks.find(cp.Desc.Name); cbIt != m_Callbacks.end() && cbIt->second) {
                cb = &cbIt->second;
            } else if (const ExecuteFn& def = m_DefaultCallbacks[static_cast<int>(cp.Desc.Type)]; def) {
                cb = &def;
            }

            if (cp.Desc.Type == PassType::Compute) {
                // No render-pass scope for compute (barriers added in a later phase).
                if (cb) (*cb)(*cmd, ctx);
                continue;
            }

            Viewport vp;
            vp.Width  = static_cast<float>(cp.Width);
            vp.Height = static_cast<float>(cp.Height);
            cmd->SetViewport(vp);
            cmd->BeginRenderPass(cp.Pass, cp.FB);
            if (cb) (*cb)(*cmd, ctx);
            cmd->EndRenderPass();
        }
    }

    // ------------------------------------------------------------------
    // Accessors
    // ------------------------------------------------------------------

    bool RenderPassGraph::DrawsToOutput(const std::string& passName) const {
        const auto it = m_PassIndexByName.find(passName);
        if (it == m_PassIndexByName.end()) return false;
        const PassDesc& pass = m_Order[it->second].Desc;
        return !pass.ColorOutputs.empty() && IsBackbuffer(pass.ColorOutputs.front().Resource);
    }

    Ref<RenderPass> RenderPassGraph::GetRenderPass(const std::string& passName) const {
        auto it = m_PassIndexByName.find(passName);
        if (it == m_PassIndexByName.end()) return nullptr;
        return m_Order[it->second].Pass;
    }

    Ref<Texture> RenderPassGraph::GetOutput(const std::string& resourceName) const {
        if (auto cit = m_ComputeResources.find(resourceName); cit != m_ComputeResources.end())
            return cit->second;
        auto it = m_ResourceProducers.find(resourceName);
        if (it == m_ResourceProducers.end()) return nullptr;
        const auto& loc = it->second;
        const auto& producer = m_Order[loc.PassIndex];
        if (!producer.FB) return nullptr;
        return loc.IsDepth ? producer.FB->GetDepthAttachment()
                           : producer.FB->GetColorAttachment(loc.ColorIndex);
    }

} // namespace Echelon
