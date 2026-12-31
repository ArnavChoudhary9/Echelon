#pragma once

#include "Logger/LogBuffer.hpp"

#include <string>
#include <vector>

/** @brief Log lines after @p since that contain @p part. */
inline int CountLogged(uint64_t since, const std::string& part) {
    std::vector<Echelon::LogEntry> entries;
    Echelon::LogBuffer::Get().ReadSince(since, entries);
    int count = 0;
    for (const Echelon::LogEntry& entry : entries)
        if (entry.Message.find(part) != std::string::npos) ++count;
    return count;
}
