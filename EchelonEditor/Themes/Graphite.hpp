#pragma once
// Neutral dark greys. Panels differ by tone only, no lines; compact; blue is kept for what is selected
// or active. Included by Theme.hpp.

inline Theme GraphiteTheme() {
    Theme t;
    const Palette p{
        .Strip = Rgb(0x141517), .Panel = Rgb(0x222327), .Popup = Rgb(0x2C2D32),
        .Field = Rgb(0x31333A), .FieldHovered = Rgb(0x3B3D45), .FieldActive = Rgb(0x44474F),
        .Line = Rgb(0x36383E), .Text = Rgb(0xDADCE0), .Quiet = Rgb(0x9A9DA6),
        .Accent = Rgb(0x6EA3E8),
        .Selected = Rgb(0x28446A), .SelectedHovered = Rgb(0x32353C),
    };
    ImGuiStyle& s = t.Style;
    SetColors(s, p);
    s.Colors[ImGuiCol_TabSelectedOverline] = p.Accent;   // the panel that has the keyboard

    s.WindowPadding    = ImVec2(8, 7);
    s.FramePadding     = ImVec2(7, 3);
    s.ItemSpacing      = ImVec2(6, 4);
    s.ItemInnerSpacing = ImVec2(5, 4);
    s.CellPadding      = ImVec2(4, 2);
    s.IndentSpacing    = 10;
    s.WindowRounding   = s.PopupRounding = 5;
    s.FrameRounding    = s.GrabRounding = s.TabRounding = s.SelectableRounding = s.MenuItemRounding = 3;
    s.WindowBorderSize = s.PopupBorderSize = s.FrameBorderSize = 0;
    s.TabBarBorderSize = 0;
    s.TabBarOverlineSize = 1;
    s.ScrollbarSize    = 8;
    s.ScrollbarRounding = 4;
    s.ScrollbarPadding = 2;
    s.DockingSeparatorSize = 1;
    s.SeparatorTextBorderSize = 1;
    s.SeparatorTextPadding = ImVec2(0, 4);
    s.WindowMenuButtonPosition = ImGuiDir_Right;

    t.Gap          = t.Well = t.Splitter = Rgb(0x1B1C1F);
    t.TabButtons   = t.TabQuiet = p.Quiet;
    t.RowPadding   = 2;
    t.RowRounding  = 3;

    t.Section        = Rgb(0x2B2D32);
    t.SectionHovered = p.FieldHovered;
    t.SectionActive  = p.FieldActive;
    t.SectionLines   = false;
    t.LabelWidth     = t.ParamWidth = 128;
    t.Axis[0]        = Rgb(0x9C3B43);
    t.Axis[1]        = Rgb(0x3C7443);
    t.Axis[2]        = Rgb(0x3A62A8);
    t.AxisText       = Rgb(0xFFFFFF);
    t.AxisGap        = 1;
    t.ParamSet       = p.Text;
    t.ParamDefault   = p.Quiet;
    t.Reset          = ImVec4(0, 0, 0, 0);
    t.ResetHovered   = p.SelectedHovered;
    t.ResetActive    = p.FieldActive;
    t.ResetText      = p.Quiet;

    t.GridIcon    = 60;
    t.GridGutter  = 40;
    t.GridRow     = 5;
    t.FileHovered = t.ToolHovered = Rgb(0xFFFFFF, 0.07f);
    t.FileActive  = t.ToolActive  = Rgb(0xFFFFFF, 0.13f);

    t.Trace   = p.Quiet;
    t.Debug   = Rgb(0x86B8D8);
    t.Warn    = Rgb(0xE0B458);
    t.Error   = t.Problem = Rgb(0xF08078);
    t.Fatal   = Rgb(0xEE82BE);
    t.Message = Rgb(0xA8A8AC);
    t.DialogButton = 84;
    return t;
}

inline const bool kGraphiteTheme = AddTheme("Graphite", &GraphiteTheme);
