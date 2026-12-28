/**
 * @file ComputeRenderer.hpp
 * @brief A ray caster in one compute shader, built on the engine alone.
 *
 * Every mesh is drawn as a stand-in filling its bounds: an ellipsoid if its vertices lie on
 * one, else a box. Colours come from the entity, the light from the scene's first directional
 * light. Materials are ignored.
 */
#pragma once

#include "Echelon/Compute/ComputeShader.hpp"
#include "Echelon/Renderer/RendererAPI.hpp"

#include "glm/glm.hpp"

#include <unordered_map>
#include <vector>

namespace Echelon {

    class Mesh;

    class ComputeRenderer : public RendererAPI {
    public:
        bool Init(const Ref<Device>& device) override;
        void Shutdown() override;
        void Render(const Ref<Scene>& scene, const RenderView& view, const Ref<Texture>& output) override;
        RendererInfo GetInfo() const override { return { "Compute", "1.0.0", "Echelon" }; }
        std::optional<entt::entity> Pick(uint32_t x, uint32_t y) override;

    private:
        // What stands in for a mesh, in the mesh's own space.
        struct Proxy {
            Ref<Mesh> Source;   // held so the map's key stays this mesh's address
            glm::vec3 Center{ 0.0f };
            glm::vec3 HalfSize{ 0.0f };
            bool      Round = false;
        };

        const Proxy& ProxyOf(const Ref<Mesh>& mesh);

        Ref<Device>        m_Device;
        Ref<ComputeShader> m_Shader;
        Ref<Buffer>        m_Frame;
        Ref<Buffer>        m_Objects;
        Ref<Buffer>        m_Ids;       // per pixel: object index + 1, 0 is the background

        std::unordered_map<const Mesh*, Proxy> m_Proxies;
        uint64_t m_Epoch = 0;           // a reload changes meshes in place

        // The last picture, for Pick().
        std::vector<entt::entity> m_Entities;
        uint32_t m_Width = 0, m_Height = 0;
    };

} // namespace Echelon
