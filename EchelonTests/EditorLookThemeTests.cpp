#include <doctest.h>

#include "Echelon/Core/Base.hpp"
using namespace Echelon;   // the editor headers expect their includer to do this
#include "Theme.hpp"
#include "TempDir.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <set>
#include <string>

namespace {
    float Luminance(const ImVec4& c) {
        const auto linear = [](float v) { return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f); };
        return 0.2126f * linear(c.x) + 0.7152f * linear(c.y) + 0.0722f * linear(c.z);
    }

    ImVec4 Over(const ImVec4& top, const ImVec4& below) {
        const auto mix = [&](float a, float b) { return a * top.w + b * (1.0f - top.w); };
        return ImVec4(mix(top.x, below.x), mix(top.y, below.y), mix(top.z, below.z), 1.0f);
    }

    float Contrast(const ImVec4& text, const ImVec4& back) {
        const float a = Luminance(text), b = Luminance(back);
        return (std::max(a, b) + 0.05f) / (std::min(a, b) + 0.05f);
    }
}

TEST_CASE("Themes: Classic is first, names are unique, only Classic ignores the display's scale") {
    const auto& all = Themes();
    REQUIRE(!all.empty());
    CHECK(all.front().Name == "Classic");
    std::set<std::string> names;
    for (const ThemeEntry& entry : all) {
        CAPTURE(entry.Name);
        CHECK(names.insert(entry.Name).second);
        Theme theme = entry.Make();
        CHECK(theme.Classic == (entry.Name == "Classic"));
        CHECK(theme.GridIcon > 0.0f);
        CHECK(theme.LabelWidth > 0.0f);
        const float icon = theme.GridIcon, font = theme.FontSize;
        FitToDisplay(theme, 2.0f);
        CHECK(theme.GridIcon == (theme.Classic ? icon : icon * 1.5f));
        CHECK(theme.FontSize == (theme.Classic ? font : font * 1.5f));
    }
}

TEST_CASE("Themes: text is readable on everything it is drawn on") {
    for (const ThemeEntry& entry : Themes()) {
        const Theme t = entry.Make();
        if (t.Classic) continue;   // kept as it was
        const ImVec4* c = t.Style.Colors;
        const auto check = [&](const char* what, const ImVec4& text, const ImVec4& back, float least = 4.5f) {
            CAPTURE(entry.Name);
            CAPTURE(what);
            CHECK(Contrast(text, back) >= least);
        };
        const ImVec4 panel = c[ImGuiCol_WindowBg], text = c[ImGuiCol_Text], quiet = c[ImGuiCol_TextDisabled];
        for (const ImVec4& back : { panel, t.Well, c[ImGuiCol_PopupBg] }) {
            check("quiet text", quiet, back);
            check("problem", t.Problem, back);
            for (int i : { ImGuiCol_WindowBg, ImGuiCol_FrameBg, ImGuiCol_FrameBgHovered, ImGuiCol_FrameBgActive,
                           ImGuiCol_Button, ImGuiCol_ButtonHovered, ImGuiCol_ButtonActive, ImGuiCol_Header,
                           ImGuiCol_HeaderHovered, ImGuiCol_HeaderActive })
                check(ImGui::GetStyleColorName(i), text, Over(c[i], back));
        }
        check("hint in a field", quiet, c[ImGuiCol_FrameBg]);
        for (int i : { ImGuiCol_TitleBg, ImGuiCol_TitleBgActive, ImGuiCol_MenuBarBg, ImGuiCol_TabHovered,
                       ImGuiCol_TabSelected, ImGuiCol_TabDimmedSelected })
            check(ImGui::GetStyleColorName(i), text, Over(c[i], c[ImGuiCol_TitleBg]));
        check("quiet tab", t.TabQuiet, c[ImGuiCol_TitleBg]);
        check("tab buttons", t.TabButtons, c[ImGuiCol_TitleBg]);
        for (const ImVec4& section : { t.Section, t.SectionHovered, t.SectionActive }) check("section", text, Over(section, panel));
        for (const ImVec4& axis : t.Axis) check("axis", t.AxisText, axis);
        check("set parameter", t.ParamSet, panel);
        check("default parameter", t.ParamDefault, panel);
        for (const ImVec4& reset : { t.Reset, t.ResetHovered }) check("reset", t.ResetText, Over(reset, panel));
        for (const ImVec4& level : { t.Trace, t.Debug, t.Warn, t.Error, t.Fatal }) {
            check("log level", level, t.Well);
            check("log level on its button", level, Over(c[ImGuiCol_Button], t.Well));
        }
        // Not text: focus and the selected row must be seen, 3:1 for the line around a focused control.
        check("focus", c[ImGuiCol_NavCursor], panel, 3.0f);
        check("selected row", c[ImGuiCol_Header], panel, 1.15f);
    }
}

// Only Linux lets a test move the user config folder (XDG_CONFIG_HOME).
#ifdef ECHELON_PLATFORM_LINUX
TEST_CASE("Themes: the choice is kept per user, and anything unusable means the default") {
    struct Config {
        Config() {
            if (const char* old = std::getenv("XDG_CONFIG_HOME")) Previous = old;
            setenv("XDG_CONFIG_HOME", Dir.Path().c_str(), 1);
        }
        ~Config() {
            if (Previous) setenv("XDG_CONFIG_HOME", Previous->c_str(), 1);
            else unsetenv("XDG_CONFIG_HOME");
        }
        TempDir                    Dir;
        std::optional<std::string> Previous;
    } config;
    REQUIRE(ThemeFile() == config.Dir.Path() / "Echelon/editor.yaml");

    CHECK(FindTheme(kDefaultTheme).Name == kDefaultTheme);
    CHECK(LoadThemeChoice().Name == kDefaultTheme);   // nothing saved yet
    SaveThemeChoice("Classic");
    CHECK(LoadThemeChoice().Name == "Classic");       // a saved choice wins
    SaveThemeChoice(Themes().back().Name);
    CHECK(LoadThemeChoice().Name == Themes().back().Name);
    SaveThemeChoice("From a newer editor");
    CHECK(LoadThemeChoice().Name == kDefaultTheme);
    for (const char* broken : { "Theme: [unclosed", "Theme: [a, list]", "just text", "- a\n- list", "" }) {
        CAPTURE(broken);
        config.Dir.Write("Echelon/editor.yaml", broken);
        CHECK(LoadThemeChoice().Name == kDefaultTheme);
    }
}
#endif
