#pragma once

namespace Echelon {

    /** @brief The engine's version; change it only here. */
    inline constexpr const char* kVersion = "0.2.0";

    /**
     * @brief The `Version:` written into saved files; a file without one is from 0.1.0. Not the engine
     *        version, or every release would look like a new format: raise it only when an older
     *        build would misread or lose what a newer one saves.
     */
    inline constexpr int kFileVersion = 1;

    /** @brief Written instead by a scene that has scripts, which 0.1.x would drop on saving. */
    inline constexpr int kSceneFileVersion = 2;
}
