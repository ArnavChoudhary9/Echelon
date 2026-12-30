#pragma once

/**
 * @file ShaderConstants.hpp
 * @brief CPU mirrors of the shader inputs in Base.slang (std140; Frame = 224 B, Object = 144 B).
 */

#include "Echelon/GraphicsAPI/ShaderReflection.hpp"

#include "glm/glm.hpp"

#include <cstdint>
#include <string>

namespace Echelon {

    struct FrameConstantsCPU {
        glm::mat4 View{ 1.0f };
        glm::mat4 Projection{ 1.0f };
        glm::mat4 ViewProjection{ 1.0f };
        glm::vec4 CameraPosition{ 0.0f };
        glm::vec4 TimeParams{ 0.0f };
    };

    struct ObjectConstantsCPU {
        glm::mat4  Model{ 1.0f };
        glm::mat4  NormalMatrix{ 1.0f };
        glm::uvec4 ObjectId{ 0u };   // x = per-object id (renderer-assigned, e.g. entity id); y = blended; zw reserved
    };

    // ---- Lighting scaffold: CPU mirror of Base.slang's g_Lights (std140). ----
    // Keep ECHELON_MAX_LIGHTS in sync with ECH_MAX_LIGHTS in Base.slang.
    constexpr int ECHELON_MAX_LIGHTS = 16;

    struct GpuLightCPU {
        glm::vec4 Position{ 0.0f };     // xyz world pos; w = type
        glm::vec4 Direction{ 0.0f, -1.0f, 0.0f, 10.0f }; // xyz dir; w = range
        glm::vec4 Color{ 1.0f };        // rgb; w = intensity
        glm::vec4 SpotParams{ 0.9f, 0.8f, 0.0f, 0.0f };  // inner/outer cos
    };

    struct LightConstantsCPU {
        glm::vec4   Ambient{ 0.03f, 0.03f, 0.03f, 1.0f };
        glm::ivec4  Count{ 0 };         // x = active light count
        GpuLightCPU Lights[ECHELON_MAX_LIGHTS];
    };

    // Returns true and sets outBinding if the reflection contains a UBO named 'name'.
    inline bool FindUBOBinding(const ShaderReflection& refl, const char* name, uint32_t& outBinding) {
        for (const auto& ub : refl.UniformBuffers) {
            if (ub.Name == name) { outBinding = ub.Binding; return true; }
        }
        return false;
    }

    // Returns true and sets outBinding if the reflection contains a sampler named 'name'.
    inline bool FindSamplerBinding(const ShaderReflection& refl, const char* name, uint32_t& outBinding) {
        for (const auto& s : refl.Samplers) {
            if (s.Name == name) { outBinding = s.Binding; return true; }
        }
        return false;
    }

} // namespace Echelon
