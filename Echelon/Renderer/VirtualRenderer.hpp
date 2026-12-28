#pragma once

/**
 * @file VirtualRenderer.hpp
 * @brief Built-in stand-in for a renderer plugin that could not be used (see Renderer::Init).
 */

#include "Echelon/GraphicsAPI/Texture.hpp"
#include "Echelon/Renderer/RendererAPI.hpp"

#include "glm/gtc/packing.hpp"

#include <vector>

namespace Echelon {

    /** @brief Draws nothing: the picture is the view's clear colour. */
    class VirtualRenderer : public RendererAPI {
    public:
        bool Init(const Ref<Device>&) override { return true; }
        void Shutdown() override { m_Filled = nullptr; }
        RendererInfo GetInfo() const override { return { "Virtual renderer", "1.0.0", "Echelon" }; }

        void Render(const Ref<Scene>&, const RenderView& view, const Ref<Texture>& output) override {
            const uint32_t color = glm::packUnorm4x8(view.ClearColor);
            if (output == m_Filled && color == m_Color)
                return;   // an upload per frame would be wasted

            const std::vector<uint32_t> pixels(static_cast<size_t>(output->GetWidth()) * output->GetHeight(), color);
            output->SetData(pixels.data(), pixels.size() * sizeof(uint32_t));
            m_Filled = output;
            m_Color  = color;
        }

    private:
        Ref<Texture> m_Filled;        ///< the output that already holds m_Color
        uint32_t     m_Color = 0;
    };

} // namespace Echelon
