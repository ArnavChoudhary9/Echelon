#pragma once
// Near-black, hairlines and almost square corners. Controls are outlines, white is the accent; the
// only colours are the files' and the axes'. Included by Theme.hpp.

inline Theme InkTheme() {
    Theme t;
    const Palette p{
        .Strip = Rgb(0x0B0B0C), .Panel = Rgb(0x0B0B0C), .Popup = Rgb(0x121214),
        .Field = Rgb(0x111113), .FieldHovered = Rgb(0x1D1D20), .FieldActive = Rgb(0x29292D),
        .Line = Rgb(0x2A2A2E), .Text = Rgb(0xE8E8EA), .Quiet = Rgb(0x8E8E95),
        .Accent = Rgb(0xFFFFFF),
        .Selected = Rgb(0x242427), .SelectedHovered = Rgb(0x18181A),
    };
    ImGuiStyle& s = t.Style;
    SetColors(s, p);
    s.Colors[ImGuiCol_TabSelected] = s.Colors[ImGuiCol_TabDimmedSelected] = Rgb(0x1D1D20);
    s.Colors[ImGuiCol_TabSelectedOverline] = p.Accent;

    s.WindowPadding    = ImVec2(10, 9);
    s.FramePadding     = ImVec2(8, 4);
    s.ItemSpacing      = ImVec2(7, 6);
    s.ItemInnerSpacing = ImVec2(6, 5);
    s.CellPadding      = ImVec2(4, 3);
    s.IndentSpacing    = 10;
    s.WindowRounding   = s.PopupRounding = s.FrameRounding = s.GrabRounding = 1;
    s.TabRounding      = s.SelectableRounding = s.MenuItemRounding = 0;
    s.WindowBorderSize = s.PopupBorderSize = s.FrameBorderSize = s.TabBorderSize = 1;
    s.TabBarBorderSize = 1;
    s.TabBarOverlineSize = 1;
    s.ScrollbarSize    = 7;
    s.ScrollbarRounding = 0;
    s.ScrollbarPadding = 2;
    s.DockingSeparatorSize = 1;
    s.SeparatorTextBorderSize = 1;
    s.SeparatorTextPadding = ImVec2(0, 5);
    s.WindowMenuButtonPosition = ImGuiDir_Right;

    t.Gap          = t.Well = p.Panel;
    t.Splitter     = p.Line;
    t.TabButtons   = t.TabQuiet = p.Quiet;
    t.SelectionBar = p.Accent;
    t.RowPadding   = 3;

    t.Section        = ImVec4(0, 0, 0, 0);
    t.SectionHovered = p.SelectedHovered;
    t.SectionActive  = p.Selected;
    t.LabelWidth     = t.ParamWidth = 130;
    t.Axis[0]        = Rgb(0xA8323C);
    t.Axis[1]        = Rgb(0x2F7A3C);
    t.Axis[2]        = Rgb(0x2F5FC4);
    t.AxisText       = Rgb(0xFFFFFF);
    t.ParamSet       = p.Text;
    t.ParamDefault   = p.Quiet;
    t.Reset          = ImVec4(0, 0, 0, 0);
    t.ResetHovered   = p.FieldHovered;
    t.ResetActive    = p.FieldActive;
    t.ResetText      = p.Quiet;

    t.GridIcon    = 58;
    t.GridGutter  = 46;
    t.GridRow     = 8;
    t.FileHovered = t.ToolHovered = Rgb(0xFFFFFF, 0.08f);
    t.FileActive  = t.ToolActive  = Rgb(0xFFFFFF, 0.15f);

    t.Trace   = p.Quiet;
    t.Debug   = Rgb(0xB4B4BA);
    t.Warn    = Rgb(0xD8C48C);
    t.Error   = t.Problem = Rgb(0xF0918C);
    t.Fatal   = Rgb(0xF08CC0);
    t.Message = Rgb(0x9A9AA0);
    t.DialogButton = 88;
    return t;
}

inline const bool kInkTheme = AddTheme("Ink", &InkTheme);
