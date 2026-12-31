#pragma once

/**
 * @file Theme.hpp
 * @brief The editor's look in one place: ImGui's style plus the colours and sizes the panels use.
 *
 * Each theme is one file in Themes/, listed under View > Theme; deleting the file removes the theme.
 * Classic is the original look, kDefaultTheme what a new user gets. The choice is kept per user, in editor.yaml.
 */

#include "Echelon/Core/FileUtils.hpp"
#include "Echelon/Core/Log.hpp"
#include "Echelon/Platform/OS.hpp"

#include "imgui.h"

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <cmath>
#include <exception>
#include <filesystem>
#include <string>
#include <vector>

/** @brief 0xRRGGBB */
constexpr ImVec4 Rgb(uint32_t hex, float alpha = 1.0f) {
    return ImVec4(((hex >> 16) & 255) / 255.0f, ((hex >> 8) & 255) / 255.0f, (hex & 255) / 255.0f, alpha);
}

struct Theme {
    // Sizes are for a 100 % display; FitToDisplay() scales them. Classic's are final.
    bool       Classic  = false;    ///< the original icons and row layout, Open Sans
    float      FontSize = 16.0f;
    ImGuiStyle Style;

    // Dock area
    ImVec4 Gap, Splitter;           ///< behind the panels, and between them
    ImVec4 Well;                    ///< background of the Content Browser and the Console
    ImVec4 TabButtons;              ///< the menu and close buttons on tab bars
    ImVec4 TabQuiet;                ///< names of tabs that are not in front
    ImVec4 TabUnderline;            ///< under the name of the tab in front; alpha 0: none
    float  DockPadding  = 0.0f;
    float  CardRounding = 0.0f;     ///< corners of docked panels

    // Hierarchy
    ImVec4 SelectionBar;            ///< at the left of the selected row; alpha 0: none
    float  RowPadding  = 0.0f;
    float  RowRounding = 0.0f;

    // Inspector
    ImVec4 Section, SectionHovered, SectionActive;   ///< component headers
    bool   SectionLines = true;                      ///< a line above each
    float  LabelWidth = 0.0f, ParamWidth = 0.0f;
    ImVec4 Axis[3];                                  ///< X, Y, Z buttons, under AxisText
    ImVec4 AxisText;
    float  AxisGap = 0.0f;
    ImVec4 ParamSet, ParamDefault;                   ///< names of parameters the material sets / leaves alone
    ImVec4 Reset, ResetHovered, ResetActive, ResetText;

    // Content Browser
    float  GridIcon = 0.0f, GridGutter = 0.0f, GridRow = 0.0f;
    ImVec4 FileHovered, FileActive;

    // Shared
    ImVec4 ToolHovered, ToolActive;                  ///< toolbar buttons
    ImVec4 Trace, Debug, Warn, Error, Fatal;         ///< log levels
    ImVec4 Problem;                                  ///< error text in dialogs
    ImVec4 Message;                                  ///< text over the (dark) viewport
    float  DialogButton = 0.0f;                      ///< width of Create / Cancel
};

struct ThemeEntry {
    std::string Name;
    Theme     (*Make)();
};

/** @brief All themes in menu order. Classic, which every fallback needs, is always the first. */
inline std::vector<ThemeEntry>& Themes() {
    static std::vector<ThemeEntry> themes;
    return themes;
}

inline bool AddTheme(const char* name, Theme (*make)()) {
    Themes().push_back({ name, make });
    return true;
}

/** @brief ImGui's style as the engine sets it up; Classic is built on it. */
inline ImGuiStyle g_EngineStyle;

/** @brief The theme in use. Changed between frames only (EditorLayer::ApplyTheme). */
inline Theme g_Theme;

/** @brief Scale a theme's sizes for a display. Classic has one size everywhere. */
inline void FitToDisplay(Theme& theme, float contentScale) {
    if (theme.Classic) return;
    // Half way: at the full factor little fits on a 200 % display, and the text there is sharp anyway.
    const float scale = std::clamp((1.0f + contentScale) * 0.5f, 1.0f, 3.0f);
    theme.Style.ScaleAllSizes(scale);
    for (float* size : { &theme.FontSize, &theme.DockPadding, &theme.CardRounding, &theme.RowPadding, &theme.RowRounding,
                         &theme.LabelWidth, &theme.ParamWidth, &theme.AxisGap, &theme.GridIcon, &theme.GridGutter,
                         &theme.GridRow, &theme.DialogButton })
        *size = std::round(*size * scale);
}

/** @brief The few colours a design is made of, spread over all of ImGui's. */
struct Palette {
    ImVec4 Strip, Panel, Popup;             ///< tab strip and menu bar, panel, menus and dialogs
    ImVec4 Field, FieldHovered, FieldActive;
    ImVec4 Line, Text, Quiet;
    ImVec4 Accent;
    ImVec4 Selected, SelectedHovered;       ///< rows, menu items
};

inline void SetColors(ImGuiStyle& style, const Palette& p) {
    const auto alpha = [](ImVec4 color, float a) { color.w = a; return color; };
    const ImVec4 none(0, 0, 0, 0);
    ImVec4* c = style.Colors;
    c[ImGuiCol_Text] = c[ImGuiCol_InputTextCursor] = c[ImGuiCol_UnsavedMarker] = p.Text;
    c[ImGuiCol_TextDisabled] = p.Quiet;
    c[ImGuiCol_TextLink]     = p.Accent;
    c[ImGuiCol_WindowBg] = c[ImGuiCol_DockingEmptyBg] = p.Panel;
    c[ImGuiCol_ChildBg]  = c[ImGuiCol_BorderShadow] = none;
    c[ImGuiCol_PopupBg]  = p.Popup;
    c[ImGuiCol_FrameBg]        = c[ImGuiCol_Button]        = c[ImGuiCol_CheckboxSelectedBg] = p.Field;
    c[ImGuiCol_FrameBgHovered] = c[ImGuiCol_ButtonHovered] = p.FieldHovered;
    c[ImGuiCol_FrameBgActive]  = c[ImGuiCol_ButtonActive]  = p.FieldActive;
    c[ImGuiCol_TitleBg] = c[ImGuiCol_TitleBgActive] = c[ImGuiCol_TitleBgCollapsed] = c[ImGuiCol_MenuBarBg] = p.Strip;
    c[ImGuiCol_Tab] = c[ImGuiCol_TabDimmed] = none;
    c[ImGuiCol_TabSelected] = c[ImGuiCol_TabDimmedSelected] = p.Panel;
    c[ImGuiCol_TabHovered]  = p.FieldHovered;
    c[ImGuiCol_TabSelectedOverline] = c[ImGuiCol_TabDimmedSelectedOverline] = none;
    c[ImGuiCol_ScrollbarBg]          = none;
    c[ImGuiCol_ScrollbarGrab]        = alpha(p.Quiet, 0.35f);
    c[ImGuiCol_ScrollbarGrabHovered] = alpha(p.Quiet, 0.60f);
    c[ImGuiCol_ScrollbarGrabActive]  = alpha(p.Quiet, 0.85f);
    c[ImGuiCol_Header]        = p.Selected;
    c[ImGuiCol_HeaderHovered] = p.SelectedHovered;
    c[ImGuiCol_HeaderActive]  = p.Selected;
    c[ImGuiCol_Border] = c[ImGuiCol_Separator] = c[ImGuiCol_TreeLines] = p.Line;
    c[ImGuiCol_TableBorderStrong] = p.Line;
    c[ImGuiCol_TableBorderLight]  = none;
    c[ImGuiCol_TableHeaderBg] = p.Strip;
    c[ImGuiCol_TableRowBg]    = c[ImGuiCol_TableRowBgAlt] = none;
    c[ImGuiCol_ResizeGrip]    = none;
    c[ImGuiCol_CheckMark] = c[ImGuiCol_SliderGrab] = c[ImGuiCol_SliderGrabActive] = p.Accent;
    c[ImGuiCol_SeparatorHovered] = c[ImGuiCol_SeparatorActive] = p.Accent;
    c[ImGuiCol_ResizeGripHovered] = c[ImGuiCol_ResizeGripActive] = p.Accent;
    c[ImGuiCol_PlotLines] = c[ImGuiCol_PlotLinesHovered] = c[ImGuiCol_PlotHistogram] = c[ImGuiCol_PlotHistogramHovered] = p.Accent;
    c[ImGuiCol_DragDropTarget] = c[ImGuiCol_NavCursor] = c[ImGuiCol_NavWindowingHighlight] = p.Accent;
    c[ImGuiCol_DragDropTargetBg] = none;
    c[ImGuiCol_DockingPreview]   = alpha(p.Accent, 0.4f);
    c[ImGuiCol_TextSelectedBg]   = alpha(p.Accent, 0.35f);
    c[ImGuiCol_NavWindowingDimBg] = c[ImGuiCol_ModalWindowDimBg] = ImVec4(0, 0, 0, 0.45f);
}

// ---- The user's choice --------------------------------------------------

inline fs::path ThemeFile() {
    const fs::path dir = Echelon::OS::GetUserConfigDir();
    return dir.empty() ? fs::path{} : dir / "editor.yaml";
}

/** @brief Used until the user picks one; Classic if its file was removed. */
inline constexpr const char* kDefaultTheme = "Graphite";

/** @brief The theme of that name; the default if there is none, e.g. when a newer editor saved it. */
inline const ThemeEntry& FindTheme(const std::string& name) {
    const auto& all = Themes();
    const auto it = std::find_if(all.begin(), all.end(), [&](const ThemeEntry& t) { return t.Name == name; });
    if (it != all.end()) return *it;
    return name == kDefaultTheme ? all.front() : FindTheme(kDefaultTheme);
}

inline const ThemeEntry& LoadThemeChoice() {
    std::string name;
    std::error_code ec;
    if (const fs::path file = ThemeFile(); !file.empty() && fs::exists(file, ec)) {
        try {
            name = YAML::LoadFile(file.string())["Theme"].as<std::string>("");
        } catch (const std::exception& e) {
            ECHELON_LOG_WARN("[Editor] Couldn't read {}: {}", file.string(), e.what());
        }
    }
    return FindTheme(name);
}

inline void SaveThemeChoice(const std::string& name) {
    const fs::path file = ThemeFile();
    if (file.empty()) return;
    YAML::Emitter out;
    out << YAML::BeginMap << YAML::Key << "Theme" << YAML::Value << name << YAML::EndMap;
    if (!Echelon::WriteFileAtomic(file, std::string(out.c_str()) + "\n"))
        ECHELON_LOG_WARN("[Editor] The theme will not be remembered: couldn't write {}", file.string());
}

#include "Themes/Classic.hpp"
#if __has_include("Themes/Graphite.hpp")
#include "Themes/Graphite.hpp"
#endif
#if __has_include("Themes/Ink.hpp")
#include "Themes/Ink.hpp"
#endif
#if __has_include("Themes/Cards.hpp")
#include "Themes/Cards.hpp"
#endif
#if __has_include("Themes/Paper.hpp")
#include "Themes/Paper.hpp"
#endif

/** @brief On the line of the field beside it; the original labels sit higher. */
inline void AlignLabel() {
    if (!g_Theme.Classic) ImGui::AlignTextToFramePadding();
}
