#pragma once

/**
 * @file MaterialEdits.hpp
 * @brief Which materials the Inspector changed, how they are saved, and what Stop takes back.
 */

#include "MaterialSavePath.hpp"

#include "Echelon/Asset/Importers/Material/MaterialImporter.hpp"
#include "Echelon/Asset/Material/Material.hpp"
#include "Echelon/Core/FileUtils.hpp"

#include <functional>
#include <string>
#include <vector>

/** @brief Run @p write for the file @p path unless that is outside the project. Empty, or why it failed. */
inline std::string WriteInProject(const Echelon::fs::path& path, const std::function<bool()>& write) {
    const auto project = Echelon::Project::GetActive();
    if (const auto outside = project ? project->UnconfirmedTarget(path) : Echelon::fs::path{}; !outside.empty())
        return "Not written: " + outside.string() + " is outside the project.";
    return write() ? std::string() : "Couldn't write " + path.string();
}

class MaterialEdits {
public:
    struct Entry {
        Echelon::Ref<Echelon::Material> Live;         // held, so the edits outlive the entity that showed it
        Echelon::UUID                   Handle;
        std::string                     Source;
        Echelon::Ref<Echelon::Material> BeforePlay;   // set once it is edited during Play

        /** @brief What a save or a recovery copy takes: never values from Play. */
        const Echelon::Ref<Echelon::Material>& Kept() const { return BeforePlay ? BeforePlay : Live; }
    };

    static Echelon::Ref<Echelon::Material> Copy(const Echelon::Ref<Echelon::Material>& material) {
        auto copy = Echelon::CreateRef<Echelon::Material>();
        copy->ReloadFrom(material);
        return copy;
    }

    /** @brief Note that @p material changed. @p beforePlay: its copy from before the change, during Play only. */
    Entry& Edited(const Echelon::Ref<Echelon::Material>& material, const Echelon::UUID& handle,
                  const std::string& source, const Echelon::Ref<Echelon::Material>& beforePlay = nullptr) {
        Entry* entry = nullptr;
        for (Entry& e : m_Entries)
            if (e.Live == material) entry = &e;
        if (!entry) entry = &m_Entries.emplace_back(Entry{ material, handle, source, nullptr });
        if (beforePlay && !entry->BeforePlay) entry->BeforePlay = beforePlay;
        material->Unsaved = true;
        return *entry;
    }

    /** @brief Before a script changes @p material: keep what it was, once, for Stop, saves and recovery. */
    void BeforeScriptWrite(const Echelon::Ref<Echelon::Material>& material, const Echelon::UUID& handle,
                           const std::string& source) {
        for (const Entry& e : m_Entries)
            if (e.Live == material && e.BeforePlay) return;
        Edited(material, handle, source, Copy(material));
    }

    const std::vector<Entry>& All() const { return m_Entries; }

    /** @brief File names of the materials with unsaved changes, comma separated. */
    std::string Unsaved() const {
        std::string names;
        for (const Entry& e : m_Entries)
            if (e.Kept()->Unsaved)
                names += (names.empty() ? "" : ", ") + Echelon::fs::path(e.Source).filename().string();
        return names;
    }

    /** @brief Write one material to its file; on failure @p error says why and it stays unsaved. */
    static bool Save(Entry& entry, std::string& error) {
        using namespace Echelon;
        const Ref<Material>& material = entry.Kept();
        const fs::path path = MaterialSavePath(entry.Handle, entry.Source);
        if (path.empty()) {
            error = "The material " + entry.Source + " was not saved: its file is not in the project's Assets folder.";
            return false;
        }
        bool mine = material->IsForSelectedRenderer();
        if (mine && HashFile(path) != material->OnDisk) {   // another program may have given it to another renderer
            const auto disk = MaterialImporter().Import(ImportContext(path)).GetAs<Material>();
            mine = !disk || disk->IsForSelectedRenderer();
        }
        if (!mine) {
            error = "The material was not saved: " + path.string() + " belongs to another renderer.";
            return false;
        }
        if (!KeepUnknownVersion(path, material->OnDisk) || !SaveMaterial(material, path)) {
            error = "The material was not saved. Couldn't write " + path.string();
            return false;
        }
        material->OnDisk  = HashFile(path);
        material->Unsaved = false;
        entry.Live->OnDisk = material->OnDisk;
        return true;
    }

    bool SaveAll(std::string& error) {
        bool ok = true;
        for (Entry& e : m_Entries)
            if (e.Kept()->Unsaved && !Save(e, error)) ok = false;
        return ok;
    }

    /** @brief Stop: take back the changes made during Play. */
    void EndPlay() {
        for (Entry& e : m_Entries) {
            if (!e.BeforePlay) continue;
            e.Live->ReloadFrom(e.BeforePlay);
            e.BeforePlay.reset();
            // With nothing to keep, the file may have changed meanwhile.
            if (!e.Live->Unsaved) Echelon::AssetManager::Get().ReloadAsset(e.Handle);
        }
    }

private:
    std::vector<Entry> m_Entries;
};

/** @brief After the u_Emissive map was set or cleared: the shader needs the flag and a non-black colour too. */
inline void ApplyEmissiveMap(Echelon::Material& material) {
    using Echelon::MaterialParam;
    const std::string& map = material.Textures["u_Emissive"];
    const MaterialParam* colour = material.Resolve("Emissive");
    const auto is = [colour](float v) {
        return colour && colour->Data[0] == v && colour->Data[1] == v && colour->Data[2] == v;
    };
    if (!map.empty() && !Echelon::AssetManager::Get().GetHandle(map, false).IsNull()) {
        if (!colour || is(0.0f)) {
            material.Params["Emissive"] = MaterialParam::Make(glm::vec4(1.0f, 1.0f, 1.0f, 0.0f));
            material.AutoEmissive = true;
        }
        material.Params["UseEmissiveMap"] = MaterialParam::Make(1.0f);
    } else if (material.Params.erase("UseEmissiveMap") && material.AutoEmissive && is(1.0f)) {
        material.Params.erase("Emissive");   // a missing map reads as white: the whole surface would glow
        material.AutoEmissive = false;
    }
    material.Invalidate();
}
