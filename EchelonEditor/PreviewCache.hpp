#pragma once

/**
 * @file PreviewCache.hpp
 * @brief The Content Browser's preview pictures by file: what was made from which state of the file.
 */

#include "Echelon/Core/Base.hpp"
#include "Echelon/GraphicsAPI/Texture.hpp"

#include <algorithm>
#include <cstdint>
#include <string>
#include <unordered_map>

/** @brief The state of a file a preview was made from; a different one means it is out of date. */
struct PreviewStamp {
    fs::file_time_type Time{};
    uintmax_t          Size  = 0;
    uint64_t           Epoch = 0;   ///< for previews that also depend on other assets

    bool operator==(const PreviewStamp&) const = default;

    /** @brief Of a regular file; a default stamp for anything else (e.g. a pipe, which must never be opened). */
    static PreviewStamp Of(const fs::directory_entry& entry) {
        std::error_code ec;
        if (!entry.is_regular_file(ec)) return {};
        return { entry.last_write_time(ec), entry.file_size(ec) };
    }
};

class PreviewCache {
public:
    /** @param capacity  pictures kept; more only while all of them are in use in one frame */
    explicit PreviewCache(size_t capacity) : m_Capacity(capacity) {}

    /** @brief Call once per frame. Pictures handed out since are safe from eviction: ImGui draws them later. */
    void NextFrame() { ++m_Frame; }

    /**
     * @brief The picture of a file; null if there is none (not made yet, or it could not be made).
     * @param wanted  set when it must be made (again): then call Put(). An outdated picture is still returned.
     */
    Echelon::Ref<Echelon::Texture> Get(const fs::path& file, const PreviewStamp& stamp, bool& wanted) {
        const auto it = m_Entries.find(file.string());
        wanted = it == m_Entries.end() || it->second.Stamp != stamp;
        if (it == m_Entries.end()) return nullptr;
        it->second.LastUsed = m_Frame;
        return it->second.Picture;
    }

    /** @brief Remember a result; null is a failure, which is not asked for again until the file changes. */
    void Put(const fs::path& file, const PreviewStamp& stamp, Echelon::Ref<Echelon::Texture> picture) {
        m_Entries[file.string()] = { stamp, std::move(picture), m_Frame };
        while (m_Entries.size() > m_Capacity) {
            const auto oldest = std::min_element(m_Entries.begin(), m_Entries.end(),
                [](const auto& a, const auto& b) { return a.second.LastUsed < b.second.LastUsed; });
            if (oldest->second.LastUsed + 1 >= m_Frame) break;   // in use: evicting it would only make it again
            m_Entries.erase(oldest);
        }
    }

    size_t Size() const { return m_Entries.size(); }

private:
    struct Entry {
        PreviewStamp                      Stamp;
        Echelon::Ref<Echelon::Texture> Picture;
        uint64_t                       LastUsed = 0;
    };

    std::unordered_map<std::string, Entry> m_Entries;
    size_t   m_Capacity;
    uint64_t m_Frame = 0;
};
