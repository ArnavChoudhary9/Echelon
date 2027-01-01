#pragma once

/**
 * @file InputPanel.hpp
 * @brief Editor for the project's input actions (Assets/Input.ehinput).
 *
 * Shows the file as it is on disk and writes every finished change at once. A binding is chosen by
 * pressing it, or from a list. While the panel waits for a press, EditorContext::BindingInput keeps
 * the editor's shortcuts, the camera and ImGui's keyboard navigation off.
 */

#include "Echelon/ImGui/Panel.hpp"
#include "Echelon/Asset/Importers/ImportResult.hpp"   // FileStamp
#include "EditorContext.hpp"
#include "InputEdits.hpp"
#include "InspectorPanel.hpp"   // its bold font
#include "Theme.hpp"

#include "misc/cpp/imgui_stdlib.h"

#include <optional>
#include <string>
#include <vector>

class InputPanel : public Panel {
public:
    explicit InputPanel(Ref<EditorContext> ctx)
        : Panel("Input", false), m_Ctx(std::move(ctx)) {}

    void OnAttach() override {
        m_ShowSub = OnMessage<ShowInputEvent>([this](const ShowInputEvent&) {
            m_Open = true;
            m_FocusRequested = true;
        });
    }

    void OnDetach() override { m_ShowSub.Reset(); }

    // This panel is above the EditorLayer, so a handled press reaches neither its shortcuts nor the game.
    void OnEvent(Event& event) override {
        if (!m_Waiting && !m_Held) return;
        if (event.GetEventType() == EventType::KeyPressed) {
            const auto& key = static_cast<const KeyPressedEvent&>(event);
            if (key.GetRepeatCount() == 0)
                Pressed({ InputSource::Key, static_cast<uint16_t>(key.GetKeyCode()) });
            event.Handled = true;
        } else if (event.GetEventType() == EventType::MouseButtonPressed) {
            event.Handled = true;   // bound in DrawBindPopup, which knows what the click was on
        }
    }

    void OnImGUIRender() override {
        bool drawn = false;
        if (m_Open) {
            if (m_Ctx->ContentBrowserDockId)
                ImGui::SetNextWindowDockID(m_Ctx->ContentBrowserDockId, ImGuiCond_FirstUseEver);
            if (m_FocusRequested) {
                ImGui::SetNextWindowFocus();
                m_FocusRequested = false;
            }
            if (ImGui::Begin(m_Name.c_str(), &m_Open)) {
                drawn = true;
                OnDraw();
            }
            ImGui::End();
        }
        if (!drawn) {
            m_Waiting = false;
            m_Stamp.reset();   // read again: a half-typed name must not wait here for the next save
        }
        // Until the bound key is up: ImGui would act on it, and a held Alt or W would move the camera.
        if (m_Held && !(m_Held->Type == InputSource::Key ? Input::IsKeyPressed(m_Held->Code)
                                                        : Input::IsMouseButtonPressed(m_Held->Code)))
            m_Held.reset();
        m_Ctx->BindingInput = m_Waiting || m_Held.has_value();
    }

protected:
    void OnDraw() override {
        Refresh();
        if (!m_SaveError.empty()) Problem(m_SaveError);
        if (!m_Problem.empty()) {
            Problem(m_Problem);
            ImGui::TextWrapped("The file can't be read, so it is left as it is. Correct it in a text editor.");
            DrawBindPopup();   // closes one that was open when the file broke
            return;
        }

        if (ImGui::Button("+ Action")) AddAction();
        ImGui::SameLine();
        ImGui::TextDisabled("Assets/%s", kInputFile);
        if (m_Actions.empty())
            ImGui::TextWrapped(m_Missing ? "This project has no input file yet. Adding an action creates it."
                                         : "No actions.");

        bool changed = false;
        std::optional<size_t> remove;
        for (size_t i = 0; i < m_Actions.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            if (DrawAction(i, changed)) remove = i;
            ImGui::PopID();
        }
        if (remove) {
            m_Actions.erase(m_Actions.begin() + *remove);
            m_Waiting = false;
            changed = true;
        }
        if (changed) Save();
        DrawBindPopup();
    }

private:
    static fs::path File() {
        const auto project = Project::GetActive();
        return project ? project->GetAssetsDirectory() / kInputFile : fs::path{};
    }

    static void Problem(const std::string& text) {
        ImGui::PushStyleColor(ImGuiCol_Text, g_Theme.Problem);
        ImGui::TextWrapped("%s", text.c_str());
        ImGui::PopStyleColor();
    }

    // Read the file again when it is not what the panel last read or wrote.
    void Refresh() {
        const FileStamp stamp = FileStamp::Of(File());
        if (m_Stamp == stamp) return;
        m_Stamp = stamp;
        ++m_Generation;
        m_Actions.clear();
        m_Problem.clear();
        m_Waiting = false;   // its indices are the old list's
        std::error_code ec;
        m_Missing = !fs::exists(fs::symlink_status(File(), ec));
        if (!m_Missing && !ReadInputFile(File(), m_Actions, m_Problem)) m_Actions.clear();
    }

    // Write the list. After a failure the file is read again, so the panel never shows what is not saved.
    void Save() {
        std::string error;
        for (size_t i = 0; i < m_Actions.size() && error.empty(); ++i) {
            if (m_Actions[i].Name.empty()) error = "an action needs a name.";
            for (size_t j = 0; j < i; ++j)
                if (m_Actions[j].Name == m_Actions[i].Name)
                    error = "there is already an action named '" + m_Actions[i].Name + "'.";
        }
        if (error.empty() && m_Stamp != FileStamp::Of(File()))
            error = "the file was changed outside the editor.";
        if (error.empty()) WriteInputFile(File(), m_Actions, error);
        if (!error.empty()) {
            m_SaveError = "Not saved: " + error;
            m_Stamp.reset();
            return;
        }
        m_SaveError.clear();
        m_Stamp   = FileStamp::Of(File());
        m_Missing = false;
        // For a running game: a build without the file watcher would not notice.
        auto& assets = AssetManager::Get();
        if (const UUID handle = assets.GetHandle(kInputFile, false); !handle.IsNull()) assets.ReloadAsset(handle);
    }

    void AddAction() {
        InputAction action;
        action.Name = "NewAction";
        for (int n = 2; std::any_of(m_Actions.begin(), m_Actions.end(),
                                    [&](const InputAction& other) { return other.Name == action.Name; }); ++n)
            action.Name = "NewAction" + std::to_string(n);
        m_Actions.push_back(std::move(action));
        Save();
    }

    // ---- One action ----------------------------------------------------
    /** @brief True when the action is to be deleted. */
    bool DrawAction(size_t index, bool& changed) {
        static constexpr const char* kTypes[] = { "Button", "1D axis", "2D axis" };
        InputAction& action = m_Actions[index];

        ImGui::PushStyleColor(ImGuiCol_Header,        g_Theme.Section);
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered, g_Theme.SectionHovered);
        ImGui::PushStyleColor(ImGuiCol_HeaderActive,  g_Theme.SectionActive);
        ImGui::PushFont(InspectorPanel::m_BoldFont, 0.0f);
        const std::string title = action.Name + "  (" + kTypes[static_cast<int>(action.Type)] + ")###action";
        const bool open = ImGui::CollapsingHeader(title.c_str(), ImGuiTreeNodeFlags_DefaultOpen);
        ImGui::PopFont();
        ImGui::PopStyleColor(3);
        if (!open) return false;
        // Rows are known by position: after a re-read a field being edited must not write into its successor.
        ImGui::PushID(m_Generation);

        const float em = ImGui::GetFontSize();
        ImGui::SetNextItemWidth(em * 12.0f);
        ImGui::InputText("##name", &action.Name);
        changed |= ImGui::IsItemDeactivatedAfterEdit();

        ImGui::SameLine();
        ImGui::SetNextItemWidth(em * 7.0f);
        if (ImGui::BeginCombo("##type", kTypes[static_cast<int>(action.Type)])) {
            for (int t = 0; t < 3; ++t) {
                const auto type = static_cast<ActionType>(t);
                std::string blockers;   // bindings the other type can't have: theirs to delete, not ours
                for (const InputBinding& binding : action.Bindings)
                    if (!CanBind(type, binding.Input))
                        blockers += (blockers.empty() ? "" : ", ") + InputName(binding.Input);
                if (ImGui::Selectable(kTypes[t], type == action.Type,
                                      blockers.empty() ? 0 : ImGuiSelectableFlags_Disabled) && type != action.Type) {
                    action.Type = type;
                    for (InputBinding& binding : action.Bindings) Bind(binding, action, binding.Input, binding.As);
                    m_Waiting = false;
                    changed = true;
                }
                if (!blockers.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                    ImGui::SetTooltip("Delete first: %s", blockers.c_str());
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        const bool removeAction = ImGui::Button("Delete Action");

        const bool button = action.Type == ActionType::Button;
        std::optional<size_t> remove;
        // Two IDs: ImGui carries a column's place over by its name, and both kinds have a "Direction".
        if (!action.Bindings.empty() && ImGui::BeginTable(button ? "##button" : "##axis", 6, ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("Input", 0, 2.0f);
            ImGui::TableSetupColumn(button ? "Trigger" : "Direction", 0, 1.2f);
            ImGui::TableSetupColumn(button ? "Seconds" : "Dead zone", 0, 1.0f);
            ImGui::TableSetupColumn(button ? "Direction" : "Sensitivity", 0, 1.2f);
            ImGui::TableSetupColumn("Invert", ImGuiTableColumnFlags_WidthFixed);
            ImGui::TableSetupColumn("##remove", ImGuiTableColumnFlags_WidthFixed);
            ImGui::TableHeadersRow();
            for (size_t b = 0; b < action.Bindings.size(); ++b) {
                ImGui::PushID(static_cast<int>(b));
                ImGui::TableNextRow();
                if (DrawBinding(index, b, changed)) remove = b;
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
        if (remove) {
            action.Bindings.erase(action.Bindings.begin() + *remove);
            m_Waiting = false;
            changed = true;
        }
        if (ImGui::Button("+ Binding")) Wait(index, std::nullopt);
        ImGui::Spacing();
        ImGui::PopID();
        return removeAction;
    }

    /** @brief One table row; true when the binding is to be deleted. */
    bool DrawBinding(size_t index, size_t b, bool& changed) {
        static constexpr const char* kTriggers[]   = { "Press", "Hold", "Double tap" };
        static constexpr const char* kDirections[] = { "", "Positive", "Negative", "Up", "Down", "Left", "Right" };
        InputAction&  action  = m_Actions[index];
        InputBinding& binding = action.Bindings[b];
        const bool button = action.Type == ActionType::Button;
        const bool analog = binding.Input.Type == InputSource::PadAxis || binding.Input.Type == InputSource::PadStick;

        const auto direction = [&] {
            const auto ways = Directions(action.Type, binding.Input);
            if (ways.empty()) return;
            const InputDirection shown = binding.As == InputDirection::None ? ways.front() : binding.As;
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (!ImGui::BeginCombo("##as", kDirections[static_cast<int>(shown)])) return;
            for (const InputDirection way : ways)
                if (ImGui::Selectable(kDirections[static_cast<int>(way)], way == shown) && way != shown) {
                    binding.As = way;
                    changed = true;
                }
            ImGui::EndCombo();
        };
        // The limits are the file's; the format keeps small values (a mouse's 0.002).
        const auto number = [&](const char* id, float& value, float low, float high, float speed) {
            ImGui::SetNextItemWidth(-FLT_MIN);
            ImGui::DragFloat(id, &value, speed, low, high, "%.4g", ImGuiSliderFlags_AlwaysClamp);
            changed |= ImGui::IsItemDeactivatedAfterEdit();
        };

        ImGui::TableNextColumn();
        if (ImGui::Button(InputName(binding.Input).c_str(), ImVec2(-FLT_MIN, 0.0f))) Wait(index, b);

        ImGui::TableNextColumn();
        if (button) {
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::BeginCombo("##trigger", kTriggers[static_cast<int>(binding.Trigger)])) {
                for (int t = 0; t < 3; ++t) {
                    const auto trigger = static_cast<InputTrigger>(t);
                    if (ImGui::Selectable(kTriggers[t], trigger == binding.Trigger) && trigger != binding.Trigger) {
                        binding.Trigger = trigger;
                        binding.Time    = 0.0f;   // the default of the new one
                        changed = true;
                    }
                }
                ImGui::EndCombo();
            }
        } else {
            direction();
        }

        ImGui::TableNextColumn();
        if (button && binding.Trigger != InputTrigger::Press) {
            float time = binding.Time > 0.0f ? binding.Time : InputBinding::DefaultTime(binding.Trigger);
            number("##time", time, 0.01f, 60.0f, 0.01f);
            if (ImGui::IsItemEdited()) binding.Time = time;
        } else if (!button && analog) {
            number("##deadzone", binding.DeadZone, 0.0f, 0.99f, 0.005f);
        }

        ImGui::TableNextColumn();
        if (button) direction();
        else number("##sensitivity", binding.Sensitivity, -1e6f, 1e6f,
                    std::max(std::abs(binding.Sensitivity) * 0.01f, 0.00001f));

        ImGui::TableNextColumn();
        if (!button || !Directions(action.Type, binding.Input).empty())
            changed |= ImGui::Checkbox("##invert", &binding.Invert);

        ImGui::TableNextColumn();
        return ImGui::Button("x", ImVec2(ImGui::GetFrameHeight(), 0.0f));
    }

    // ---- Binding -------------------------------------------------------
    void Wait(size_t action, std::optional<size_t> binding) {
        m_Action  = action;
        m_Binding = binding;   // none: a new one
        m_Waiting = m_Request = true;
        m_Captured.reset();
        m_Devices = InputState{};   // what a controller holds now is not a press
    }

    void Pressed(const InputSource& source) {
        if (!m_Waiting || m_Captured || InputName(source).empty()) return;
        m_Held = source;
        m_Captured = CapturedInput{ source };
    }

    // Opened here, outside the rows: a popup belongs to the ID stack it is opened in.
    void DrawBindPopup() {
        static constexpr const char* kTitle = "Bind Input";
        if (m_Request) ImGui::OpenPopup(kTitle);
        m_Request = false;
        ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        if (!ImGui::BeginPopupModal(kTitle, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            m_Waiting = false;   // another prompt took its place
            return;
        }
        if (!m_Waiting || m_Action >= m_Actions.size()) {
            ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
            return;
        }
        const ActionType type = m_Actions[m_Action].Type;

        ImGui::TextUnformatted(type == ActionType::Button
            ? "Press a key or a controller button, or push a stick or trigger."
            : "Press a key or a controller button, or push a stick.");
        ImGui::TextUnformatted("For a mouse button, click outside this box. Esc cancels.");

        // A press outside the box is the mouse button itself; inside, it works the list.
        if (!ImGui::IsWindowAppearing() && !ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows |
                                                                   ImGuiHoveredFlags_AllowWhenBlockedByActiveItem))
            for (int button = 0; button < ImGuiMouseButton_COUNT; ++button)
                if (ImGui::IsMouseClicked(button)) Pressed({ InputSource::MouseButton, static_cast<uint16_t>(button) });

        m_Devices.Update();
        if (const auto pad = CapturePad(m_Devices, m_Axes, type); pad && !m_Captured) m_Captured = pad;

        const float em = ImGui::GetFontSize();
        if (ImGui::BeginChild("##list", ImVec2(em * 24.0f, em * 14.0f), ImGuiChildFlags_Borders)) {
            const char* group = nullptr;
            for (const NamedInput& input : NamedInputs()) {
                if (!CanBind(type, input.Source)) continue;
                const char* of = input.Source.Type == InputSource::Key ? "Keyboard"
                               : input.Source.IsGamepad() ? "Controller" : "Mouse";
                if (of != group) ImGui::SeparatorText(group = of);
                if (ImGui::Selectable(input.Name.c_str())) m_Captured = CapturedInput{ input.Source };
            }
        }
        ImGui::EndChild();
        const bool cancel = ImGui::Button("Cancel", ImVec2(g_Theme.DialogButton, 0.0f));

        const bool escape = m_Captured && m_Captured->Source == InputSource{ InputSource::Key, Key::Escape } && m_Held;
        if (cancel || m_Captured) {
            m_Waiting = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();

        // Escape from the list binds it; pressed, it cancels.
        if (cancel || !m_Captured || escape) return;
        InputAction& action = m_Actions[m_Action];
        InputBinding binding = m_Binding ? action.Bindings[*m_Binding] : InputBinding{};
        Bind(binding, action, m_Captured->Source, m_Captured->Pushed);
        if (m_Binding)
            action.Bindings[*m_Binding] = binding;
        else
            action.Bindings.push_back(binding);
        Save();
    }

    Ref<EditorContext> m_Ctx;
    ScopedSubscription m_ShowSub;
    bool m_FocusRequested = false;

    // The file as last read or written
    std::vector<InputAction> m_Actions;
    std::optional<FileStamp> m_Stamp;
    std::string              m_Problem;     // why it can't be read
    std::string              m_SaveError;   // why the last change is not in it
    bool                     m_Missing = false;
    int                      m_Generation = 0;   // of m_Actions: how often the file was read

    // Waiting for a press
    bool                         m_Waiting = false;
    bool                         m_Request = false;   // the popup is to be opened
    size_t                       m_Action  = 0;
    std::optional<size_t>        m_Binding;
    std::optional<CapturedInput> m_Captured;
    std::optional<InputSource>   m_Held;              // the key that was bound, until it is up
    InputState                   m_Devices;           // controllers only
    PadAxes                      m_Axes{};
};
