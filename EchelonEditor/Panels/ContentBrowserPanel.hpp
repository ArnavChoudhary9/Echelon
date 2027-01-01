#pragma once

#include "Echelon/Platform/InputActions.hpp"
#include "Echelon/ImGui/Panel.hpp"
#include "EditorContext.hpp"
#include "ImageThumbnails.hpp"
#include "PreviewCache.hpp"
#include "MaterialPreviews.hpp"

#include "Echelon/Asset/AssetManager.hpp"
#include "Echelon/Console/Console.hpp"
#include "Echelon/Renderer/RendererService.hpp"   // GetProblem()
#include "Echelon/Asset/Material/Material.hpp"
#include "Echelon/Asset/Material/MaterialTemplate.hpp"
#include "Echelon/Core/FileUtils.hpp"
#include "Echelon/Asset/Importers/Material/MaterialImporter.hpp"          // SaveMaterial
#include "../MaterialEdits.hpp"   // WriteInProject
#include "../ScriptFiles.hpp"
#include "Echelon/Asset/Importers/Material/MaterialTemplateImporter.hpp"  // SaveMaterialTemplate
#include "Theme.hpp"

#include <filesystem>
#include <vector>
#include <string>
#include <algorithm>
#include <cmath>
#include <unordered_set>
#include <utility>

namespace fs = std::filesystem;

class ContentBrowserPanel : public Panel {
public:
    explicit ContentBrowserPanel(Ref<EditorContext> ctx)
        : Panel("Content Browser"), m_Ctx(std::move(ctx))
    {
        m_Closable = false;   // essential panel — no close [x]
        auto project = Application::Get().GetProject();
        m_RootPath    = project ? project->GetRootDirectory() : fs::current_path();
        m_CurrentPath = m_RootPath;
    }

    void OnImGUIRender() override {
        ImGui::PushStyleColor(ImGuiCol_WindowBg, g_Theme.Well);
        Panel::OnImGUIRender();
        ImGui::PopStyleColor();
    }

protected:
    void OnDraw() override {
        m_Thumbnails.Update();
        m_Ctx->ContentBrowserDockId = ImGui::GetWindowDockID();
        m_MaterialPreviews.Update();
        DrawNavBar();
        ImGui::Separator();
        DrawBreadcrumb();
        ImGui::Separator();
        DrawContents();
    }

private:
    // ---- Nav bar -------------------------------------------------------
    void DrawNavBar() {
        const bool canBack    = !m_BackStack.empty();
        const bool canForward = !m_ForwardStack.empty();
        const bool canUp      = (m_CurrentPath != m_RootPath && m_CurrentPath.has_parent_path());

        if (!canBack) ImGui::BeginDisabled();
        if (ImGui::ArrowButton("##cbback", ImGuiDir_Left)) NavigateBack();
        if (!canBack) ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("Back");

        ImGui::SameLine();

        if (!canForward) ImGui::BeginDisabled();
        if (ImGui::ArrowButton("##cbfwd", ImGuiDir_Right)) NavigateForward();
        if (!canForward) ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("Forward");

        ImGui::SameLine();

        if (!canUp) ImGui::BeginDisabled();
        if (ImGui::Button("  ^  ")) NavigateTo(m_CurrentPath.parent_path());
        if (!canUp) ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("Up");

        // ---- Create new assets in the current folder -----------------------
        ImGui::SameLine();
        if (ImGui::Button("+ New")) ImGui::OpenPopup("##cbnew");
        if (ImGui::BeginPopup("##cbnew")) {
            if (ImGui::MenuItem("Material"))          CreateMaterial();
            if (ImGui::MenuItem("Material Template")) CreateMaterialTemplate();
            if (ImGui::MenuItem("Script"))            NewScript();
            ImGui::EndPopup();
        }
    }

    // ---- Asset creation ------------------------------------------------
    fs::path UniquePath(const std::string& stem, const std::string& ext) const {
        fs::path p = m_CurrentPath / (stem + ext);
        for (int i = 1; fs::exists(p); ++i)
            p = m_CurrentPath / (stem + std::to_string(i) + ext);
        return p;
    }

    // A new material: a copy of the renderer's default one.
    void CreateMaterial() {
        if (auto mat = DefaultMaterialFor("material")) {
            const fs::path path = UniquePath("NewMaterial", ".ehmaterial");
            if (const auto error = WriteInProject(path, [&] { return Echelon::SaveMaterial(mat, path); }); !error.empty())
                Report(error);
        }
    }

    // A new material template: a copy of the default material's template as a starting point.
    void CreateMaterialTemplate() {
        auto mat = DefaultMaterialFor("material template");
        if (!mat) return;
        if (auto tmpl = mat->GetTemplate()) {
            const fs::path path = UniquePath("NewMaterialTemplate", ".ehmaterialtype");
            if (const auto error = WriteInProject(path, [&] { return Echelon::SaveMaterialTemplate(tmpl, path); }); !error.empty())
                Report(error);
        } else
            Report("No material template was created: the default material's template '"
                   + mat->TemplateSource + "' could not be loaded.");
    }

    void NewScript() {
        fs::path created;
        if (const auto error = CreateScript(created); !error.empty())
            Report(error);
        else   // Assets/Scripts, spelled as browsing there would
            NavigateTo(m_RootPath / "Assets" / "Scripts");
    }

    Ref<Echelon::Material> DefaultMaterialFor(const std::string& what) {
        const std::string& problem = Echelon::Renderer::Get().GetProblem();
        auto mat = problem.empty() ? Echelon::AssetManager::LoadDefaultMaterial() : nullptr;
        if (!mat)
            Report("No " + what + " was created: " + (problem.empty()
                ? std::string("the renderer has no default material (Templates/DefaultMaterial.ehmaterial).")
                : "no renderer is loaded."));
        return mat;
    }

    void Report(const std::string& error) {
        Echelon::Console::Print(Echelon::LogLevel::Error, error);
        PublishEvent(ShowConsoleEvent{});
    }

    // ---- Breadcrumb ----------------------------------------------------
    void DrawBreadcrumb() {
        const fs::path name = m_RootPath.has_filename() ? m_RootPath.filename() : m_RootPath;   // "/" has none
        if (ImGui::SmallButton((name.string() + "##root").c_str()))
            NavigateTo(m_RootPath);

        fs::path rel;
        try { rel = m_CurrentPath.lexically_relative(m_RootPath); }   // by name: resolving a link would add ".."
        catch (...) {}

        fs::path accumulated = m_RootPath;
        for (const auto& part : rel) {
            const std::string seg = part.string();
            if (seg == ".") continue;
            accumulated /= part;
            ImGui::SameLine(0.0f, 2.0f);
            ImGui::TextUnformatted("/");
            ImGui::SameLine(0.0f, 2.0f);
            const fs::path target = accumulated;
            // Key the button on the full accumulated path so two identically-named
            // ancestors (e.g. A/B/A) don't collide on the same ImGui ID.
            ImGui::PushID(accumulated.string().c_str());
            if (ImGui::SmallButton(seg.c_str()))
                NavigateTo(target);
            ImGui::PopID();
        }
    }

    // ---- Grid contents -------------------------------------------------
    void DrawContents() {
        const float iconSz   = g_Theme.GridIcon;
        const float colW     = iconSz + g_Theme.GridGutter;  // fixed column width inc. gutters
        const float panelW   = ImGui::GetContentRegionAvail().x;
        const int   cols     = std::max(1, static_cast<int>(panelW / colW));

        using Entry = std::pair<fs::directory_entry, bool>;
        std::vector<Entry> entries;
        std::unordered_set<std::string> seen;
        try {
            for (const auto& e : fs::directory_iterator(m_CurrentPath)) {
                // Hide asset sidecar metadata and what a crashed save left — implementation details.
                if (e.path().extension() == ".meta" ||
                    e.path().extension() == Echelon::kTempFileExtension) continue;
                const std::string ps = e.path().string();
                if (!seen.insert(ps).second) continue;
                entries.push_back({ e, e.is_directory() });
            }
        } catch (...) {}

        std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
            if (a.second != b.second) return a.second > b.second;
            return a.first.path().filename() < b.first.path().filename();
        });

        // Zero-padding table so GetColumnWidth() == colW, giving full centering control.
        ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(0.0f, g_Theme.GridRow));
        if (ImGui::BeginTable("##cbgrid", cols,
                ImGuiTableFlags_SizingFixedSame | ImGuiTableFlags_NoHostExtendX)) {
            // Force each column to exactly colW.
            for (int c = 0; c < cols; ++c)
                ImGui::TableSetupColumn(nullptr, ImGuiTableColumnFlags_WidthFixed, colW);

            for (auto& [entry, isDir] : entries) {
                ImGui::TableNextColumn();
                DrawEntry(entry, isDir, iconSz, colW);
            }
            ImGui::EndTable();
        }
        ImGui::PopStyleVar();
    }

    void DrawEntry(const fs::directory_entry& entry, bool isDir,
                   float iconSz, float colW) {
        const std::string name = entry.path().filename().string();
        const std::string ext  = entry.path().extension().string();

        ImGui::PushID(name.c_str());

        // ---- Icon button (centered in column) --------------------------
        const float startX  = ImGui::GetCursorPosX();
        const float iconOffX = (colW - iconSz) * 0.5f;
        ImGui::SetCursorPosX(startX + iconOffX);

        const FileKind kind = isDir ? FileKind::Folder : FileKindOf(ext);
        const Ref<TextureAsset>& icon = !m_Ctx->ClassicIcons ? m_Ctx->FileIcons[static_cast<size_t>(kind)]
                                      : isDir ? m_Ctx->DirIcon : m_Ctx->FileIcon;

        ImGui::PushStyleColor(ImGuiCol_Button,        ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, g_Theme.FileHovered);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive,  g_Theme.FileActive);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, 0.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);

        const Preview preview = !isDir && ImGui::IsRectVisible(ImVec2(iconSz, iconSz)) ? PreviewOf(entry, kind) : Preview{};
        if (preview.Picture) {
            ImGui::Button("##icon", ImVec2(iconSz, iconSz));
            DrawPreview(preview);
        } else if (icon && icon->IsValid()) {
            ImGui::ImageButton("##icon",
                static_cast<ImTextureID>(icon->GetGpuTexture()->GetNativeHandle()),
                ImVec2(iconSz, iconSz));
        } else {
            ImGui::PushStyleColor(ImGuiCol_Button,
                isDir ? ImVec4(0.85f, 0.70f, 0.25f, 1.0f) : ImVec4(0.45f, 0.45f, 0.48f, 1.0f));
            ImGui::Button("##icon", ImVec2(iconSz, iconSz));
            ImGui::PopStyleColor();
        }

        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor(3);

        if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
            ImGui::SetTooltip("%s\n%s", name.c_str(), Info(kind).Label);

        // The old file icon is the same for all: overlay the type at its bottom (uses last-item rect).
        if (!isDir && m_Ctx->ClassicIcons && !preview.Picture) {
            const char* type = ExtLabel(ext);
            const ImVec2 tsz = ImGui::CalcTextSize(type);
            const ImVec2 rMin = ImGui::GetItemRectMin();
            const ImVec2 pos(rMin.x + (iconSz - tsz.x) * 0.5f,
                             rMin.y + iconSz * 0.68f);
            ImGui::GetWindowDrawList()->AddRectFilled(
                ImVec2(pos.x - 4.0f, pos.y - 2.0f),
                ImVec2(pos.x + tsz.x + 4.0f, pos.y + tsz.y + 2.0f),
                IM_COL32(0, 0, 0, 172), 3.0f);
            ImGui::GetWindowDrawList()->AddText(pos, IM_COL32(255, 255, 255, 230), type);
        }

        // Drag source: scenes, meshes, materials, and images can be dragged onto targets.
        if (!isDir) {
            const bool isImg = (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".tga");
            const bool isScript = kind == FileKind::Script;
            const bool draggable = (ext == ".ehscene" || ext == ".obj" || ext == ".ehmaterial" || isImg || isScript);
            if (draggable && ImGui::BeginDragDropSource()) {
                const std::string rel = RelativePath(entry.path());
                const void* data      = rel.c_str();
                const int   sz        = static_cast<int>(rel.size() + 1);

                if      (ext == ".ehscene")    ImGui::SetDragDropPayload("DND_SCENE",    data, sz);
                else if (ext == ".ehmaterial") ImGui::SetDragDropPayload("DND_MATERIAL", data, sz);
                else if (isImg)                ImGui::SetDragDropPayload("DND_IMAGE",    data, sz);
                else if (isScript)             ImGui::SetDragDropPayload("DND_SCRIPT",   data, sz);
                else                           ImGui::SetDragDropPayload("DND_MESH",     data, sz);

                ImGui::TextUnformatted(name.c_str());
                ImGui::EndDragDropSource();
            }
        }

        // Double-click a folder to enter it.
        if (isDir && ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
            NavigateTo(entry.path());
        if (kind == FileKind::Script && ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
            if (const auto error = OpenScript(entry.path()); !error.empty()) Report(error);
        if (ext == ".ehinput" && ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
            if (const auto project = Echelon::Project::GetActive()) {   // the only one that is read
                std::error_code ec;
                if (fs::equivalent(entry.path(), project->GetAssetsDirectory() / Echelon::kInputFile, ec))
                    PublishEvent(ShowInputEvent{});
            }

        // ---- Filename label (centered, default font to avoid overload) --
        const std::string display = FitName(name, colW - ImGui::GetStyle().ItemInnerSpacing.x);
        const ImVec2 textSz = ImGui::CalcTextSize(display.c_str());
        ImGui::SetCursorPosX(startX + std::max(0.0f, (colW - textSz.x) * 0.5f));
        ImGui::TextUnformatted(display.c_str());

        if (ImGui::IsItemHovered() && display != name)
            ImGui::SetTooltip("%s", name.c_str());

        ImGui::PopID();
    }

    // Classic cuts at 15 characters, the others where the column ends.
    static std::string FitName(const std::string& name, float width) {
        if (g_Theme.Classic) return name.size() > 15 ? name.substr(0, 14) + ".." : name;
        if (ImGui::CalcTextSize(name.c_str()).x <= width) return name;
        size_t end = name.size();
        do {
            do --end; while (end > 1 && (name[end] & 0xC0) == 0x80);   // not inside a UTF-8 character
        } while (end > 1 && ImGui::CalcTextSize((name.substr(0, end) + "...").c_str()).x > width);
        return name.substr(0, end) + "...";
    }

    // ---- Previews ------------------------------------------------------
    struct Preview {
        Ref<Texture> Picture;          // null: show the icon
        bool         Ball = false;     // a sphere that fills the picture, bottom row first
    };

    // What a file on screen looks like, if that can be shown.
    Preview PreviewOf(const fs::directory_entry& entry, FileKind kind) {
        const PreviewStamp stamp = PreviewStamp::Of(entry);
        if (stamp == PreviewStamp{}) return {};
        if (kind == FileKind::Image) return { m_Thumbnails.Get(entry.path(), stamp) };

        if (kind == FileKind::Material) return { m_MaterialPreviews.Get(entry.path(), stamp), true };
        return {};
    }

    // Over the last item, keeping the picture's aspect.
    static void DrawPreview(const Preview& preview) {
        const ImVec2 min = ImGui::GetItemRectMin(), size = ImGui::GetItemRectSize();
        const ImVec2 centre(min.x + size.x * 0.5f, min.y + size.y * 0.5f);
        const auto   id  = static_cast<ImTextureID>(preview.Picture->GetNativeHandle());
        ImDrawList*  draw = ImGui::GetWindowDrawList();
        const float  half = size.x * 0.44f;   // the icons have the same margin
        if (preview.Ball) {
            // Cut out along the sphere's edge, so the background of the picture never shows.
            draw->AddImageRounded(id, ImVec2(centre.x - half, centre.y - half), ImVec2(centre.x + half, centre.y + half),
                                  ImVec2(0, 1), ImVec2(1, 0), IM_COL32_WHITE, half);
            return;
        }
        const float w = static_cast<float>(preview.Picture->GetWidth()), h = static_cast<float>(preview.Picture->GetHeight());
        const float scale = half / std::max(w, h);
        const ImVec2 a(std::round(centre.x - w * scale), std::round(centre.y - h * scale));
        const ImVec2 b(std::round(centre.x + w * scale), std::round(centre.y + h * scale));
        draw->AddImageRounded(id, a, b, ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, std::min(size.x * 0.04f, std::min(b.x - a.x, b.y - a.y) * 0.5f));
    }

    // ---- Navigation ----------------------------------------------------
    void NavigateTo(const fs::path& path) {
        if (path == m_CurrentPath) return;
        m_BackStack.push_back(m_CurrentPath);
        m_ForwardStack.clear();
        m_CurrentPath = path;
    }

    void NavigateBack() {
        if (m_BackStack.empty()) return;
        m_ForwardStack.push_back(m_CurrentPath);
        m_CurrentPath = m_BackStack.back();
        m_BackStack.pop_back();
    }

    void NavigateForward() {
        if (m_ForwardStack.empty()) return;
        m_BackStack.push_back(m_CurrentPath);
        m_CurrentPath = m_ForwardStack.back();
        m_ForwardStack.pop_back();
    }

    // ---- Helpers -------------------------------------------------------
    // Returns the project-relative path that the asset resolver expects.
    // Strips a leading "Assets/" component when that sub-directory exists,
    // because the resolver uses Assets/ as its base (e.g. "Meshes/Monkey.obj").
    std::string RelativePath(const fs::path& absPath) const {
        try {
            const fs::path assetsDir = m_RootPath / "Assets";
            if (fs::is_directory(assetsDir)) {
                const fs::path rel = absPath.lexically_relative(assetsDir);   // keeps links: a linked Scenes/ stays in the project
                // rel starts with ".." when absPath is NOT under assetsDir
                if (rel.begin() != rel.end() && rel.begin()->string() != "..")
                    return rel.string();
            }
            return absPath.lexically_relative(m_RootPath).string();
        } catch (...) { return absPath.string(); }
    }

    static const char* ExtLabel(const std::string& ext) {
        if (ext == ".ehmaterial")     return "MAT";
        if (ext == ".ehmaterialtype") return "MATT";
        if (ext == ".ehpipeline") return "PIPE";
        if (ext == ".ehscene")    return "SCN";
        if (ext == ".slang")      return "SLNG";
        if (ext == ".glsl")       return "GLSL";
        if (ext == ".hlsl")       return "HLSL";
        if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".tga") return "IMG";
        if (ext == ".obj") return "MESH";
        if (ext == ".as")  return "AS";
        if (ext == ".ttf" || ext == ".otf") return "FONT";
        return "FILE";
    }

    MaterialPreviews      m_MaterialPreviews;
    Ref<EditorContext>    m_Ctx;
    fs::path              m_RootPath;
    fs::path              m_CurrentPath;
    std::vector<fs::path> m_BackStack;
    std::vector<fs::path> m_ForwardStack;
    ImageThumbnails       m_Thumbnails;
};
