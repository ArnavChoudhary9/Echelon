#include "Script/ScriptFields.hpp"

#include "Asset/AssetManager.hpp"
#include "Asset/Material/Material.hpp"
#include "Asset/Mesh/Mesh.hpp"
#include "Scene/Scene.hpp"
#include "Script/ScriptEngine.hpp"
#include "Script/ScriptLog.hpp"

#include <angelscript.h>

#include <algorithm>
#include <string_view>

namespace Echelon {

    namespace {
        /** @brief Empty text is no asset. Else a handle, or a source; false if it is not a T of this project. */
        template<typename T>
        bool ApplyAsset(const std::string& text, UUID& handle) {
            if (text.empty()) {
                handle = UUID::Null();
                return true;
            }
            auto& assets = AssetManager::Get();
            UUID found(text);
            if (found.IsNull()) found = assets.GetHandle(text, false);
            // Loads it here, not inside a callback's time limit.
            if (!assets.GetAssetAs<T>(found)) return false;
            handle = found;
            return true;
        }

        /** @brief Set the public variable @p property from @p field; false if its type or text does not fit. */
        bool Apply(const ScriptField& field, std::string_view type, void* property, Scene& scene) {
            if (!field.Type.empty() && field.Type != type) return false;
            if (type == "string") {
                *static_cast<std::string*>(property) = field.Value;
                return true;
            }
            if (type == "Mesh") return ApplyAsset<Mesh>(field.Value, static_cast<ScriptMesh*>(property)->Handle);
            if (type == "Material")
                return ApplyAsset<Material>(field.Value, static_cast<ScriptMaterial*>(property)->Handle);
            try {
                if (type == "Entity") {
                    const Entity target = scene.FindEntityByUUID(UUID(field.Value));
                    *static_cast<ScriptEntity*>(property) = target ? ToScriptEntity(target) : ScriptEntity{};
                    return true;   // a missing target reads as invalid
                }
                const YAML::Node value = YAML::Load(field.Value);
                const auto vector = [&](size_t size) {
                    const auto numbers = value.as<std::vector<float>>();
                    if (numbers.size() != size) return false;
                    std::copy(numbers.begin(), numbers.end(), static_cast<float*>(property));
                    return true;
                };
                if      (type == "bool")   *static_cast<bool*>(property)     = value.as<bool>();
                else if (type == "int")    *static_cast<int32_t*>(property)  = value.as<int32_t>();
                else if (type == "uint")   *static_cast<uint32_t*>(property) = value.as<uint32_t>();
                else if (type == "float")  *static_cast<float*>(property)    = value.as<float>();
                else if (type == "double") *static_cast<double*>(property)   = value.as<double>();
                else if (type == "vec2")   return vector(2);
                else if (type == "vec3")   return vector(3);
                else if (type == "vec4")   return vector(4);
                else return false;
                return true;
            } catch (const YAML::Exception&) {
                return false;
            }
        }

        /** @brief The text Apply reads back; false for a type that is not saved. */
        bool ToText(std::string_view type, const void* property, const EntityRegistry& registry, std::string& text) {
            const auto scalar = [](auto value) { return YAML::Dump(YAML::Node(value)); };
            const auto vector = [&](int size) {
                text = VectorText(static_cast<const float*>(property), size);
                return true;
            };
            if (type == "vec2") return vector(2);
            if (type == "vec3") return vector(3);
            if (type == "vec4") return vector(4);
            if      (type == "string") text = *static_cast<const std::string*>(property);
            else if (type == "bool")   text = scalar(*static_cast<const bool*>(property));
            else if (type == "int")    text = scalar(*static_cast<const int32_t*>(property));
            else if (type == "uint")   text = scalar(*static_cast<const uint32_t*>(property));
            else if (type == "float")  text = scalar(*static_cast<const float*>(property));
            else if (type == "double") text = scalar(*static_cast<const double*>(property));
            else if (type == "Mesh" || type == "Material") {
                const UUID& handle = type == "Mesh" ? static_cast<const ScriptMesh*>(property)->Handle
                                                    : static_cast<const ScriptMaterial*>(property)->Handle;
                text = handle.IsNull() ? std::string() : handle.ToString();
            }
            else if (type == "Entity") {
                const ScriptEntity& target = *static_cast<const ScriptEntity*>(property);
                const bool alive = !target.Owner.expired() && registry.valid(target.Handle);
                text = alive ? registry.get<IDComponent>(target.Handle).ID.ToString() : std::string();
            }
            else return false;
            return true;
        }

        /** @brief @p visit(name, declared type, address) for every public variable of @p object. */
        template<typename Visit>
        void ForEachPublic(asIScriptObject& object, const Visit& visit) {
            asITypeInfo* type = object.GetObjectType();
            for (asUINT i = 0; i < type->GetPropertyCount(); ++i) {
                const char* name = nullptr;
                int typeId = 0;
                bool isPrivate = false, isProtected = false;
                type->GetProperty(i, &name, &typeId, &isPrivate, &isProtected);
                if (!isPrivate && !isProtected)
                    visit(name, std::string(type->GetEngine()->GetTypeDeclaration(typeId)), object.GetAddressOfProperty(i));
            }
        }
    }

    std::vector<ScriptField> PublicFields(asIScriptObject& object, const EntityRegistry& registry) {
        std::vector<ScriptField> fields;
        ForEachPublic(object, [&](const char* name, const std::string& type, void* property) {
            std::string value;
            if (ToText(type, property, registry, value))
                fields.push_back({ name, type, value });
        });
        return fields;
    }

    void ApplyFields(asIScriptObject& object, const std::vector<ScriptField>& fields, Scene& scene) {
        for (const ScriptField& field : fields)
            ForEachPublic(object, [&](const char* name, const std::string& type, void* property) {
                if (field.Name == name && !Apply(field, type, property, scene))
                    ECHELON_LOG_WARN("[Script] {}: the saved value '{}' does not fit '{}'; the default is used",
                                     object.GetObjectType()->GetModule()->GetName(), field.Value, field.Name);
            });
    }

} // namespace Echelon
