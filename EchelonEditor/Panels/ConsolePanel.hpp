#pragma once

/**
 * @file ConsolePanel.hpp
 * @brief Log viewer + command line, docked beside the Content Browser.
 *
 * Polls LogBuffer once per frame (also while closed or behind another tab, so the
 * unseen warning/error counts in the title stay right) and keeps its own capped copy.
 * Typed lines go to Console::Execute.
 */

#include "Echelon/ImGui/Panel.hpp"
#include "Echelon/Console/Console.hpp"
#include "Echelon/Logger/LogBuffer.hpp"
#include "ConsoleHistory.hpp"
#include "EditorContext.hpp"
#include "Theme.hpp"

#include "imgui_internal.h"   // RenderTextEllipsis
#include "misc/cpp/imgui_stdlib.h"

#include <algorithm>
#include <array>
#include <ctime>
#include <deque>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

class ConsolePanel : public Panel {
public:
    explicit ConsolePanel(Ref<EditorContext> ctx)
        : Panel("Console"), m_Ctx(std::move(ctx)) {}

    void OnAttach() override {
        m_History.Load();
        m_HistoryPos = m_History.Get().size();
        Console::Register("clear", "clear", "Clear the Console panel.",
                          [this](const Console::Args&) { Clear(); });
        m_ShowSub = OnMessage<ShowConsoleEvent>([this](const ShowConsoleEvent&) {
            m_Open = true;
            m_FocusRequested = true;
            Reveal(LogLevel::Error);
        });
    }

    void OnDetach() override {
        m_ShowSub.Reset();
        Console::Unregister("clear");
    }

    void OnImGUIRender() override {
        PollLog();
        m_Ctx->ConsoleInputActive = false;   // stays false when closed or behind another tab
        if (!m_Open) { m_Visible = false; return; }

        if (m_Ctx->ContentBrowserDockId)
            ImGui::SetNextWindowDockID(m_Ctx->ContentBrowserDockId, ImGuiCond_FirstUseEver);
        if (m_FocusRequested) {
            ImGui::SetNextWindowFocus();
            m_FocusRequested = false;
        }

        ImGui::PushStyleColor(ImGuiCol_WindowBg, g_Theme.Well);
        const bool draw = ImGui::Begin(Title().c_str(), &m_Open);
        ImGui::PopStyleColor();
        // On its first frame a docked window draws even if its tab is behind another one.
        m_Visible = draw && !ImGui::IsWindowAppearing();
        if (m_Visible) m_UnseenWarnings = m_UnseenErrors = 0;
        if (draw) OnDraw();
        ImGui::End();
    }

protected:
    void OnDraw() override {
        DrawToolbar();
        ImGui::Separator();
        if (m_Dirty) RebuildRows();

        // The list gives up room for the details of the clicked entry.
        float details = 0.0f;
        if (m_Selected) {
            const float line = ImGui::GetTextLineHeightWithSpacing();
            details = std::max(line * 4.0f, std::min(line * 9.0f, ImGui::GetContentRegionAvail().y * 0.4f));
        }
        DrawRows(details);
        // Not on the frame of the click: the list has not made room yet.
        if (details > 0.0f && m_Selected) DrawDetails(details - ImGui::GetStyle().ItemSpacing.y);
        DrawInput();
    }

private:
    static constexpr size_t kMaxEntries = 5000;
    static constexpr int    kLevels     = 5;   // Fatal shares the Error toggle
    static constexpr const char* kLevelNames[] = { "Trace", "Debug", "Info", "Warn", "Error", "Fatal" };

    struct Row {
        size_t Index;       // into m_Entries: the first occurrence, which places the row
        size_t Latest;      // the newest occurrence, whose time is shown
        int    Count = 1;
    };

    static int LevelSlot(LogLevel level) {
        return std::min(static_cast<int>(level), kLevels - 1);
    }

    // ---- Data ----------------------------------------------------------
    void PollLog() {
        m_Incoming.clear();
        m_LastSeq = LogBuffer::Get().ReadSince(m_LastSeq, m_Incoming);
        if (m_Incoming.empty()) return;

        for (LogEntry& e : m_Incoming) {
            ++m_LevelCounts[LevelSlot(e.Level)];
            m_Sources.try_emplace(e.Source, true);
            if (!m_Visible) {
                if (e.Level == LogLevel::Warn) ++m_UnseenWarnings;
                if (e.Level >= LogLevel::Error) ++m_UnseenErrors;
            }
            m_Entries.push_back(std::move(e));
        }
        // shortcut: once full, a scrolled-up view slides as old rows drop; offset the scroll if that annoys.
        while (m_Entries.size() > kMaxEntries) {
            --m_LevelCounts[LevelSlot(m_Entries.front().Level)];
            m_Entries.pop_front();
        }
        m_Dirty = true;
    }

    void Clear() {
        m_LastSeq = LogBuffer::Get().LatestSeq();   // also skips the echoed "> clear"
        m_Entries.clear();
        m_Selected.reset();
        m_LevelCounts.fill(0);
        m_Dirty = true;
    }

    // The user is waiting for this Console::Print line: undo whatever would hide it.
    void Reveal(LogLevel level) {
        m_ShowLevel[LevelSlot(level)] = m_Sources["Console"] = true;
        m_Search.Clear();
        m_ScrollToEnd = true;
        m_Dirty = true;
    }

    // Rebuilt whole (not patched), so dropping old entries can't leave stale indices.
    void RebuildRows() {
        m_Dirty = false;
        m_Rows.clear();
        std::map<std::tuple<LogLevel, std::string_view, std::string_view>, size_t> seen;
        for (size_t i = 0; i < m_Entries.size(); ++i) {
            const LogEntry& e = m_Entries[i];
            if (!m_ShowLevel[LevelSlot(e.Level)] || !m_Sources[e.Source]) continue;
            if (!m_Search.PassFilter(e.Message.c_str())) continue;
            // Replies and errors for the user never merge into an older, off-screen row.
            if (m_Collapse && e.Source != "Console") {
                auto [it, inserted] = seen.try_emplace({ e.Level, e.Source, e.Message }, m_Rows.size());
                if (!inserted) {
                    Row& first = m_Rows[it->second];
                    first.Latest = i;
                    ++first.Count;
                    continue;
                }
            }
            m_Rows.push_back({ i, i });
        }
    }

    // ---- Text ----------------------------------------------------------
    // ImGui hashes only what follows "###", so the dock slot survives title changes.
    std::string Title() const {
        std::string title = m_Name;
        if (m_UnseenWarnings || m_UnseenErrors) title += " ";
        if (m_UnseenWarnings) title += " W" + std::to_string(m_UnseenWarnings);
        if (m_UnseenErrors)   title += " E" + std::to_string(m_UnseenErrors);
        return title + "###" + m_Name;
    }

    static std::string TimeText(const LogEntry& e) {
        const std::time_t t = std::chrono::system_clock::to_time_t(e.Time);
        char buf[16];
        std::strftime(buf, sizeof(buf), "%H:%M:%S", std::localtime(&t));
        return buf;
    }

    static std::string Location(const LogEntry& e) {
        return e.File.empty() ? std::string{} : e.File + ":" + std::to_string(e.Line);
    }

    static std::string CopyText(const LogEntry& e) {
        std::string text = "[" + TimeText(e) + "] [" + e.Source + "] [" +
                           kLevelNames[static_cast<int>(e.Level)] + "] " + e.Message;
        if (!e.File.empty()) text += " (" + Location(e) + ")";
        return text;
    }

    // The clipper needs one line per row: the first line, marked when there is more.
    static std::string RowText(const LogEntry& e) {
        const std::string& m = e.Message;
        const size_t start = std::min(m.find_first_not_of("\r\n"), m.size());
        const size_t eol = m.find_first_of("\r\n", start);
        std::string text = m.substr(start, eol - start);
        if (m.find_first_not_of("\r\n", eol) != std::string::npos) text += " ...";
        return text;
    }

    static ImVec4 LevelColor(LogLevel level) {
        switch (level) {
            case LogLevel::Trace: return g_Theme.Trace;
            case LogLevel::Debug: return g_Theme.Debug;
            case LogLevel::Warn:  return g_Theme.Warn;
            case LogLevel::Error: return g_Theme.Error;
            case LogLevel::Fatal: return g_Theme.Fatal;
            default:              return ImGui::GetStyleColorVec4(ImGuiCol_Text);
        }
    }

    // ---- Toolbar -------------------------------------------------------
    // Continue the toolbar line, wrapping when the next item would be cut off.
    static void NextItem(float width) {
        ImGui::SameLine();
        if (ImGui::GetContentRegionAvail().x < width) ImGui::NewLine();
    }

    static float ButtonWidth(const char* label) {
        return ImGui::CalcTextSize(label, nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2.0f;
    }

    static bool Toggle(const char* label, bool& on, const ImVec4& color) {
        NextItem(ButtonWidth(label));
        ImGui::PushStyleColor(ImGuiCol_Button, on ? ImGui::GetStyleColorVec4(ImGuiCol_Button) : ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        ImGui::PushStyleColor(ImGuiCol_Text, on ? color : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, on ? ImGui::GetStyle().FrameBorderSize : 0.0f);
        const bool clicked = ImGui::Button(label);
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(2);
        if (clicked) on = !on;
        return clicked;
    }

    void DrawToolbar() {
        const ImVec4 text = ImGui::GetStyleColorVec4(ImGuiCol_Text);
        if (ImGui::Button("Clear")) Clear();
        m_Dirty |= Toggle("Collapse", m_Collapse, text);
        Toggle("Timestamps",  m_Timestamps, text);
        Toggle("Auto-scroll", m_AutoScroll, text);

        for (int i = 0; i < kLevels; ++i) {
            const std::string label = std::string(kLevelNames[i]) + " " +
                                      std::to_string(m_LevelCounts[i]) + "###" + kLevelNames[i];
            m_Dirty |= Toggle(label.c_str(), m_ShowLevel[i], LevelColor(static_cast<LogLevel>(i)));
        }

        const auto shown = std::count_if(m_Sources.begin(), m_Sources.end(),
                                         [](const auto& s) { return s.second; });
        const std::string sources = "Sources " + std::to_string(shown) + "/" +
                                    std::to_string(m_Sources.size()) + "###Sources";
        NextItem(ButtonWidth(sources.c_str()));
        if (ImGui::Button(sources.c_str())) ImGui::OpenPopup("##sources");
        if (ImGui::BeginPopup("##sources")) {
            for (auto& [name, show] : m_Sources)
                m_Dirty |= ImGui::Checkbox(name.c_str(), &show);
            ImGui::EndPopup();
        }

        const float searchWidth = ImGui::GetFontSize() * 10.0f;
        NextItem(searchWidth);
        ImGui::SetNextItemWidth(std::max(searchWidth, ImGui::GetContentRegionAvail().x));
        if (ImGui::InputTextWithHint("##search", "Search (inc,-exc)", m_Search.InputBuf,
                                     IM_ARRAYSIZE(m_Search.InputBuf))) {
            m_Search.Build();
            m_Dirty = true;
        }
        m_Ctx->ConsoleInputActive |= ImGui::IsItemActive();
    }

    // ---- Rows ----------------------------------------------------------
    // What every row of one frame shares.
    struct Columns {
        float Height, Source, Message;   // row height; source and message, from the row's left edge
    };

    void DrawRows(float details) {
        if (ImGui::BeginChild("##rows", ImVec2(0.0f, -(ImGui::GetFrameHeightWithSpacing() + details)))) {
            // Stick to the bottom only if the user has not scrolled up; a resize (the details
            // opening) is not scrolling up.
            const float height = ImGui::GetWindowHeight();
            m_AtBottom = ImGui::GetScrollY() >= ImGui::GetScrollMaxY() || (height != m_RowsHeight && m_AtBottom);
            m_RowsHeight = height;

            const ImGuiStyle& style = ImGui::GetStyle();
            const float line = ImGui::GetTextLineHeight();
            float sourceWidth = 0.0f;
            for (const auto& source : m_Sources)
                sourceWidth = std::max(sourceWidth, ImGui::CalcTextSize(source.first.c_str()).x);
            Columns columns;
            columns.Height  = line + style.FramePadding.y * 2.0f + 1.0f;   // 1: the line between entries
            columns.Source  = style.FramePadding.x + line + style.ItemSpacing.x;
            columns.Message = columns.Source + sourceWidth + style.ItemSpacing.x * 2.0f;

            // The details have just opened and shrunk the list: keep the clicked row in view.
            if (m_Reveal >= 0) {
                const float top = m_Reveal * columns.Height;
                const float scroll = m_AtBottom ? ImGui::GetScrollMaxY() : ImGui::GetScrollY();
                const float keep = std::max(std::min(scroll, top), top + columns.Height - height);
                if (keep != scroll) {
                    ImGui::SetScrollY(keep);
                    m_AtBottom = false;
                }
                m_Reveal = -1;
            }

            bool openMenu = false;
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(style.ItemSpacing.x, 0.0f));
            ImGuiListClipper clipper;
            clipper.Begin(static_cast<int>(m_Rows.size()));
            while (clipper.Step())
                for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
                    const bool open = m_Selected.has_value();
                    openMenu |= DrawRow(m_Rows[i], columns);
                    if (!open && m_Selected) m_Reveal = i;
                }
            clipper.End();
            ImGui::PopStyleVar();

            // The menu works on a copy: its row may scroll away or be dropped while it is open.
            if (openMenu) ImGui::OpenPopup("##rowmenu");
            DrawRowMenu();

            if (m_ScrollToEnd || (m_AutoScroll && m_AtBottom))
                ImGui::SetScrollHereY(1.0f);
            m_ScrollToEnd = false;
        }
        ImGui::EndChild();
    }

    // Returns true when the row was right-clicked.
    bool DrawRow(const Row& row, const Columns& columns) {
        const LogEntry& e = m_Entries[row.Latest];
        const uint64_t id = m_Entries[row.Index].Seq;
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        const float right = pos.x + ImGui::GetContentRegionAvail().x;
        const bool selected = IsSelected(e);

        ImGui::PushID(static_cast<int>(id));
        // On press, not release: in a full list that is being logged to, the rows move under the mouse.
        if (ImGui::Selectable("##row", selected, ImGuiSelectableFlags_SelectOnClick, ImVec2(0.0f, columns.Height)) &&
            ImGui::GetMouseClickedCount(ImGuiMouseButton_Left) < 2) {   // a double click leaves it open
            if (selected) m_Selected.reset();
            else          Select(e);
        }
        ImGui::PopID();
        const bool rightClicked = ImGui::IsItemClicked(ImGuiMouseButton_Right);
        if (rightClicked) m_MenuEntry = e;
        if (ImGui::BeginItemTooltip()) {
            const std::string where = Location(e);
            ImGui::TextDisabled("%s  %s  %s  %s", TimeText(e).c_str(), e.Source.c_str(),
                                kLevelNames[static_cast<int>(e.Level)], where.c_str());
            ImGui::PushTextWrapPos(ImGui::GetFontSize() * 40.0f);
            ImGui::TextUnformatted(e.Message.c_str());
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        }

        // Drawn over the Selectable: as its label, "##" in a message would cut the text.
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const ImGuiStyle& style = ImGui::GetStyle();
        const float line = ImGui::GetTextLineHeight();
        const float textY = pos.y + style.FramePadding.y;
        const bool  problem = e.Level >= LogLevel::Warn;
        const ImU32 quiet = ImGui::GetColorU32(ImGuiCol_TextDisabled);
        const ImU32 color = problem ? ImGui::GetColorU32(LevelColor(e.Level)) : ImGui::GetColorU32(ImGuiCol_Text);

        static constexpr int kIcon[] = { 0, 0, 1, 2, 3, 3 };   // by LogLevel
        if (const Ref<TextureAsset>& icon = m_Ctx->LogIcons[kIcon[static_cast<int>(e.Level)]];
            icon && icon->IsValid()) {
            const ImVec2 at(pos.x + style.FramePadding.x, textY);
            draw->AddImage(static_cast<ImTextureID>(icon->GetGpuTexture()->GetNativeHandle()), at,
                           ImVec2(at.x + line, at.y + line), ImVec2(0, 0), ImVec2(1, 1), problem ? color : quiet);
        }
        // From the right: the time, then the count. A narrow panel drops them rather than overprint.
        const float messageX = pos.x + columns.Message;
        float end = right - style.FramePadding.x;
        const float keep = messageX + line * 6.0f;   // the least the message is given
        if (const std::string time = TimeText(e);
            m_Timestamps && end - ImGui::CalcTextSize(time.c_str()).x > keep) {
            end -= ImGui::CalcTextSize(time.c_str()).x;
            draw->AddText(ImVec2(end, textY), quiet, time.c_str());
            end -= style.ItemSpacing.x * 2.0f;
        }
        const std::string badge = "\xC3\x97" + std::to_string(row.Count);   // U+00D7 multiplication sign
        const float pad = style.FramePadding.x;
        const float badgeWidth = ImGui::CalcTextSize(badge.c_str()).x + pad * 2.0f;
        if (row.Count > 1 && end - badgeWidth > keep) {
            end -= badgeWidth;
            draw->AddRectFilled(ImVec2(end, textY), ImVec2(end + badgeWidth, textY + line),
                                ImGui::GetColorU32(ImGuiCol_FrameBgActive, 1.0f), 4.0f);
            draw->AddText(ImVec2(end + pad, textY), ImGui::GetColorU32(ImGuiCol_Text), badge.c_str());
            end -= style.ItemSpacing.x * 2.0f;
        }

        ImGui::PushStyleColor(ImGuiCol_Text, quiet);
        ImGui::RenderTextEllipsis(draw, ImVec2(pos.x + columns.Source, textY), ImVec2(end, textY + line), end,
                                  e.Source.c_str(), nullptr, nullptr);
        ImGui::PopStyleColor();

        if (end > messageX) {
            const std::string text = RowText(e);
            ImGui::PushStyleColor(ImGuiCol_Text, color);
            ImGui::RenderTextEllipsis(draw, ImVec2(messageX, textY), ImVec2(end, textY + line), end,
                                      text.c_str(), text.c_str() + text.size(), nullptr);
            ImGui::PopStyleColor();
        }

        const float bottom = pos.y + columns.Height;
        draw->AddRectFilled(ImVec2(pos.x, bottom - 1.0f), ImVec2(right, bottom), ImGui::GetColorU32(ImGuiCol_Separator));
        return rightClicked;
    }

    // ---- Details -------------------------------------------------------
    // The row that holds the clicked entry: collapsed, one with what RebuildRows merges on.
    bool IsSelected(const LogEntry& e) const {
        if (!m_Selected) return false;
        if (e.Seq == m_Selected->Seq) return true;
        return m_Collapse && e.Source != "Console" && e.Level == m_Selected->Level &&
               e.Source == m_Selected->Source && e.Message == m_Selected->Message;
    }

    // Keeps a copy: the entry may be dropped from the list while it is shown.
    void Select(const LogEntry& e) {
        m_Selected = e;
        m_Details = e.Message;
        if (!e.File.empty()) m_Details += "\n\n" + Location(e);
    }

    void DrawDetails(float height) {
        if (ImGui::BeginChild("##details", ImVec2(0.0f, height))) {
            const LogEntry& e = *m_Selected;
            ImGui::Separator();
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("%s  %s  %s", kLevelNames[static_cast<int>(e.Level)], e.Source.c_str(), TimeText(e).c_str());
            NextItem(ButtonWidth("Close"));   // wraps in a narrow panel instead of being cut off
            const float room = ImGui::GetContentRegionAvail().x - ButtonWidth("Close");
            if (room > 0.0f) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + room);
            const bool close = ImGui::Button("Close");

            // Read-only, but the text can be selected and copied.
            ImGui::PushID(static_cast<int>(e.Seq));
            ImGui::InputTextMultiline("##text", &m_Details, ImVec2(-FLT_MIN, -FLT_MIN),
                                      ImGuiInputTextFlags_ReadOnly | ImGuiInputTextFlags_WordWrap);
            ImGui::PopID();
            m_Ctx->ConsoleInputActive |= ImGui::IsItemActive();
            if (close) m_Selected.reset();
        }
        ImGui::EndChild();
    }

    void DrawRowMenu() {
        if (!ImGui::BeginPopup("##rowmenu")) return;
        if (ImGui::MenuItem("Copy line")) ImGui::SetClipboardText(CopyText(m_MenuEntry).c_str());
        if (ImGui::MenuItem("Copy all visible")) {
            std::string all;
            for (const Row& row : m_Rows) all += CopyText(m_Entries[row.Latest]) + "\n";
            ImGui::SetClipboardText(all.c_str());
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Only this source")) {
            for (auto& [name, show] : m_Sources) show = name == m_MenuEntry.Source;
            m_Dirty = true;
        }
        if (ImGui::MenuItem("Hide this source")) {
            m_Sources[m_MenuEntry.Source] = false;
            m_Dirty = true;
        }
        ImGui::EndPopup();
    }

    // ---- Input line ----------------------------------------------------
    void DrawInput() {
        ImGui::SetNextItemWidth(-FLT_MIN);
        const ImGuiInputTextFlags flags = ImGuiInputTextFlags_EnterReturnsTrue |
                                          ImGuiInputTextFlags_CallbackCompletion |
                                          ImGuiInputTextFlags_CallbackHistory;
        const bool entered = ImGui::InputTextWithHint("##input", "Type a command, or help", m_Input, IM_ARRAYSIZE(m_Input), flags,
                [](ImGuiInputTextCallbackData* data) {
                    auto* self = static_cast<ConsolePanel*>(data->UserData);
                    if (data->EventFlag == ImGuiInputTextFlags_CallbackHistory) self->WalkHistory(data);
                    else                                                        self->CompleteCommand(data);
                    return 0;
                }, this);
        m_Ctx->ConsoleInputActive |= ImGui::IsItemActive();
        if (entered) {
            const std::string line = m_Input;
            m_Input[0] = '\0';
            Submit(line);
            ImGui::SetKeyboardFocusHere(-1);   // keep typing after Enter
        }
    }

    void Submit(const std::string& line) {
        if (line.find_first_not_of(" \t") == std::string::npos) return;
        m_History.Add(line);
        m_HistoryPos = m_History.Get().size();

        Reveal(LogLevel::Info);
        LogBuffer::Get().Push(LogLevel::Info, "Console", "> " + line);
        const Console::ExecResult result = Console::Execute(line);
        if (result == Console::ExecResult::Failed) Reveal(LogLevel::Error);
        if (result == Console::ExecResult::Unknown) {
            Reveal(LogLevel::Warn);
            const Console::Args args = Console::Tokenize(line);
            LogBuffer::Get().Push(LogLevel::Warn, "Console",
                "Unknown command '" + (args.empty() ? line : args[0]) + "'. Type help.");
        }
    }

    void WalkHistory(ImGuiInputTextCallbackData* data) {
        const auto& lines = m_History.Get();
        const size_t old = m_HistoryPos;
        if (data->EventKey == ImGuiKey_UpArrow && m_HistoryPos > 0) --m_HistoryPos;
        if (data->EventKey == ImGuiKey_DownArrow && m_HistoryPos < lines.size()) ++m_HistoryPos;
        if (m_HistoryPos == old) return;
        data->DeleteChars(0, data->BufTextLen);
        if (m_HistoryPos < lines.size()) data->InsertChars(0, lines[m_HistoryPos].c_str());
    }

    // Completes the first word only; arguments belong to the command.
    void CompleteCommand(ImGuiInputTextCallbackData* data) {
        const std::string_view text(data->Buf, data->BufTextLen);
        const size_t start = std::min(text.find_first_not_of(' '), text.size());
        const size_t end   = std::min(text.find(' ', start), text.size());
        const size_t cursor = static_cast<size_t>(data->CursorPos);
        if (cursor < start || cursor > end) return;

        const std::vector<std::string> matches = Console::Complete(text.substr(start, cursor - start));
        if (matches.size() == 1) {
            data->DeleteChars(static_cast<int>(start), static_cast<int>(end - start));
            data->InsertChars(static_cast<int>(start), (matches[0] + " ").c_str());
        } else if (matches.size() > 1) {
            std::string list;
            for (const std::string& name : matches) list += name + "  ";
            LogBuffer::Get().Push(LogLevel::Info, "Console", list);
        }
    }

    Ref<EditorContext> m_Ctx;
    ScopedSubscription m_ShowSub;
    bool m_FocusRequested = false;

    // Own copy of the log, so Clear and the cap don't affect other readers.
    std::deque<LogEntry>     m_Entries;
    std::vector<LogEntry>    m_Incoming;   // reused each poll
    uint64_t                 m_LastSeq = 0;
    std::array<int, kLevels> m_LevelCounts{};
    std::vector<Row>         m_Rows;       // what passes the filters
    bool                     m_Dirty = true;
    bool                     m_ScrollToEnd = false;

    // Unseen counts for the tab title; only grow while the tab is not visible.
    bool m_Visible        = false;
    int  m_UnseenWarnings = 0;
    int  m_UnseenErrors   = 0;

    // Filters + view options
    std::array<bool, kLevels>   m_ShowLevel{ true, true, true, true, true };
    std::map<std::string, bool> m_Sources;   // every logger name seen → shown
    ImGuiTextFilter             m_Search;
    bool m_Collapse   = false;
    bool m_Timestamps = true;
    bool m_AutoScroll = true;
    LogEntry m_MenuEntry;

    // Rows and details
    std::optional<LogEntry> m_Selected;        // the clicked entry
    std::string             m_Details;         // its full text and file:line
    float                   m_RowsHeight = 0.0f;
    bool                    m_AtBottom = true;
    int                     m_Reveal = -1;     // row to keep in view on the next frame

    // Input line
    ConsoleHistory m_History;
    size_t         m_HistoryPos = 0;         // == size: not browsing
    char           m_Input[1024] = {};
};
