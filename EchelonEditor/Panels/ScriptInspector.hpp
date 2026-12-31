#pragma once

/**
 * @file ScriptInspector.hpp
 * @brief The Inspector's Scripts section: slots, their public values, and dropped `.as` files.
 */

#include "AssetOptions.hpp"
#include "EditorContext.hpp"
#include "Theme.hpp"

#include "Echelon/Asset/Material/Material.hpp"
#include "Echelon/Asset/Mesh/Mesh.hpp"
#include "Echelon/Asset/Script/ScriptAsset.hpp"
#include "Echelon/Console/Console.hpp"
#include "Echelon/Scene/SceneAssets.hpp"      // AssetSource
#include "Echelon/Script/ScriptRuntime.hpp"   // ReadScriptDefaults

#include <yaml-cpp/yaml.h>

#include "imgui_internal.h"   // BeginDragDropTargetCustom
#include "misc/cpp/imgui_stdlib.h"

#include <algorithm>
#include <optional>
#include <string>
#include <unordered_map>

class ScriptInspector {
public:
    ScriptInspector(Ref<EditorContext> ctx, AssetOptions& options) : m_Ctx(std::move(ctx)), m_Options(options) {}

    // A .as dragged from the Content Browser onto any part of the panel.
    void AcceptDrop(Entity entity) {
        if (m_Ctx->IsPlaying) return;
        const ImRect panel = ImGui::GetCurrentWindow()->InnerRect;
        if (!ImGui::BeginDragDropTargetCustom(panel, ImGui::GetID("##scriptdrop"))) return;
        if (const ImGuiPayload* p = ImGui::AcceptDragDropPayload("DND_SCRIPT"))
            if (auto slot = NewSlot(static_cast<const char*>(p->Data))) {
                if (!entity.HasComponent<ScriptComponent>()) entity.AddComponent<ScriptComponent>();
                entity.GetComponent<ScriptComponent>().Scripts.push_back(std::move(*slot));
            }
        ImGui::EndDragDropTarget();
    }

    void Draw(Scene& scene, ScriptComponent& component) {
        const bool playing = m_Ctx->IsPlaying;
        if (playing) ImGui::TextDisabled("Read-only during Play: not the live values.");
        ImGui::BeginDisabled(playing);

        std::optional<size_t> removed;
        for (size_t i = 0; i < component.Scripts.size(); ++i) {
            ScriptSlot& slot = component.Scripts[i];
            ImGui::PushID(static_cast<int>(i));
            const auto [handle, script] = FindScript(slot);
            const std::string source = script ? AssetSource(handle) : slot.Source;

            ImGui::Spacing();
            AlignLabel();
            ImGui::TextUnformatted(fs::path(source).filename().string().c_str());
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", source.c_str());
            ImGui::SameLine(ImGui::GetContentRegionMax().x - ImGui::CalcTextSize("Remove").x
                            - ImGui::GetStyle().FramePadding.x * 2.0f);
            if (ImGui::Button("Remove")) removed = i;

            const ScriptDefaults* defaults = script ? &DefaultsOf(handle, *script) : nullptr;
            const std::string problem = !defaults ? "Script not found: " + slot.Source : defaults->Error;
            if (!problem.empty()) {
                ImGui::PushStyleColor(ImGuiCol_Text, g_Theme.Problem);
                ImGui::TextWrapped("%s", problem.c_str());
                ImGui::PopStyleColor();
            }
            if (ImGui::BeginTable("##fields", 2, ImGuiTableFlags_SizingFixedFit)) {
                ImGui::TableSetupColumn("##L", ImGuiTableColumnFlags_WidthFixed, g_Theme.ParamWidth);
                ImGui::TableSetupColumn("##V", ImGuiTableColumnFlags_WidthStretch);
                if (problem.empty())
                    for (const ScriptField& field : defaults->Fields)
                        DrawField(scene, slot, field);
                else   // the values it can't check are kept, and shown
                    for (const ScriptField& field : slot.Fields) {
                        ImGui::TableNextRow();
                        ImGui::TableSetColumnIndex(0);
                        ImGui::TextDisabled("%s", field.Name.c_str());
                        ImGui::TableSetColumnIndex(1);
                        ImGui::TextDisabled("%s", field.Value.c_str());
                    }
                ImGui::EndTable();
            }
            ImGui::PopID();
        }
        if (removed) component.Scripts.erase(component.Scripts.begin() + *removed);

        ImGui::Spacing();
        if (ImGui::Button("Add Script")) {
            m_Options.Refresh();
            ImGui::OpenPopup("##addscript");
        }
        if (ImGui::BeginPopup("##addscript")) {
            if (m_Options.Scripts.empty()) ImGui::TextDisabled("(no scripts: Content Browser > + New > Script)");
            for (const std::string& option : m_Options.Scripts)
                if (ImGui::Selectable(option.c_str()))
                    if (auto slot = NewSlot(option)) component.Scripts.push_back(std::move(*slot));
            ImGui::EndPopup();
        }
        ImGui::EndDisabled();
    }

private:
    static std::optional<ScriptSlot> NewSlot(const std::string& source) {
        const UUID handle = AssetManager::Get().GetHandle(source);   // logs why not
        if (!handle.IsNull() && AssetManager::Get().GetAssetAs<ScriptAsset>(handle))
            return ScriptSlot{ handle, source, {} };
        PublishEvent(ShowConsoleEvent{});
        return std::nullopt;
    }

    // Quiet for a missing one, unlike ResolveScript: this runs every frame.
    static std::pair<UUID, Ref<ScriptAsset>> FindScript(const ScriptSlot& slot) {
        auto& assets = AssetManager::Get();
        UUID handle = slot.Script;
        auto script = assets.GetAssetAs<ScriptAsset>(handle);
        if (!script) {
            handle = assets.GetHandle(slot.Source, false);
            script = assets.GetAssetAs<ScriptAsset>(handle);
        }
        return { handle, script };
    }

    // Constructing runs script code, so only when the code is new.
    const ScriptDefaults& DefaultsOf(const UUID& handle, const ScriptAsset& script) {
        std::string name = AssetSource(handle);
        CachedScript& cached = m_Scripts[handle];
        if (cached.Name != name || cached.Code != script.Code) {
            cached = { name, script.Code, ReadScriptDefaults(name, script.Code) };
            if (!cached.Defaults.Error.empty()) Console::Print(LogLevel::Error, "[Script] " + cached.Defaults.Error);
        }
        return cached.Defaults;
    }

    /** @brief One row: the saved value, or the script's default. Only a changed one is saved. */
    void DrawField(Scene& scene, ScriptSlot& slot, const ScriptField& field) {
        const auto saved = std::find_if(slot.Fields.begin(), slot.Fields.end(),
                                        [&](const ScriptField& f) { return f.Name == field.Name; });
        const bool hasValue = saved != slot.Fields.end();
        const bool fits = hasValue && (saved->Type.empty() || saved->Type == field.Type);
        std::string value = fits ? saved->Value : field.Value;

        ImGui::TableNextRow();
        ImGui::PushID(field.Name.c_str());
        ImGui::TableSetColumnIndex(0);
        AlignLabel();
        ImGui::PushStyleColor(ImGuiCol_Text, fits ? g_Theme.ParamSet : g_Theme.ParamDefault);
        ImGui::TextUnformatted(field.Name.c_str());
        ImGui::PopStyleColor();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s %s", field.Type.c_str(), field.Name.c_str());

        ImGui::TableSetColumnIndex(1);
        const float fh = ImGui::GetFrameHeight();
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - (hasValue ? fh + ImGui::GetStyle().ItemSpacing.x : 0.0f));
        const bool changed = DrawValue(scene, field.Type, value);
        bool reset = false;
        if (hasValue) {
            ImGui::SameLine();
            reset = ImGui::Button("x", ImVec2(fh, fh));
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Reset to the script's default");
        }
        ImGui::PopID();

        if (reset) slot.Fields.erase(saved);
        else if (changed && hasValue) *saved = { field.Name, field.Type, value };
        else if (changed) slot.Fields.push_back({ field.Name, field.Type, value });
    }

    // The value as the scene file has it (see ScriptRuntime's Apply); true when edited.
    bool DrawValue(Scene& scene, const std::string& type, std::string& value) {
        if (type == "string") return ImGui::InputText("##v", &value);
        if (type == "Entity") return DrawEntityValue(scene, value);
        if (type == "Mesh" || type == "Material") return DrawAssetValue(type == "Mesh", value);

        YAML::Node node;
        try { node = YAML::Load(value); } catch (const YAML::Exception&) {}
        const auto scalar = [&](auto v, ImGuiDataType dataType, float speed) {
            try { v = node.as<decltype(v)>(); } catch (const YAML::Exception&) {}
            if (!ImGui::DragScalar("##v", dataType, &v, speed)) return false;
            value = YAML::Dump(YAML::Node(v));
            return true;
        };
        if (type == "int")    return scalar(int32_t{}, ImGuiDataType_S32, 0.2f);
        if (type == "uint")   return scalar(uint32_t{}, ImGuiDataType_U32, 0.2f);
        if (type == "float")  return scalar(float{}, ImGuiDataType_Float, 0.05f);
        if (type == "double") return scalar(double{}, ImGuiDataType_Double, 0.05f);
        if (type == "bool") {
            bool v = false;
            try { v = node.as<bool>(); } catch (const YAML::Exception&) {}
            if (!ImGui::Checkbox("##v", &v)) return false;
            value = v ? "true" : "false";
            return true;
        }

        const int size = type == "vec2" ? 2 : type == "vec3" ? 3 : 4;
        float v[4] = {};
        try {
            const auto numbers = node.as<std::vector<float>>();
            if (numbers.size() == static_cast<size_t>(size)) std::copy(numbers.begin(), numbers.end(), v);
        } catch (const YAML::Exception&) {}
        if (!ImGui::DragScalarN("##v", ImGuiDataType_Float, v, size, 0.05f)) return false;
        value = "[";
        for (int i = 0; i < size; ++i) value += (i ? ", " : "") + YAML::Dump(YAML::Node(v[i]));
        value += "]";
        return true;
    }

    // An entity of this scene, dragged from the Hierarchy. The reset button clears it.
    bool DrawEntityValue(Scene& scene, std::string& value) {
        std::string label = "None (drag from Hierarchy)";
        if (!value.empty()) {
            Entity target = scene.FindEntityByUUID(UUID(value));
            label = target ? target.GetComponent<TagComponent>().Tag : "Missing entity";
        }
        ImGui::Button((label + "###v").c_str(), ImVec2(ImGui::CalcItemWidth(), 0.0f));
        bool changed = false;
        if (!m_Ctx->IsPlaying && ImGui::BeginDragDropTarget()) {   // BeginDisabled doesn't stop a drop
            if (const ImGuiPayload* p = ImGui::AcceptDragDropPayload(kEntityPayload)) {
                const auto dropped = *static_cast<const entt::entity*>(p->Data);
                const auto registry = scene.GetEntityRegistry().lock();
                if (registry->valid(dropped)) {
                    value = registry->get<IDComponent>(dropped).ID.ToString();
                    changed = true;
                }
            }
            ImGui::EndDragDropTarget();
        }
        return changed;
    }

    // A mesh or material, dragged from the Content Browser or picked; saved as its handle.
    bool DrawAssetValue(bool mesh, std::string& value) {
        auto& assets = AssetManager::Get();
        std::string label = "None";
        if (!value.empty()) {
            UUID handle(value);
            if (handle.IsNull()) label = value;   // a hand-written path
            else {
                label = AssetSource(handle);
                for (const char* builtIn : { "Sphere", "Cube", "Plane", "DefaultMaterial" })
                    if (label.empty() && assets.GetHandle(builtIn, false) == handle) label = builtIn;
                if (label.empty()) label = "Missing asset";
            }
        }
        const float width = ImGui::CalcItemWidth();
        if (ImGui::Button((label + "###v").c_str(), ImVec2(width, 0.0f))) {
            m_Options.Refresh();
            ImGui::OpenPopup("##pick");
        }
        std::string picked;
        if (!m_Ctx->IsPlaying && ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* p = ImGui::AcceptDragDropPayload(mesh ? "DND_MESH" : "DND_MATERIAL"))
                picked = static_cast<const char*>(p->Data);
            ImGui::EndDragDropTarget();
        }
        if (ImGui::BeginPopup("##pick")) {
            for (const std::string& option : mesh ? m_Options.Meshes : m_Options.Materials)
                if (ImGui::Selectable(option.c_str())) picked = option;
            ImGui::EndPopup();
        }
        if (picked.empty()) return false;
        const UUID handle = assets.GetHandle(picked);
        const bool loads = mesh ? assets.GetAssetAs<Mesh>(handle) != nullptr
                                : assets.GetAssetAs<Echelon::Material>(handle) != nullptr;
        if (!loads) {
            Console::Print(LogLevel::Error, "Not assigned: '" + picked + "' could not be loaded.");
            PublishEvent(ShowConsoleEvent{});
            return false;
        }
        value = handle.ToString();
        return true;
    }

    Ref<EditorContext> m_Ctx;
    AssetOptions&      m_Options;

    struct CachedScript {
        std::string    Name, Code;
        ScriptDefaults Defaults;
    };
    std::unordered_map<UUID, CachedScript> m_Scripts;   // one ReadScriptDefaults per version of the code
};
