-- ============================================================
-- Echelon Workspace
-- ============================================================

include "Dependencies.lua"

-- ------------------------------------------------------------
-- Default renderer selection
-- ------------------------------------------------------------
-- The engine loads one renderer plugin by default. Which plugin is built,
-- shipped next to the editor, and auto-loaded at runtime is selected here.
-- Override on the command line, e.g.:
--     premake5 gmake2 --renderer=MyRenderer
-- A renderer must live in a top-level folder named after it, with its own
-- premake5.lua whose targetname == the folder name (see Ray/ for the template).
newoption {
    trigger     = "renderer",
    value       = "NAME",
    description = "Default renderer plugin to build + ship (folder & output lib base name)",
    default     = "Ray",
}
defaultRenderer = _OPTIONS["renderer"] or "Ray"

-- ------------------------------------------------------------
-- Graphics backend selection
-- ------------------------------------------------------------
-- One or more backends can be compiled into the same engine binary.
-- Pass a comma-separated list; the FIRST entry becomes the runtime default.
-- Examples:
--     premake5 gmake2                                  → OpenGL only
--     premake5 gmake2 --graphics-backends=Vulkan       → Vulkan only
--     premake5 gmake2 --graphics-backends=OpenGL,Vulkan→ both compiled, OpenGL default
newoption {
    trigger     = "graphics-backends",
    value       = "LIST",
    description = "Comma-separated graphics backends to compile (first = runtime default)",
    default     = "OpenGL",
}

-- Parse comma-separated list into a Lua table; trim surrounding whitespace.
do
    local raw = _OPTIONS["graphics-backends"] or "OpenGL"
    graphicsBackends = {}
    for entry in raw:gmatch("[^,]+") do
        graphicsBackends[#graphicsBackends + 1] = entry:match("^%s*(.-)%s*$")
    end
end
-- Convenience scalar: first entry is the runtime default.
defaultGraphicsBackend = graphicsBackends[1]

-- ------------------------------------------------------------
-- Application project selection
-- ------------------------------------------------------------
-- EchelonEditor is the default app project.  Point --project at any top-level
-- folder that contains a premake5.lua to use it instead.  The folder name must
-- match the project() name declared inside that file (same convention as the
-- existing sub-projects).  Example:
--     premake5 gmake2 --project=MyGame
newoption {
    trigger     = "project",
    value       = "NAME",
    description = "Application project folder to compile (must contain a premake5.lua)",
    default     = "EchelonEditor",
}
appProject = _OPTIONS["project"] or "EchelonEditor"

workspace "Echelon"
    architecture "x64"
    startproject(appProject)
    language "C++"
    cppdialect "C++20"
    staticruntime "off"

    configurations { "Debug", "Release", "Dist" }

-- Shared output directory token used by all projects
outputdir = "%{cfg.buildcfg}-%{cfg.system}-%{cfg.architecture}"

-- ---- Workspace-wide build settings ----
-- Log entries record __FILE__. gmake compiles inside each project folder, so it would be
-- "Scene/Scene.cpp" or "../Echelon/..."; rewrite it to repo-relative "Echelon/Scene/Scene.cpp".
-- The LAST matching map wins; the final one leaves absolute (system header) paths alone.
filter { "action:gmake*", "toolset:not msc*" }   -- GCC/Clang flag; MSVC rejects it
    buildoptions {
        "-fmacro-prefix-map==%{path.getrelative(wks.location, prj.location)}/",
        "-fmacro-prefix-map=./=%{path.getrelative(wks.location, prj.location)}/",
        "-fmacro-prefix-map=../=",
        "-fmacro-prefix-map=/=/",
    }

filter "system:windows"
    systemversion "latest"
    defines { "ECHELON_PLATFORM_WINDOWS" }

filter "system:linux"
    systemversion "latest"
    defines { "ECHELON_PLATFORM_LINUX" }

filter "system:macosx"
    systemversion "latest"
    defines { "ECHELON_PLATFORM_MACOS" }

filter "configurations:Debug"
    defines { "ECHELON_DEBUG", "ECHELON_PROFILE=1" }
    runtime "Debug"
    symbols "on"
    buildoptions { "-Wall", "-Wextra", "-Wpedantic", "-g" }

filter "configurations:Release"
    defines { "ECHELON_RELEASE", "ECHELON_PROFILE=1" }
    runtime "Release"
    optimize "on"
    buildoptions { "-Wall", "-Wextra", "-Wpedantic", "-O2" }

filter "configurations:Dist"
    -- ECHELON_DIST strips logging, instrumentation, and hot-reload.
    -- ECHELON_PROFILE is intentionally absent → defaults to 0 in Instrumentation.hpp.
    defines { "ECHELON_DIST" }
    runtime "Release"
    optimize "Full"
    symbols "Off"

filter {}

-- ---- Sub-projects ----
group "Vendor"
    include "Vendor"
group ""

group "Engine"
    include "Echelon"
group ""

group "Renderer"
    include(defaultRenderer)   -- only the selected renderer plugin is built
group ""

group "App"
    include(appProject)   -- EchelonEditor by default; override with --project=NAME
group ""

group "Tests"
    include "EchelonTests"
group ""

-- ============================================================
-- Clean action  (premake5 clean)
-- ============================================================
newaction {
    trigger     = "clean",
    description = "Remove all generated build files",
    execute     = function()
        print("Cleaning build artifacts...")
        os.rmdir("./bin-int")

        -- The editor runs in, and saves into, its bin folder (DefaultProject, imgui.ini, any
        -- project created there), so delete only what the build and the engine generate.
        local function removeIfEmpty(dir)
            if #os.matchfiles(dir .. "/*") == 0 and #os.matchdirs(dir .. "/*") == 0 then
                os.rmdir(dir)
            else
                print("Kept user files in " .. dir)
            end
        end
        -- Only build output folders: a project placed directly in bin/ is left alone.
        local targets = {}
        for _, config in ipairs { "Debug", "Release", "Dist" } do
            targets = table.join(targets, os.matchdirs("./bin/" .. config .. "-*/*"))
        end
        for _, dir in ipairs(targets) do
            for _, name in ipairs { path.getname(dir), "*.exe", "*.so", "*.so.*", "*.dylib", "*.dll",
                                    "*.a", "*.lib", "*.exp", "*.pdb", "*.ilk", "*.log", "profile_*.json" } do
                for _, file in ipairs(os.matchfiles(dir .. "/" .. name)) do
                    os.remove(file)
                end
            end
            for _, name in ipairs { "Shaders", "EditorResources", "Templates" } do
                os.rmdir(dir .. "/" .. name)
            end
            removeIfEmpty(dir)
        end
        for _, dir in ipairs(os.matchdirs("./bin/*")) do removeIfEmpty(dir) end
        if os.isdir("./bin") then removeIfEmpty("./bin") end

        -- Some vendored libraries ship their own Makefile, so check who wrote it.
        for _, pattern in ipairs { "./Makefile", "./*/Makefile", "./Vendor/*/Makefile" } do
            for _, file in ipairs(os.matchfiles(pattern)) do
                if io.readfile(file):find("autogenerated by Premake", 1, true) then
                    os.remove(file)
                end
            end
        end
        print("Done.")
    end
}
