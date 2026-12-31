#pragma once

/**
 * @file InspectorPanel.hpp
 * @brief Inspector: edits the components of the currently selected entity.
 *
 * Reads EditorContext::Selection (kept in sync by the coordinator from bus
 * EntitySelectedEvents) and edits the selected entity's components in place.
 *
 * ------------------------------------------------------------------------
 * ADDING A NEW COMPONENT TO THE INSPECTOR (two one-liners):
 *
 *   1. In DrawComponents(), add a draw block describing its UI:
 *          DrawComponent<MyComponent>("My Component", entity, [](auto& c) {
 *              ImGui::DragFloat("Value", &c.Value);
 *          });
 *
 *   2. In the "Add Component" popup (DrawAddComponentMenu()), let the user
 *      attach it:
 *          AddComponentEntry<MyComponent>(entity, "My Component");
 *
 * DrawComponent<T> handles the collapsing framed header, the per-component
 * "remove" menu, and the has-component check; the lambda only draws the
 * fields. Pass allowRemove=false for structural components (e.g. Transform).
 * ------------------------------------------------------------------------
 */

#include "Echelon/ImGui/Panel.hpp"
#include "EditorContext.hpp"
#include "MaterialEdits.hpp"
#include "Theme.hpp"

#include "Echelon/Console/Console.hpp"
#include "Echelon/Asset/Material/Material.hpp"
#include "Echelon/Asset/Material/MaterialTemplate.hpp"
#include "Echelon/Asset/Importers/Material/MaterialImporter.hpp"   // SaveMaterial
#include "Echelon/Asset/Script/ScriptAsset.hpp"
#include "Echelon/Scene/SceneAssets.hpp"   // AssetSource
#include "Echelon/Script/ScriptRuntime.hpp"   // ReadScriptDefaults

#include <yaml-cpp/yaml.h>

#include "imgui_internal.h"   // PushMultiItemsWidths for the vec3 control
#include "misc/cpp/imgui_stdlib.h"

#include <entt/entt.hpp>
#include <cstring>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include <unordered_map>
#include <filesystem>
#include <typeinfo>

namespace fs = std::filesystem;

class InspectorPanel : public Panel {
public:
    explicit InspectorPanel(Ref<EditorContext> ctx)
        : Panel("Inspector"), m_Ctx(std::move(ctx)) {
        m_Closable = false;   // essential panel — no close [x]
    }

protected:
    void OnDraw() override {
        Ref<Scene> scene = m_Ctx->ActiveScene;
        auto registry = scene ? scene->GetEntityRegistry().lock() : nullptr;
        const entt::entity sel = m_Ctx->Selection;

        if (!scene || !registry || sel == entt::null || !registry->valid(sel)) {
            ImGui::TextUnformatted("No entity selected");
            return;
        }

        // Wrap the raw handle so the modular helpers can add / remove / query
        // components uniformly (see Entity in ECS/Entity.hpp).
        Entity entity{ sel, CreateWeakRef(scene) };
        DrawComponents(entity);
        AcceptScripts(entity);
    }

public:
    static inline ImFont* m_BoldFont = nullptr;   ///< component names, except in Classic; set by the EditorLayer

private:
    // ==================================================================
    // Component list — the modular part. Each block is self-contained.
    // ==================================================================
    void DrawComponents(Entity entity) {
        DrawTagAndAddButton(entity);

        DrawComponent<TransformComponent>("Transform", entity, [](auto& c) {
            DrawVec3Control("Position", c.Position);
            DrawVec3Control("Rotation", c.Rotation);           // stored as euler degrees
            DrawVec3Control("Scale",    c.Scale, 1.0f);
        }, /*allowRemove=*/false);

        DrawComponent<CameraComponent>("Camera", entity, [](auto& c) {
            Camera& cam = c.Cam;
            ImGui::Checkbox("Primary", &c.Primary);

            const char* projTypes[] = { "Perspective", "Orthographic" };
            const int   current     = static_cast<int>(cam.GetProjectionType());
            if (ImGui::BeginCombo("Projection", projTypes[current])) {
                for (int i = 0; i < 2; ++i) {
                    const bool selected = (current == i);
                    if (ImGui::Selectable(projTypes[i], selected))
                        cam.SetProjectionType(static_cast<ProjectionType>(i));
                    if (selected) ImGui::SetItemDefaultFocus();
                }
                ImGui::EndCombo();
            }

            if (cam.GetProjectionType() == ProjectionType::Perspective) {
                float fov = cam.GetFOV(), nearC = cam.GetNearClip(), farC = cam.GetFarClip();
                bool changed = false;
                changed |= ImGui::DragFloat("FOV",  &fov,   0.1f, 1.0f,   179.0f);
                changed |= ImGui::DragFloat("Near", &nearC, 0.01f, 0.001f, farC);
                changed |= ImGui::DragFloat("Far",  &farC,  1.0f,  nearC,  100000.0f);
                if (changed) cam.SetPerspective(fov, nearC, farC);
            } else {
                float size = cam.GetOrthoSize(), nearC = cam.GetOrthoNearClip(), farC = cam.GetOrthoFarClip();
                bool changed = false;
                changed |= ImGui::DragFloat("Size", &size,  0.1f);
                changed |= ImGui::DragFloat("Near", &nearC, 0.1f);
                changed |= ImGui::DragFloat("Far",  &farC,  0.1f);
                if (changed) cam.SetOrthographic(size, nearC, farC);
                ImGui::Checkbox("Fixed Aspect Ratio", &c.FixedAspect);
            }
        });

        DrawComponent<LightComponent>("Light", entity, [](auto& c) {
            const char* types[]  = { "Directional", "Point", "Spot" };
            const int   current  = static_cast<int>(c.Type);
            if (ImGui::BeginCombo("Type", types[current])) {
                for (int i = 0; i < 3; ++i) {
                    const bool selected = (current == i);
                    if (ImGui::Selectable(types[i], selected))
                        c.Type = static_cast<LightType>(i);
                    if (selected) ImGui::SetItemDefaultFocus();
                }
                ImGui::EndCombo();
            }

            ImGui::Checkbox("Enabled", &c.Enabled);
            ImGui::ColorEdit3("Color", &c.Color.x);
            ImGui::DragFloat("Intensity", &c.Intensity, 0.1f, 0.0f, 1000.0f);

            if (c.Type != LightType::Directional)
                ImGui::DragFloat("Range", &c.Range, 0.1f, 0.0f, 10000.0f);

            if (c.Type == LightType::Spot) {
                ImGui::DragFloat("Inner Angle", &c.InnerAngle, 0.5f, 0.0f, c.OuterAngle);
                ImGui::DragFloat("Outer Angle", &c.OuterAngle, 0.5f, c.InnerAngle, 89.0f);
            }

            ImGui::Checkbox("Casts Shadows", &c.CastsShadows);
            if (c.CastsShadows)
                ImGui::DragFloat("Shadow Bias", &c.ShadowBias, 0.0001f, 0.0f, 0.1f, "%.4f");
        });

        DrawComponent<MeshComponent>("Mesh", entity, [this](auto& c) {
            if (DrawSourceField(c.MeshSource, "DND_MESH", m_MeshOptions)) {
                c.MeshHandle   = UUID::Null();
                c.ResolveEpoch = UINT64_MAX;
                c.RuntimeMesh  = nullptr;   // a mesh is only looked up when there is none
                c.Invalidate();
            }
            ImGui::TextDisabled(c.IsValid() ? "resolved" : "unresolved");
        });

        // Read-only during Play: the running objects have their values, and know their slot by its place.
        DrawComponent<ScriptComponent>("Scripts", entity, [this, &entity](auto& c) {
            DrawScripts(*entity.GetScene().lock(), c);
        }, /*allowRemove=*/!m_Ctx->IsPlaying);

        DrawComponent<MaterialComponent>("Material", entity, [this](auto& c) {
            if (DrawSourceField(c.MaterialSource, "DND_MATERIAL", m_MaterialOptions)) {
                c.MaterialHandle = UUID::Null();
                c.ResolveEpoch   = UINT64_MAX;
                c.RuntimeMaterial = nullptr;   // or the old one stays shown when the new source is empty
                c.Invalidate();
            }
            if (c.ForeignRenderer.empty())
                ImGui::TextDisabled(c.RuntimeMaterial ? "resolved" : "unresolved (default pipeline)");
            else
                ImGui::TextDisabled("made for renderer '%s' (not used by this one)", c.ForeignRenderer.c_str());

            Echelon::Ref<Echelon::Material> mat = c.RuntimeMaterial;
            if (!mat) return;
            Echelon::Ref<Echelon::MaterialTemplate> tmpl = mat->GetTemplate();

            // The built-in default exists only in memory, so an edit could never be saved.
            const bool builtIn = mat->Handle == Echelon::AssetManager::Get().GetHandle("DefaultMaterial");
            if (builtIn) ImGui::TextDisabled("Built-in, read-only. Use + New for your own.");

            // Whatever changed it below, notice it on every way out of this block.
            const bool playing = m_Ctx->IsPlaying;
            const auto beforePlay = playing ? MaterialEdits::Copy(mat) : nullptr;
            const uint64_t version = mat->Version;
            ImGui::BeginDisabled(builtIn);
            const std::shared_ptr<void> done(nullptr, [&](void*) {
                ImGui::EndDisabled();
                if (mat->Version != version)
                    m_Ctx->Materials.Edited(mat, c.MaterialHandle, c.MaterialSource, beforePlay);
            });

            // Template (BRDF) name — read-only; change the template by editing the .ehmaterial.
            ImGui::Spacing();
            ImGui::TextDisabled("Template");
            ImGui::SameLine();
            ImGui::TextUnformatted(mat->TemplateSource.empty() ? "(none)" : mat->TemplateSource.c_str());

            // Per-instance blend flag (opaque vs transparent pipeline variant).
            bool transparent = mat->Transparent;
            if (ImGui::Checkbox("Transparent", &transparent)) {
                mat->Transparent = transparent;
                mat->Invalidate();
            }

            if (!tmpl) {
                ImGui::TextDisabled("(template unresolved — parameters unavailable)");
                return;
            }

            const ImGuiTableFlags kTF = ImGuiTableFlags_SizingFixedFit |
                (g_Theme.Classic ? ImGuiTableFlags_BordersInnerV : ImGuiTableFlags_None);
            const float kLabelW = g_Theme.ParamWidth;

            // Reflection/schema-driven: iterate the TEMPLATE's parameter schema, editing the
            // shared instance's values directly (affects every object using this material).
            if (!tmpl->Params.empty()) {
                ImGui::Spacing();
                ImGui::SeparatorText("Parameters");
                if (ImGui::BeginTable("##mparams", 2, kTF)) {
                    ImGui::TableSetupColumn("##L", ImGuiTableColumnFlags_WidthFixed, kLabelW);
                    ImGui::TableSetupColumn("##V", ImGuiTableColumnFlags_WidthStretch);
                    for (const auto& pd : tmpl->Params)
                        DrawMaterialParamRow(pd, *mat);
                    ImGui::EndTable();
                }
            }
            if (!tmpl->Textures.empty()) {
                ImGui::Spacing();
                ImGui::SeparatorText("Textures");
                if (ImGui::BeginTable("##mtex", 2, kTF)) {
                    ImGui::TableSetupColumn("##L", ImGuiTableColumnFlags_WidthFixed, kLabelW);
                    ImGui::TableSetupColumn("##V", ImGuiTableColumnFlags_WidthStretch);
                    for (const auto& ts : tmpl->Textures)
                        DrawTextureRow(ts.Slot, *mat);
                    ImGui::EndTable();
                }
            }

            // Persist edits back to the shared .ehmaterial asset (file-backed instances only).
            const std::string& src = c.MaterialSource;
            const bool fileBacked = src.size() > 11 &&
                                    src.compare(src.size() - 11, 11, ".ehmaterial") == 0;
            if (fileBacked) {
                ImGui::Spacing();
                ImGui::BeginDisabled(playing);   // Stop takes Play's changes back
                if (ImGui::Button("Save Material")) {
                    const bool wasUnsaved = mat->Unsaved;
                    std::string error;
                    if (!MaterialEdits::Save(m_Ctx->Materials.Edited(mat, c.MaterialHandle, src), error)) {
                        mat->Unsaved = wasUnsaved;
                        Console::Print(LogLevel::Error, error);
                        PublishEvent(ShowConsoleEvent{});
                    }
                }
                ImGui::EndDisabled();
            }
        });
    }

    // ==================================================================
    // Scripts
    // ==================================================================
    // A .as dragged from the Content Browser onto any part of the panel.
    void AcceptScripts(Entity entity) {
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

    void DrawScripts(Scene& scene, ScriptComponent& component) {
        const bool playing = m_Ctx->IsPlaying;
        if (playing) ImGui::TextDisabled("Read-only during Play: these are the values it started with.");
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
            RefreshAssetCache();
            ImGui::OpenPopup("##addscript");
        }
        if (ImGui::BeginPopup("##addscript")) {
            if (m_ScriptOptions.empty()) ImGui::TextDisabled("(no scripts: Content Browser > + New > Script)");
            for (const std::string& option : m_ScriptOptions)
                if (ImGui::Selectable(option.c_str()))
                    if (auto slot = NewSlot(option)) component.Scripts.push_back(std::move(*slot));
            ImGui::EndPopup();
        }
        ImGui::EndDisabled();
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
            RefreshAssetCache();
            ImGui::OpenPopup("##pick");
        }
        std::string picked;
        if (!m_Ctx->IsPlaying && ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* p = ImGui::AcceptDragDropPayload(mesh ? "DND_MESH" : "DND_MATERIAL"))
                picked = static_cast<const char*>(p->Data);
            ImGui::EndDragDropTarget();
        }
        if (ImGui::BeginPopup("##pick")) {
            for (const std::string& option : mesh ? m_MeshOptions : m_MaterialOptions)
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

    // ==================================================================
    // Header: entity name + "Add Component" popup
    // ==================================================================
    void DrawTagAndAddButton(Entity entity) {
        const float addBtnW = ImGui::CalcTextSize("Add Component").x
                            + ImGui::GetStyle().FramePadding.x * 2.0f + 4.0f;

        if (entity.HasComponent<TagComponent>()) {
            auto& tag = entity.GetComponent<TagComponent>().Tag;
            ImGui::SetNextItemWidth(
                ImGui::GetContentRegionAvail().x - addBtnW - ImGui::GetStyle().ItemSpacing.x);
            ImGui::InputText("##Tag", &tag);
            ImGui::SameLine();
        }

        if (ImGui::Button("Add Component", ImVec2(addBtnW, 0.0f)))
            ImGui::OpenPopup("AddComponent");

        if (ImGui::BeginPopup("AddComponent")) {
            AddComponentEntry<CameraComponent>(entity,   "Camera");
            AddComponentEntry<LightComponent>(entity,    "Light");
            AddComponentEntry<MeshComponent>(entity,     "Mesh");
            AddComponentEntry<MaterialComponent>(entity, "Material");
            if (!m_Ctx->IsPlaying) AddComponentEntry<ScriptComponent>(entity, "Script");
            ImGui::EndPopup();
        }
    }

    // ==================================================================
    // Reusable UI building blocks
    // ==================================================================

    /**
     * @brief Labelled X/Y/Z drag control with colored per-axis reset buttons.
     *        Clicking an axis letter resets that component to @p resetValue.
     */
    static void DrawVec3Control(const std::string& label, glm::vec3& values,
                                float resetValue = 0.0f) {
        ImGui::PushID(label.c_str());

        const float left = ImGui::GetCursorPosX();
        if (g_Theme.Classic) {
            ImGui::Columns(2);
            ImGui::SetColumnWidth(0, g_Theme.LabelWidth);
        }
        AlignLabel();
        ImGui::TextUnformatted(label.c_str());
        if (g_Theme.Classic) ImGui::NextColumn();
        else ImGui::SameLine(left + g_Theme.LabelWidth + ImGui::GetStyle().CellPadding.x * 2.0f);   // as in the tables

        const float  lineHeight = ImGui::GetFontSize() + ImGui::GetStyle().FramePadding.y * 2.0f;
        const ImVec2 buttonSize(g_Theme.Classic ? lineHeight + 3.0f : ImGui::GetFontSize(), lineHeight);
        const float  gap = g_Theme.AxisGap;   // after each button; twice that after each field

        ImGui::PushMultiItemsWidths(3, g_Theme.Classic ? ImGui::CalcItemWidth()
            : std::max(ImGui::GetContentRegionAvail().x - (buttonSize.x + gap) * 3.0f - gap * 4.0f
                       + ImGui::GetStyle().ItemInnerSpacing.x * 2.0f, 3.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, g_Theme.Classic ? 0.0f : ImGui::GetStyle().ItemSpacing.y));

        AxisButton("X", g_Theme.Axis[0], buttonSize, values.x, resetValue);
        ImGui::SameLine(0.0f, gap);
        ImGui::DragFloat("##X", &values.x, 0.1f, 0.0f, 0.0f, "%.2f");
        ImGui::PopItemWidth();
        ImGui::SameLine(0.0f, gap * 2.0f);

        AxisButton("Y", g_Theme.Axis[1], buttonSize, values.y, resetValue);
        ImGui::SameLine(0.0f, gap);
        ImGui::DragFloat("##Y", &values.y, 0.1f, 0.0f, 0.0f, "%.2f");
        ImGui::PopItemWidth();
        ImGui::SameLine(0.0f, gap * 2.0f);

        AxisButton("Z", g_Theme.Axis[2], buttonSize, values.z, resetValue);
        ImGui::SameLine(0.0f, gap);
        ImGui::DragFloat("##Z", &values.z, 0.1f, 0.0f, 0.0f, "%.2f");
        ImGui::PopItemWidth();

        ImGui::PopStyleVar();
        if (g_Theme.Classic) ImGui::Columns(1);
        ImGui::PopID();
    }

    /**
     * @brief Framed collapsing section for one component, with a "remove" menu.
     *        Draws nothing when the entity lacks the component.
     */
    template<typename T, typename UIFunction>
    static void DrawComponent(const std::string& name, Entity entity,
                              UIFunction uiFunction, bool allowRemove = true) {
        if (!entity.HasComponent<T>()) return;

        constexpr ImGuiTreeNodeFlags treeNodeFlags =
            ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_Framed |
            ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_AllowOverlap |
            ImGuiTreeNodeFlags_FramePadding;

        auto& component = entity.GetComponent<T>();

        ImGui::PushID(name.c_str());   // scope the "..." button + settings popup per component

        const ImVec2 avail = ImGui::GetContentRegionAvail();
        const ImVec2 framePadding = g_Theme.Classic ? ImVec2(4.0f, 4.0f) : ImGui::GetStyle().FramePadding;
        const float  lineHeight   = ImGui::GetFontSize() + framePadding.y * 2.0f;
        void* const  id           = reinterpret_cast<void*>(typeid(T).hash_code());
        bool open;
        if (g_Theme.Classic) {
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, framePadding);
            ImGui::Separator();
            open = ImGui::TreeNodeEx(id, treeNodeFlags, "%s", name.c_str());
            ImGui::PopStyleVar();
        } else {
            open = DrawSectionHeader(id, name);
        }

        bool removeComponent = false;
        if (allowRemove) {
            ImGui::SameLine(g_Theme.Classic ? avail.x - lineHeight * 0.5f
                                            : avail.x + ImGui::GetStyle().WindowPadding.x - lineHeight);
            ImGui::PushStyleColor(ImGuiCol_Button, g_Theme.Classic ? ImGui::GetStyle().Colors[ImGuiCol_Button] : ImVec4(0, 0, 0, 0));
            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
            if (ImGui::Button("...", ImVec2(lineHeight, lineHeight)))
                ImGui::OpenPopup("ComponentSettings");
            ImGui::PopStyleVar();
            ImGui::PopStyleColor();
            if (ImGui::BeginPopup("ComponentSettings")) {
                if (ImGui::MenuItem("Remove Component"))
                    removeComponent = true;
                ImGui::EndPopup();
            }
        }

        if (open) {
            uiFunction(component);
            ImGui::TreePop();
        }

        ImGui::PopID();

        if (removeComponent)
            entity.RemoveComponent<T>();
    }

    /** @brief The header of a component in all themes but Classic: as wide as the fields under it. */
    static bool DrawSectionHeader(const void* id, const std::string& name) {
        if (g_Theme.SectionLines) ImGui::Separator();
        else                      ImGui::Spacing();

        const ImVec2 min = ImGui::GetCursorScreenPos();
        const ImVec2 max(min.x + ImGui::GetContentRegionAvail().x, min.y + ImGui::GetFrameHeight());
        const bool hovered = ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(min, max);
        ImGui::GetWindowDrawList()->AddRectFilled(min, max, ImGui::GetColorU32(!hovered ? g_Theme.Section
            : ImGui::IsMouseDown(ImGuiMouseButton_Left) ? g_Theme.SectionActive : g_Theme.SectionHovered),
            ImGui::GetStyle().FrameRounding);

        ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0, 0, 0, 0));   // drawn above
        ImGui::PushStyleColor(ImGuiCol_HeaderActive,  ImVec4(0, 0, 0, 0));
        ImGui::PushFont(m_BoldFont, 0.0f);
        const bool open = ImGui::TreeNodeEx(id, ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanAvailWidth |
                                                ImGuiTreeNodeFlags_AllowOverlap | ImGuiTreeNodeFlags_FramePadding,
                                            "%s", name.c_str());
        ImGui::PopFont();
        ImGui::PopStyleColor(2);
        return open;
    }

    /** @brief Menu item that attaches component T when the entity doesn't have it. */
    template<typename T>
    static void AddComponentEntry(Entity entity, const char* label) {
        if (entity.HasComponent<T>()) return;
        if (ImGui::MenuItem(label)) {
            entity.AddComponent<T>();
            ImGui::CloseCurrentPopup();
        }
    }

    /** @brief Source path field: label | input+DnD | dropdown picker. */
    bool DrawSourceField(std::string& source, const char* dndType,
                         std::vector<std::string>& options) {
        bool changed    = false;
        bool openPicker = false;
        ImGui::PushID(dndType);

        if (ImGui::BeginTable("##sf", 2, ImGuiTableFlags_SizingFixedFit)) {
            ImGui::TableSetupColumn("##L", ImGuiTableColumnFlags_WidthFixed, g_Theme.LabelWidth);
            ImGui::TableSetupColumn("##V", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            AlignLabel();
            ImGui::TextUnformatted("Source");
            ImGui::TableSetColumnIndex(1);

            const float btnW = ImGui::GetFrameHeight();
            ImGui::SetNextItemWidth(
                ImGui::GetContentRegionAvail().x - btnW - ImGui::GetStyle().ItemSpacing.x);

            if (ImGui::InputText("##src", &source))
                changed = true;
            if (ImGui::BeginDragDropTarget()) {
                if (const ImGuiPayload* p = ImGui::AcceptDragDropPayload(dndType)) {
                    source = static_cast<const char*>(p->Data); changed = true;
                }
                ImGui::EndDragDropTarget();
            }
            ImGui::SameLine();
            // Store the click result — do NOT call OpenPopup here.
            // BeginTable pushes its own ID scope, so a popup opened inside it
            // gets a different full ID than one opened outside → popup never shows.
            openPicker = ImGui::ArrowButton("##pick", ImGuiDir_Down);
            ImGui::EndTable();
        }

        // Both OpenPopup and BeginPopup must share the same ID scope (PushID(dndType)).
        if (openPicker) {
            RefreshAssetCache();
            ImGui::OpenPopup("##opts");
        }
        if (ImGui::BeginPopup("##opts")) {
            if (options.empty()) {
                ImGui::TextDisabled("(no assets found)");
            } else {
                for (const auto& opt : options) {
                    const bool sel = (source == opt);
                    if (ImGui::Selectable(opt.c_str(), sel)) {
                        source = opt; changed = true; ImGui::CloseCurrentPopup();
                    }
                    if (sel) ImGui::SetItemDefaultFocus();
                }
            }
            ImGui::EndPopup();
        }

        ImGui::PopID();
        return changed;
    }

    void RefreshAssetCache() {
        m_MeshOptions     = { "Sphere", "Cube", "Plane" };
        m_MaterialOptions.clear();
        m_ScriptOptions.clear();

        auto project = Application::Get().GetProject();
        if (!project) return;

        const fs::path root      = project->GetRootDirectory();
        const fs::path assetsDir = root / "Assets";
        const fs::path base      = fs::is_directory(assetsDir) ? assetsDir : root;
        try {
            for (const auto& e : fs::recursive_directory_iterator(
                     root, fs::directory_options::skip_permission_denied)) {
                if (!e.is_regular_file()) continue;
                const std::string ext = e.path().extension().string();
                try {
                    const fs::path rel = fs::relative(e.path(), base);
                    if (rel.begin() != rel.end() && rel.begin()->string() == "..") continue;
                    const std::string relStr = rel.string();
                    if (ext == ".obj")
                        m_MeshOptions.push_back(relStr);
                    else if (ext == ".ehmaterial")
                        m_MaterialOptions.push_back(relStr);
                    else if (ext == ".as")
                        m_ScriptOptions.push_back(relStr);
                } catch (...) {}
            }
        } catch (...) {}
    }

    /**
     * @brief One row inside an active BeginTable("##mparams", 2) block.
     *        Driven by the template's parameter schema (type + UI hint). Edits the
     *        shared Material instance's value directly (yellow = the instance overrides
     *        the template default). Color params (Hint == Color) use a swatch; others a
     *        type-appropriate drag editor. Inline reset [x] clears the instance value so
     *        it falls back to the template default. Bumps Material::Version on change so
     *        the renderer re-packs for every object using this material.
     */
    static void DrawMaterialParamRow(const Echelon::MaterialTemplate::ParamDesc& pd,
                                     Echelon::Material& mat) {
        using Echelon::MaterialParam;
        using Echelon::MaterialParamType;
        using Echelon::ParamUi;

        const std::string& name = pd.Name;
        auto it                 = mat.Params.find(name);
        const bool hasValue     = (it != mat.Params.end());
        MaterialParam current   = hasValue ? it->second : pd.Default;
        bool changed            = false;

        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::PushID(name.c_str());

        AlignLabel();
        ImGui::PushStyleColor(ImGuiCol_Text, hasValue ? g_Theme.ParamSet : g_Theme.ParamDefault);
        ImGui::TextUnformatted(name.c_str());
        ImGui::PopStyleColor();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", name.c_str());

        ImGui::TableSetColumnIndex(1);

        const float fh     = ImGui::GetFrameHeight();
        const float resetW = hasValue ? (fh + ImGui::GetStyle().ItemSpacing.x) : 0.0f;

        // The shader ignores Emissive's alpha, and its default 0 would draw the swatch as empty.
        const bool noAlpha = name == "Emissive";
        const bool colorField = (pd.Hint == ParamUi::Color) &&
                                (pd.Type == MaterialParamType::Float3 ||
                                 pd.Type == MaterialParamType::Float4);
        if (!colorField)
            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - resetW);

        switch (pd.Type) {
            case MaterialParamType::Float: {
                float v = current.Data[0];
                if (ImGui::DragFloat("##v", &v, 0.01f))
                    { mat.Params[name] = MaterialParam::Make(v); changed = true; }
                break;
            }
            case MaterialParamType::Float2: {
                glm::vec2 v(current.Data[0], current.Data[1]);
                if (ImGui::DragFloat2("##v", &v.x, 0.01f))
                    { mat.Params[name] = MaterialParam::Make(v); changed = true; }
                break;
            }
            case MaterialParamType::Float3: {
                glm::vec3 v(current.Data[0], current.Data[1], current.Data[2]);
                bool edit = colorField
                    ? ImGui::ColorEdit3("##v", &v.x, ImGuiColorEditFlags_NoInputs)
                    : ImGui::DragFloat3("##v", &v.x, 0.01f);
                if (edit) { mat.Params[name] = MaterialParam::Make(v); changed = true; }
                break;
            }
            case MaterialParamType::Float4: {
                glm::vec4 v(current.Data[0], current.Data[1], current.Data[2], current.Data[3]);
                bool edit = colorField
                    ? (noAlpha ? ImGui::ColorEdit3("##v", &v.x, ImGuiColorEditFlags_NoInputs)
                               : ImGui::ColorEdit4("##v", &v.x, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_AlphaPreview))
                    : ImGui::DragFloat4("##v", &v.x, 0.01f);
                if (edit) { mat.Params[name] = MaterialParam::Make(v); changed = true; }
                break;
            }
            case MaterialParamType::Int: {
                // Int params keep their bits in Data; a file may still say Float for one.
                int v = static_cast<int>(current.Data[0]);
                if (current.Type == MaterialParamType::Int) std::memcpy(&v, current.Data, sizeof(v));
                if (ImGui::DragInt("##v", &v))
                    { mat.Params[name] = MaterialParam::MakeInt(v); changed = true; }
                break;
            }
            default: ImGui::TextDisabled("(mat4)"); break;
        }

        if (hasValue) {
            ImGui::SameLine();
            ImGui::PushStyleColor(ImGuiCol_Button,        g_Theme.Reset);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, g_Theme.ResetHovered);
            ImGui::PushStyleColor(ImGuiCol_ButtonActive,  g_Theme.ResetActive);
            ImGui::PushStyleColor(ImGuiCol_Text,          g_Theme.ResetText);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
            if (ImGui::Button("x", ImVec2(fh, fh))) {
                mat.Params.erase(name); changed = true;
            }
            ImGui::PopStyleVar();
            ImGui::PopStyleColor(4);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Reset to template default");
        }

        if (changed && name == "Emissive") mat.AutoEmissive = false;   // now the user's colour
        if (changed) mat.Invalidate();
        ImGui::PopID();
    }

    /** @brief One row inside an active BeginTable("##mtex", 2) block.
     *         Shows a template texture slot and the instance's editable path field.
     *         Accepts DND_IMAGE drag-drop payloads. Editing writes the shared Material
     *         instance's Textures[slot] and bumps Version so the renderer re-resolves.
     */
    static void DrawTextureRow(const std::string& slotName, Echelon::Material& mat) {
        ImGui::TableNextRow();
        ImGui::PushID(slotName.c_str());

        ImGui::TableSetColumnIndex(0);
        AlignLabel();
        ImGui::PushStyleColor(ImGuiCol_Text, g_Theme.ParamDefault);
        ImGui::TextUnformatted(slotName.c_str());
        ImGui::PopStyleColor();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", slotName.c_str());

        ImGui::TableSetColumnIndex(1);
        auto it = mat.Textures.find(slotName);
        std::string path = (it != mat.Textures.end()) ? it->second : std::string();
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
        bool changed = ImGui::InputText("##t", &path);
        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* p = ImGui::AcceptDragDropPayload("DND_IMAGE"))
                { path = static_cast<const char*>(p->Data); changed = true; }
            ImGui::EndDragDropTarget();
        }
        if (changed) {
            mat.Textures[slotName] = path;
            mat.Invalidate();
            if (slotName == "u_Emissive") ApplyEmissiveMap(mat);
        }

        ImGui::PopID();
    }

    // On the line of the field beside it; the original labels sit higher.
    static void AlignLabel() {
        if (!g_Theme.Classic) ImGui::AlignTextToFramePadding();
    }

    /** @brief One colored, resettable axis button used by DrawVec3Control. */
    static void AxisButton(const char* label, const ImVec4& color,
                           const ImVec2& size, float& value, float resetValue) {
        const ImVec4 hovered(color.x + 0.1f, color.y + 0.1f, color.z + 0.1f, 1.0f);
        ImGui::PushStyleColor(ImGuiCol_Button,        color);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, hovered);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive,  color);
        ImGui::PushStyleColor(ImGuiCol_Text,          g_Theme.AxisText);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(g_Theme.Classic ? ImGui::GetStyle().FramePadding.x : 0.0f,
                                                               ImGui::GetStyle().FramePadding.y));
        if (ImGui::Button(label, size))
            value = resetValue;
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(4);
    }

    Ref<EditorContext>       m_Ctx;
    std::vector<std::string> m_MeshOptions;
    std::vector<std::string> m_MaterialOptions;
    std::vector<std::string> m_ScriptOptions;

    struct CachedScript {
        std::string    Name, Code;
        ScriptDefaults Defaults;
    };
    std::unordered_map<UUID, CachedScript> m_Scripts;   // one ReadScriptDefaults per version of the code
};
