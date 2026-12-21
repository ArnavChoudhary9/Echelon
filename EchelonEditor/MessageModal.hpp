#pragma once

/**
 * @file MessageModal.hpp
 * @brief Minimal ImGui "OK" message popup for editor errors/notices.
 *
 * shortcut: stand-in for user-facing errors until the editor debug console exists;
 * route these messages there (see docs/internal board) when it lands.
 */

#include <imgui.h>

#include <string>

class MessageModal {
public:
    void Show(std::string title, std::string text) {
        m_Title = std::move(title);
        m_Text  = std::move(text);
        m_Open  = true;
    }

    /** @brief Call once per frame at the root ImGui ID stack (not inside a menu). */
    void Draw() {
        if (m_Open) { ImGui::OpenPopup(PopupId()); m_Open = false; }

        ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing,
                                ImVec2(0.5f, 0.5f));
        if (ImGui::BeginPopupModal(PopupId(), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::PushTextWrapPos(ImGui::GetFontSize() * 30.0f);
            ImGui::TextUnformatted(m_Text.c_str());
            ImGui::PopTextWrapPos();
            ImGui::Spacing();
            if (ImGui::Button("OK", ImVec2(120, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape) ||
                ImGui::IsKeyPressed(ImGuiKey_Enter))
                ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
    }

private:
    // A fixed ID keeps the popup stable while the visible title changes.
    const char* PopupId() { m_Id = m_Title + "###EditorMessage"; return m_Id.c_str(); }

    std::string m_Title, m_Text, m_Id;
    bool m_Open = false;
};
