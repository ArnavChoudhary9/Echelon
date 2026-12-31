#pragma once

/**
 * @file ScriptFields.hpp
 * @brief The public variables of a script object as ScriptField text, and back.
 */

#include "Core/Base.hpp"
#include "ECS/Components.hpp"
#include "ECS/Entity.hpp"

#include <yaml-cpp/yaml.h>

#include <string>
#include <vector>

class asIScriptObject;

namespace Echelon {
    class Scene;

    /** @brief A vec2/3/4 as a field's text: "[1, 2, 3]". */
    inline std::string VectorText(const float* numbers, int size) {
        std::string text = "[";
        for (int i = 0; i < size; ++i)
            text += (i ? ", " : "") + YAML::Dump(YAML::Node(numbers[i]));
        return text + "]";
    }

    /** @brief The variables of a saved type that are public, in declaration order, with their values. */
    std::vector<ScriptField> PublicFields(asIScriptObject& object, const EntityRegistry& registry);

    /** @brief Set the public variables that @p fields name; one that does not fit is logged and left. */
    void ApplyFields(asIScriptObject& object, const std::vector<ScriptField>& fields, Scene& scene);

} // namespace Echelon
