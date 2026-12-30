#pragma once
// Softer, slightly warm mid-dark. Every panel is a round card with a gap around it; roomy, with a
// muted green accent. Included by Theme.hpp.

inline Theme CardsTheme() {
    Theme t;
    const Palette p{
        .Strip = Rgb(0x34322F), .Panel = Rgb(0x34322F), .Popup = Rgb(0x403D39),
        .Field = Rgb(0x45423D), .FieldHovered = Rgb(0x524E48), .FieldActive = Rgb(0x5C5851),
        .Line = Rgb(0x4B4843), .Text = Rgb(0xEDE9E2), .Quiet = Rgb(0xB5AFA5),
        .Accent = Rgb(0x9BC29A),
        .Selected = Rgb(0x4A5F4B), .SelectedHovered = Rgb(0x423F3A),
    };
    ImGuiStyle& s = t.Style;
    SetColors(s, p);
    s.Colors[ImGuiCol_MenuBarBg]   = Rgb(0x211F1D);   // sits on the gap, not on a card
    s.Colors[ImGuiCol_TabHovered]  = p.SelectedHovered;

    s.WindowPadding    = ImVec2(12, 10);
    s.FramePadding     = ImVec2(9, 5);
    s.ItemSpacing      = ImVec2(8, 7);
    s.ItemInnerSpacing = ImVec2(6, 6);
    s.CellPadding      = ImVec2(4, 3);
    s.IndentSpacing    = 12;
    s.WindowRounding   = 10;
    s.PopupRounding    = 9;
    s.FrameRounding    = s.GrabRounding = s.TabRounding = s.SelectableRounding = s.MenuItemRounding = 6;
    s.WindowBorderSize = s.PopupBorderSize = s.FrameBorderSize = 0;
    s.TabBarBorderSize = s.TabBarOverlineSize = 0;
    s.ScrollbarSize    = 10;
    s.ScrollbarRounding = 6;
    s.ScrollbarPadding = 3;
    s.DockingSeparatorSize = 8;
    s.SeparatorTextBorderSize = 1;
    s.SeparatorTextPadding = ImVec2(0, 6);
    s.WindowMenuButtonPosition = ImGuiDir_Right;

    t.Gap          = t.Splitter = Rgb(0x211F1D);
    t.Well         = p.Panel;
    t.TabButtons   = t.TabQuiet = p.Quiet;
    t.TabUnderline = p.Accent;
    t.DockPadding  = 8;
    t.CardRounding = 10;
    t.RowPadding   = 4;
    t.RowRounding  = 6;

    t.Section        = Rgb(0x3E3B37);
    t.SectionHovered = p.FieldHovered;
    t.SectionActive  = p.FieldActive;
    t.SectionLines   = false;
    t.LabelWidth     = t.ParamWidth = 132;
    t.Axis[0]        = Rgb(0x9C4A47);
    t.Axis[1]        = Rgb(0x4B7350);
    t.Axis[2]        = Rgb(0x4B6A9C);
    t.AxisText       = Rgb(0xFFFFFF);
    t.AxisGap        = 2;
    t.ParamSet       = p.Text;
    t.ParamDefault   = p.Quiet;
    t.Reset          = ImVec4(0, 0, 0, 0);
    t.ResetHovered   = p.SelectedHovered;
    t.ResetActive    = p.FieldActive;
    t.ResetText      = p.Quiet;

    t.GridIcon    = 72;
    t.GridGutter  = 40;
    t.GridRow     = 8;
    t.FileHovered = t.ToolHovered = Rgb(0xFFFFFF, 0.07f);
    t.FileActive  = t.ToolActive  = Rgb(0xFFFFFF, 0.13f);

    t.Trace   = p.Quiet;
    t.Debug   = Rgb(0xA3C6D4);
    t.Warn    = Rgb(0xE6C07A);
    t.Error   = t.Problem = Rgb(0xF2A197);
    t.Fatal   = Rgb(0xEFA3C8);
    t.Message = Rgb(0xB5AFA5);
    t.DialogButton = 92;
    return t;
}

inline const bool kCardsTheme = AddTheme("Cards", &CardsTheme);
