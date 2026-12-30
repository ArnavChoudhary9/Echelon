#include "ComputeRenderer.hpp"

#include "Echelon/Asset/AssetManager.hpp"
#include "Echelon/Asset/Mesh/Mesh.hpp"
#include "Echelon/ECS/Components.hpp"
#include "Echelon/ECS/Entity.hpp"
#include "Echelon/GraphicsAPI/Texture.hpp"
#include "Echelon/Renderer/RendererService.hpp"
#include "Echelon/Scene/Scene.hpp"

#include "glm/gtc/matrix_transform.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace Echelon {

    namespace {
        // Both mirror Trace.slang: only 16-byte aligned types, so no padding surprises.
        struct FrameData {
            glm::mat4  InverseViewProjection;
            glm::vec4  ToSun{ 0.0f, 1.0f, 0.0f, 0.0f };
            glm::vec4  SunColor{ 0.0f };      // rgb scaled by intensity
            glm::vec4  Background{ 0.0f };
            glm::uvec4 Size{ 0 };             // width, height, object count
        };

        struct ObjectData {
            glm::mat4  WorldToUnit;           // into the space where the stand-in spans -1..1
            glm::uvec4 Info{ 0 };             // round, colour seed
        };

        Ref<Buffer> MakeBuffer(Device& device, BufferUsage usage, uint64_t size) {
            BufferDesc desc;
            desc.Size      = size;
            desc.Usage     = usage;
            desc.Memory    = MemoryUsage::CPUToGPU;
            desc.DebugName = "Compute_Buffer";
            return device.CreateBuffer(desc);
        }
    }

    bool ComputeRenderer::Init(const Ref<Device>& device) {
        m_Device = device;
        m_Shader = ComputeShader::Load(device, Renderer::Get().GetFile("Shaders/Trace.slang"));
        if (!m_Shader) return false;   // the reason is logged
        m_Frame = MakeBuffer(*device, BufferUsage::UniformBuffer, sizeof(FrameData));
        return m_Frame != nullptr;
    }

    void ComputeRenderer::Shutdown() {
        m_Shader = nullptr;            // also releases the output texture
        m_Frame = m_Objects = m_Ids = nullptr;
        m_Proxies.clear();
        m_Entities.clear();
        m_Width = m_Height = 0;
        m_Device = nullptr;
    }

    const ComputeRenderer::Proxy& ComputeRenderer::ProxyOf(const Ref<Mesh>& mesh) {
        Proxy& proxy = m_Proxies[mesh.get()];
        if (proxy.Source) return proxy;
        proxy.Source = mesh;

        const auto& vertices = mesh->GetVertices();
        if (vertices.empty()) return proxy;
        glm::vec3 low(std::numeric_limits<float>::max()), high(std::numeric_limits<float>::lowest());
        for (const auto& v : vertices) {
            low  = glm::min(low, v.Position);
            high = glm::max(high, v.Position);
        }
        proxy.Center   = (low + high) * 0.5f;
        proxy.HalfSize = glm::max((high - low) * 0.5f, glm::vec3(0.001f));   // a plane has no height
        proxy.Round    = std::all_of(vertices.begin(), vertices.end(), [&](const MeshVertex& v) {
            return std::abs(glm::length((v.Position - proxy.Center) / proxy.HalfSize) - 1.0f) < 0.05f;
        });
        return proxy;
    }

    void ComputeRenderer::Render(const Ref<Scene>& scene, const RenderView& view, const Ref<Texture>& output) {
        const uint64_t epoch = AssetManager::Get().GetEpoch();
        if (epoch != m_Epoch) {
            m_Proxies.clear();
            m_Epoch = epoch;
        }

        FrameData frame;
        frame.InverseViewProjection = glm::inverse(view.Projection * view.View);
        frame.Background            = view.ClearColor;

        std::vector<ObjectData> objects;
        m_Entities.clear();

        if (auto registry = scene->GetEntityRegistry().lock()) {
            for (auto entity : registry->view<MeshComponent, TransformComponent>()) {
                const auto& mesh = registry->get<MeshComponent>(entity).RuntimeMesh;
                if (!mesh) continue;
                const Proxy& proxy = ProxyOf(mesh);
                const glm::mat4 unitToWorld = scene->GetWorldTransform(Entity(entity, scene))
                                            * glm::translate(glm::mat4(1.0f), proxy.Center)
                                            * glm::scale(glm::mat4(1.0f), proxy.HalfSize);
                const float det = glm::determinant(unitToWorld);
                if (!std::isfinite(det) || det == 0.0f) continue;   // zero scale: nothing to see

                objects.push_back({ glm::inverse(unitToWorld),
                                    { proxy.Round ? 1u : 0u, static_cast<uint32_t>(entity), 0u, 0u } });
                m_Entities.push_back(entity);
            }

            for (auto entity : registry->view<LightComponent, TransformComponent>()) {
                const auto& light = registry->get<LightComponent>(entity);
                if (!light.Enabled || light.Type != LightType::Directional) continue;

                // Same convention as Ray: euler degrees, facing -Z, turned by the parent.
                const glm::vec3 euler = glm::radians(registry->get<TransformComponent>(entity).Rotation);
                glm::vec3 direction(-std::sin(euler.y) * std::cos(euler.x),
                                     std::sin(euler.x),
                                    -std::cos(euler.y) * std::cos(euler.x));
                if (const auto* rel = registry->try_get<RelationshipComponent>(entity); rel && rel->Parent)
                    if (Entity parent = scene->FindEntityByUUID(*rel->Parent)) {
                        const glm::vec3 turned = glm::mat3(scene->GetWorldTransform(parent)) * direction;
                        if (glm::dot(turned, turned) > 0.0f)   // zero-scale parent: keep the local facing, not NaN
                            direction = turned;
                    }

                frame.ToSun    = glm::vec4(-glm::normalize(direction), 0.0f);
                frame.SunColor = glm::vec4(light.Color * light.Intensity, 0.0f);
                break;
            }
        }

        const uint32_t width = output->GetWidth(), height = output->GetHeight();
        frame.Size = { width, height, static_cast<uint32_t>(objects.size()), 0u };

        // Never empty: the shader's buffers must all be bound, even with nothing to draw.
        const uint64_t objectBytes = std::max<size_t>(objects.size(), 1) * sizeof(ObjectData);
        if (!m_Objects || m_Objects->GetSize() < objectBytes)
            m_Objects = MakeBuffer(*m_Device, BufferUsage::StorageBuffer, objectBytes);
        const uint64_t idBytes = uint64_t(width) * height * sizeof(uint32_t);
        if (!m_Ids || m_Ids->GetSize() != idBytes)
            m_Ids = MakeBuffer(*m_Device, BufferUsage::StorageBuffer, idBytes);
        m_Width = m_Height = 0;
        if (!m_Objects || !m_Ids) return;

        m_Frame->SetData(&frame, sizeof(frame));
        if (!objects.empty())
            m_Objects->SetData(objects.data(), objects.size() * sizeof(ObjectData));

        m_Shader->SetBuffer("g_Frame", m_Frame);
        m_Shader->SetBuffer("g_Objects", m_Objects);
        m_Shader->SetBuffer("g_Ids", m_Ids);
        m_Shader->SetStorageTexture("g_Output", output);
        if (m_Shader->Dispatch((width + 7) / 8, (height + 7) / 8)) {
            m_Width  = width;
            m_Height = height;
        }
    }

    std::optional<entt::entity> ComputeRenderer::Pick(uint32_t x, uint32_t y) {
        uint32_t id = 0;
        if (x >= m_Width || y >= m_Height
            || !m_Ids->GetData(&id, sizeof(id), (uint64_t(y) * m_Width + x) * sizeof(id)))
            return std::nullopt;
        if (id == 0 || id > m_Entities.size()) return entt::entity{ entt::null };
        return m_Entities[id - 1];
    }

} // namespace Echelon

ECHELON_EXPORT_RENDERER(Echelon::ComputeRenderer)
