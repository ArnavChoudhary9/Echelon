#pragma once
// Light: off-white sheets, graphite text, thin separators and one strong orange-red, used sparingly.
// Included by Theme.hpp.

inline Theme PaperTheme() {
    Theme t;
    const Palette p{
        .Strip = Rgb(0xE9E7E2), .Panel = Rgb(0xFAF9F6), .Popup = Rgb(0xFFFFFF),
        .Field = Rgb(0xEAE7E0), .FieldHovered = Rgb(0xE0DCD3), .FieldActive = Rgb(0xD5D0C5),
        .Line = Rgb(0xD6D3CB), .Text = Rgb(0x26282C), .Quiet = Rgb(0x5F6166),
        .Accent = Rgb(0xC2410C),
        .Selected = Rgb(0xF6DFD2), .SelectedHovered = Rgb(0xEFECE6),
    };
    ImGuiStyle& s = t.Style;
    SetColors(s, p);
    s.Colors[ImGuiCol_TabSelectedOverline] = p.Accent;
    s.Colors[ImGuiCol_TabDimmedSelectedOverline] = Rgb(0xB4B0A7);
    s.Colors[ImGuiCol_ModalWindowDimBg] = Rgb(0x26282C, 0.30f);

    s.WindowPadding    = ImVec2(10, 9);
    s.FramePadding     = ImVec2(8, 4);
    s.ItemSpacing      = ImVec2(7, 5);
    s.ItemInnerSpacing = ImVec2(6, 5);
    s.CellPadding      = ImVec2(4, 3);
    s.IndentSpacing    = 10;
    s.WindowRounding   = s.PopupRounding = 6;
    s.FrameRounding    = s.GrabRounding = s.SelectableRounding = s.MenuItemRounding = 4;
    s.TabRounding      = 0;
    s.WindowBorderSize = s.PopupBorderSize = 1;
    s.FrameBorderSize  = 0;
    s.TabBarBorderSize = 0;
    s.TabBarOverlineSize = 2;
    s.ScrollbarSize    = 9;
    s.ScrollbarRounding = 5;
    s.ScrollbarPadding = 2;
    s.DockingSeparatorSize = 1;
    s.SeparatorTextBorderSize = 1;
    s.SeparatorTextPadding = ImVec2(0, 5);
    s.WindowMenuButtonPosition = ImGuiDir_Right;

    t.Gap          = p.Panel;
    t.Splitter     = p.Line;
    t.Well         = p.Panel;
    t.TabButtons   = t.TabQuiet = p.Quiet;
    t.SelectionBar = p.Accent;
    t.RowPadding   = 3;

    t.Section        = ImVec4(0, 0, 0, 0);
    t.SectionHovered = p.SelectedHovered;
    t.SectionActive  = p.FieldActive;
    t.LabelWidth     = t.ParamWidth = 130;
    t.Axis[0]        = Rgb(0xF3D3D3);
    t.Axis[1]        = Rgb(0xD3E8D3);
    t.Axis[2]        = Rgb(0xD3DDF3);
    t.AxisText       = p.Text;
    t.AxisGap        = 1;
    t.ParamSet       = p.Text;
    t.ParamDefault   = p.Quiet;
    t.Reset          = ImVec4(0, 0, 0, 0);
    t.ResetHovered   = p.SelectedHovered;
    t.ResetActive    = p.FieldActive;
    t.ResetText      = p.Quiet;

    t.GridIcon    = 64;
    t.GridGutter  = 40;
    t.GridRow     = 7;
    t.FileHovered = t.ToolHovered = Rgb(0x000000, 0.06f);
    t.FileActive  = t.ToolActive  = Rgb(0x000000, 0.12f);

    t.Trace   = p.Quiet;
    t.Debug   = Rgb(0x1D5F86);
    t.Warn    = Rgb(0x7D5200);
    t.Error   = t.Problem = Rgb(0xB3202C);
    t.Fatal   = Rgb(0x9B1C6E);
    t.Message = Rgb(0xA8A8AC);   // the viewport stays dark
    t.DialogButton = 88;
    return t;
}

inline const bool kPaperTheme = AddTheme("Paper", &PaperTheme);
