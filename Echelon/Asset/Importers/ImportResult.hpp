#pragma once

/**
 * @file ImportResult.hpp
 * @brief Result of an import attempt: success flag, message, the produced asset, and the files it used.
 */

#include "Core/Base.hpp"
#include "Asset/Asset.hpp"

#include <string>
#include <memory>
#include <utility>
#include <vector>

namespace Echelon {

    /** @brief What a file, or its absence, looked like. Another stamp means it is worth importing again. */
    struct FileStamp {
        fs::path           Path;
        fs::file_time_type Time{};
        uintmax_t          Size  = 0;
        fs::file_status    Status;

        static FileStamp Of(const fs::path& path) {
            std::error_code ec;   // a missing file gets the error values
            return { path, fs::last_write_time(path, ec), fs::file_size(path, ec), fs::status(path, ec) };
        }
        bool operator==(const FileStamp&) const = default;
    };

    class ImportResult {
    public:
        ImportResult() = default;

        /** @brief Failure result carrying a diagnostic message. */
        ImportResult(const std::string& message)
            : m_Message(message), m_Success(false) {}

        /** @brief Success result carrying the produced asset (Ref<T> upcasts to Ref<Asset>). */
        ImportResult(const Ref<Asset>& asset)
            : m_Message("Import successful"), m_Success(true), m_Asset(asset) {}

        ImportResult(const ImportResult&) = default;
        ImportResult(ImportResult&&) = default;
        ImportResult& operator=(const ImportResult&) = default;
        ImportResult& operator=(ImportResult&&) = default;

        const std::string& GetMessage() const { return m_Message; }
        bool IsSuccess() const { return m_Success; }

        Ref<Asset> GetAsset() const { return m_Asset; }

        /** @brief The files besides its own that the import read or looked for, as they were before. */
        const std::vector<FileStamp>& GetInputs() const { return m_Inputs; }
        void SetInputs(std::vector<FileStamp> inputs) { m_Inputs = std::move(inputs); }

        template<class T> Ref<T> GetAs() const { return std::dynamic_pointer_cast<T>(m_Asset); }

    private:
        std::string m_Message;
        bool        m_Success = false;
        Ref<Asset>  m_Asset   = nullptr;
        std::vector<FileStamp> m_Inputs;
    };

} // namespace Echelon
