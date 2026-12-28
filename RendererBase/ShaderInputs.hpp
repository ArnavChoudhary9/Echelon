#pragma once

#include "Echelon/Core/Base.hpp"

#include <map>
#include <string>

namespace Echelon {

    class Buffer;
    class Texture;
    class Sampler;

    /**
     * @brief The shader resources a renderer supplies itself, by the name shaders declare them with.
     *        Materials never take these as parameters or textures. A null resource still claims
     *        its name (e.g. a map that could not be built).
     */
    struct ShaderInputs {
        struct Sampled {
            Ref<Texture> Image;
            Ref<Sampler> Filter;
        };

        std::map<std::string, Ref<Buffer>> Buffers;
        std::map<std::string, Sampled>     Textures;
    };

} // namespace Echelon
