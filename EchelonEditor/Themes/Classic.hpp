#pragma once
// The original look. Included by Theme.hpp.

inline Theme ClassicTheme() {
    Theme t;
    t.Classic  = true;
    t.FontSize = 28.0f;
    t.Style    = g_EngineStyle;
    const ImVec4* c = t.Style.Colors;

    t.Gap        = t.Well = c[ImGuiCol_WindowBg];
    t.Splitter   = c[ImGuiCol_Border];
    t.TabButtons = t.TabQuiet = c[ImGuiCol_Text];

    t.Section        = c[ImGuiCol_Header];
    t.SectionHovered = c[ImGuiCol_HeaderHovered];
    t.SectionActive  = c[ImGuiCol_HeaderActive];
    t.LabelWidth     = 90.0f;
    t.ParamWidth     = 168.0f;
    t.Axis[0]        = ImVec4(0.80f, 0.15f, 0.20f, 1.0f);
    t.Axis[1]        = ImVec4(0.20f, 0.65f, 0.25f, 1.0f);
    t.Axis[2]        = ImVec4(0.15f, 0.30f, 0.80f, 1.0f);
    t.AxisText       = t.ResetText = c[ImGuiCol_Text];
    t.ParamSet       = ImVec4(0.90f, 0.78f, 0.30f, 1.0f);
    t.ParamDefault   = ImVec4(0.75f, 0.75f, 0.75f, 1.0f);
    t.Reset          = ImVec4(0.50f, 0.12f, 0.12f, 1.0f);
    t.ResetHovered   = ImVec4(0.70f, 0.20f, 0.20f, 1.0f);
    t.ResetActive    = ImVec4(0.50f, 0.10f, 0.10f, 1.0f);

    t.GridIcon    = 110.0f;
    t.GridGutter  = 36.0f;
    t.GridRow     = 12.0f;
    t.FileHovered = ImVec4(1.0f, 1.0f, 1.0f, 0.08f);
    t.FileActive  = ImVec4(1.0f, 1.0f, 1.0f, 0.15f);

    t.ToolHovered  = ImVec4(1.0f, 1.0f, 1.0f, 0.15f);
    t.ToolActive   = ImVec4(1.0f, 1.0f, 1.0f, 0.30f);
    t.Trace        = ImVec4(0.70f, 0.70f, 0.73f, 1.0f);
    t.Debug        = ImVec4(0.50f, 0.75f, 0.90f, 1.0f);
    t.Warn         = ImVec4(1.00f, 0.80f, 0.30f, 1.0f);
    t.Error        = ImVec4(1.00f, 0.40f, 0.35f, 1.0f);
    t.Fatal        = ImVec4(1.00f, 0.35f, 0.75f, 1.0f);
    t.Problem      = ImVec4(1.00f, 0.45f, 0.40f, 1.0f);
    t.Message      = ImVec4(110 / 255.0f, 110 / 255.0f, 110 / 255.0f, 1.0f);
    t.DialogButton = 120.0f;
    return t;
}

inline const bool kClassicTheme = AddTheme("Classic", &ClassicTheme);
