#include "FileDialog.hpp"

#include <nfd.h>

#include <mutex>

namespace Echelon::FileDialog {

    namespace {
        // NFD keeps global backend state (the portal's D-Bus connection), so one
        // dialog at a time, each with its own Init/Quit on the calling thread.
        std::mutex s_Mutex;

        template <typename Fn>
        Result Run(Fn&& call) {
            std::lock_guard lock(s_Mutex);
            Result r;
            if (NFD_Init() != NFD_OKAY) {
                r.Status = DialogStatus::Error;
                r.Error  = NFD_GetError() ? NFD_GetError() : "NFD_Init failed";
                return r;
            }
            nfdu8char_t* out = nullptr;
            switch (call(&out)) {
                case NFD_OKAY:
                    r.Status = DialogStatus::Ok;
                    r.Path   = fs::path(reinterpret_cast<const char8_t*>(out));
                    NFD_FreePathU8(out);
                    break;
                case NFD_CANCEL:
                    r.Status = DialogStatus::Cancelled;
                    break;
                default:
                    r.Status = DialogStatus::Error;
                    r.Error  = NFD_GetError() ? NFD_GetError() : "unknown dialog error";
                    break;
            }
            NFD_Quit();
            return r;
        }

        std::vector<nfdu8filteritem_t> ToNfd(const std::vector<Filter>& filters) {
            std::vector<nfdu8filteritem_t> items;
            items.reserve(filters.size());
            for (const auto& f : filters) items.push_back({ f.Name.c_str(), f.Extensions.c_str() });
            return items;
        }

        // Empty path → nullptr ("let the OS choose").
        std::string U8(const fs::path& p) {
            auto s = p.u8string();
            return std::string(s.begin(), s.end());
        }
        const char* OrNull(const std::string& s) { return s.empty() ? nullptr : s.c_str(); }
    }

    Result PickFolder(const fs::path& defaultPath) {
        const std::string def = U8(defaultPath);
        return Run([&](nfdu8char_t** out) { return NFD_PickFolderU8(out, OrNull(def)); });
    }

    Result OpenFile(const std::vector<Filter>& filters, const fs::path& defaultPath) {
        const auto items = ToNfd(filters);
        const std::string def = U8(defaultPath);
        return Run([&](nfdu8char_t** out) {
            return NFD_OpenDialogU8(out, items.empty() ? nullptr : items.data(),
                                    static_cast<nfdfiltersize_t>(items.size()), OrNull(def));
        });
    }

    Result SaveFile(const std::vector<Filter>& filters, const fs::path& defaultPath,
                    const std::string& defaultName) {
        const auto items = ToNfd(filters);
        const std::string def = U8(defaultPath);
        return Run([&](nfdu8char_t** out) {
            return NFD_SaveDialogU8(out, items.empty() ? nullptr : items.data(),
                                    static_cast<nfdfiltersize_t>(items.size()), OrNull(def),
                                    OrNull(defaultName));
        });
    }

}
