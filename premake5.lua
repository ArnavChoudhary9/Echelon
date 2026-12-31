-- ============================================================
-- Echelon Workspace
-- ============================================================

include "Dependencies.lua"

-- ------------------------------------------------------------
-- Renderer selection
-- ------------------------------------------------------------
-- One or more renderer plugins can be built and shipped next to the application.
-- Pass a comma-separated list; the FIRST entry becomes the runtime default.
-- Examples:
--     premake5 gmake                                       → Ray, Toon and Compute; Ray default
--     premake5 gmake --renderers=Ray,../MyRenderers/Mine   → both built, Ray default
-- An entry is a folder holding a premake5.lua that calls RendererProject("<folder name>")
-- (see Renderers/Ray/): the name of a folder in Renderers/, or a path to one anywhere.
newoption {
    trigger     = "renderers",
    value       = "LIST",
    description = "Comma-separated renderer plugins (folder names or paths) to build + ship (first = runtime default)",
    default     = "Ray,Toon,Compute",
}

-- Parse into { name, dir } entries; dir is absolute.
renderers = {}
do
    local seen = {}
    for entry in _OPTIONS["renderers"]:gmatch("[^,]+") do
        entry = entry:match("^%s*(.-)%s*$")
        local dir  = path.getabsolute(entry)
        local own  = path.join(_MAIN_SCRIPT_DIR, "Renderers/" .. entry)
        if os.isfile(own .. "/premake5.lua") then dir = own end   -- a bare name is one of ours
        local name = path.getname(dir)
        if entry == "" or dir == _MAIN_SCRIPT_DIR or not os.isfile(dir .. "/premake5.lua") then
            error("--renderers: '" .. entry .. "' is not a renderer: expected " .. dir ..
                  "/premake5.lua calling RendererProject(\"" .. name .. "\")", 0)
        end
        if seen[name] then
            error("--renderers: two entries are named '" .. name .. "'", 0)
        end
        seen[name] = true
        table.insert(renderers, { name = name, dir = dir })
    end
    if #renderers == 0 then
        error("--renderers: the list is empty", 0)
    end
end
-- Convenience scalar: first entry is the runtime default.
defaultRenderer = renderers[1].name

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
-- The LAST matching map wins; "/=/" leaves absolute (system header) paths alone. The final one
-- strips the way back to the repo root: "../", or longer for a renderer outside the repo.
filter { "action:gmake*", "toolset:not msc*" }   -- GCC/Clang flag; MSVC rejects it
    buildoptions {
        "-fmacro-prefix-map==%{path.getrelative(wks.location, prj.location)}/",
        "-fmacro-prefix-map=./=%{path.getrelative(wks.location, prj.location)}/",
        "-fmacro-prefix-map=/=/",
        "-fmacro-prefix-map=%{path.getrelative(prj.location, wks.location)}/=",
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
    defines { "ECHELON_RELEASE", "ECHELON_PROFILE=1", "NDEBUG" }
    runtime "Release"
    optimize "on"
    buildoptions { "-Wall", "-Wextra", "-Wpedantic", "-O2" }

filter "configurations:Dist"
    -- ECHELON_DIST strips logging, instrumentation, and hot-reload.
    -- ECHELON_PROFILE is intentionally absent → defaults to 0 in Instrumentation.hpp.
    defines { "ECHELON_DIST", "NDEBUG" }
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
    include "RendererBase"   -- optional for a plugin: see UseRendererBase
    for _, r in ipairs(renderers) do include(r.dir) end   -- only the selected plugins are built
group ""

group "App"
    include(appProject)   -- EchelonEditor by default; override with --project=NAME
    include "EchelonRunner"   -- plays a project without the editor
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
        -- Only the renderer folders this build installed: a dropped-in one is a user file.
        local built = {}
        for _, dir in ipairs(targets) do
            local n = path.getname(dir)
            -- A renderer builds a shared library named after its folder; static vendor libs don't.
            if n ~= "Echelon" and (os.isfile(dir .. "/lib" .. n .. ".so") or os.isfile(dir .. "/" .. n .. ".dll")
                                   or os.isfile(dir .. "/lib" .. n .. ".dylib")) then
                built[n] = true
            end
        end
        for _, dir in ipairs(targets) do
            for _, installed in ipairs(os.matchdirs(dir .. "/Renderers/*")) do
                if built[path.getname(installed)] then os.rmdir(installed) end
            end
            if os.isdir(dir .. "/Renderers") then removeIfEmpty(dir .. "/Renderers") end
            for _, name in ipairs { path.getname(dir), "LICENSE", "THIRD_PARTY_NOTICES.md", "*.exe", "*.so", "*.so.*", "*.dylib", "*.dll",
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
        local makefiles = { "./Makefile", "./*/Makefile", "./Vendor/Makefile", "./Vendor/*/Makefile" }
        for _, r in ipairs(renderers) do table.insert(makefiles, r.dir .. "/Makefile") end
        for _, pattern in ipairs(makefiles) do
            for _, file in ipairs(os.matchfiles(pattern)) do
                if io.readfile(file):find("autogenerated by Premake", 1, true) then
                    os.remove(file)
                end
            end
        end
        print("Done.")
    end
}
