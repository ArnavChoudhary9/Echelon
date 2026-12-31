-- Dependencies.lua
-- Centralized dependency definitions for the entire workspace.
-- To add a new vendor library:
--   1. Add a Dep entry below (include path, and link name if it needs compilation)
--   2. Drop the library source into Vendor/
--   3. (Optional) Add a project entry in Vendor/premake5.lua if it needs compilation
--   4. Call UseDeps("name") in any project that needs the headers
--      Call LinkDeps("name") in any project that needs to link the compiled lib

Dep = {}
Dep["spdlog"]        = { include = "%{wks.location}/Vendor/spdlog/include" }
Dep["glm"]           = { include = "%{wks.location}/Vendor/glm" }
Dep["entt"]          = { include = "%{wks.location}/Vendor/entt/single_include" }
Dep["GLFW"]          = { include = "%{wks.location}/Vendor/GLFW/include",  link = "GLFW" }
Dep["glad"]          = { include = "%{wks.location}/Vendor/glad/include",  link = "glad" }
Dep["yaml"]          = { include = "%{wks.location}/Vendor/yaml/include",  link = "yaml-cpp" }
Dep["uuid"]          = { include = "%{wks.location}/Vendor/uuid/include" }
Dep["tinyobjloader"] = { include = "%{wks.location}/Vendor/tinyobjloader" }
-- doctest v2.4.12, one vendored header; only EchelonTests uses it.
Dep["doctest"]       = { include = "%{wks.location}/Vendor/doctest" }
-- stb is header-only: STB_IMAGE_IMPLEMENTATION is defined in a single TU
-- (TextureImporter.cpp), so there is no compiled lib to link — include only.
Dep["stb"]           = { include = "%{wks.location}/Vendor/stb" }
-- Dear ImGui (docking branch). Compiled to a static lib (Vendor/premake5.lua) that
-- holds ONLY the core (imgui*.cpp) — the GLFW/OpenGL3 backends are compiled straight
-- into libEchelon (next to GLFW/glad). The core lib is whole-archived into the engine
-- so every ImGui symbol is re-exported for the application/editor to call across the
-- shared-library boundary (keeping a single ImGui context). See Echelon/premake5.lua.
Dep["ImGUI"]         = { include = "%{wks.location}/Vendor/ImGUI",
                         backends = "%{wks.location}/Vendor/ImGUI/backends",
                         link = "ImGUI" }
-- nativefiledialog-extended: native file/folder pickers (Vendor/premake5.lua builds it;
-- Linux portal backend + vendored D-Bus headers, see Vendor/dbus/README.md).
Dep["nfd"]           = { include = "%{wks.location}/Vendor/nfd/src/include", link = "nfd" }
-- Slang is a *prebuilt* SDK fetched per-platform by scripts/setup.py (NOT committed and
-- NOT compiled in Vendor/premake5.lua). setup.py lays out three dirs under Vendor/slang:
--   include/   headers               → 'include' below
--   lib/       link-time libs        → 'libdir' below (libslang.so / slang.lib, incl. symlinks)
--   runtime/   exactly the shared libs to ship beside the binaries (real files, no extras)
-- 'runtime' is a plain repo-relative path (no %{token}) because SlangRuntimeCopy() globs it
-- with os.matchfiles at generation time. See the copy helpers at the bottom of this file.
Dep["slang"]         = { include = "%{wks.location}/Vendor/slang/include",
                         libdir  = "%{wks.location}/Vendor/slang/lib",
                         runtime = "Vendor/slang/runtime",
                         link    = "slang" }

-- AngelScript (submodule, author's official repo): core plus the string add-on, nothing that
-- reaches files, network or processes. Linked into libEchelon only; the tests use just the header.
Dep["angelscript"]   = { include = "%{wks.location}/Vendor/angelscript/sdk/angelscript/include",
                         addons  = "%{wks.location}/Vendor/angelscript/sdk/add_on",
                         link    = "angelscript" }

-- IncludeDir kept for use in filter-scoped token expressions like %{IncludeDir.spdlog}
IncludeDir = {}
for k, v in pairs(Dep) do
    IncludeDir[k] = v.include
end

-- Add include directories for the named deps.
-- Example:  UseDeps("spdlog", "glm", "uuid")
function UseDeps(...)
    local includes = {}
    for _, name in ipairs({...}) do
        local dep = Dep[name]
        assert(dep, "Unknown dependency: " .. tostring(name))
        table.insert(includes, dep.include)
    end
    includedirs(includes)
end

-- Link the compiled libs for the named deps (those with a 'link' field).
-- Centralises the dep-key → lib-name mapping so it only lives in one place.
-- Example:  LinkDeps("GLFW", "glad", "yaml")  →  links { "GLFW", "glad", "yaml-cpp" }
function LinkDeps(...)
    local libs = {}
    for _, name in ipairs({...}) do
        local dep = Dep[name]
        assert(dep, "Unknown dependency: " .. tostring(name))
        assert(dep.link, "Dependency '" .. name .. "' has no compiled link target")
        table.insert(libs, dep.link)
    end
    links(libs)
end

-- ============================================================
-- Postbuild copy helpers
-- ============================================================
-- premake's {COPYFILE}/{MKDIR} tokens are cross-platform, so runtime-dir assembly
-- (shared libs, shaders, editor resources) needs NO per-OS postbuild duplication.
-- File lists are discovered by glob at generation time, so adding a shader / runtime
-- lib / resource requires no build edits.
--
-- _MAIN_SCRIPT_DIR is the repo root (dir of the root premake5.lua), used to resolve
-- glob patterns to real files now; the emitted copy commands use %{wks.location}
-- (also the repo root) so paths resolve again at build time.

-- Copy every file matching `pattern` (repo-root-relative or absolute) into `destDir`.
-- Creates destDir first. Returns the number of files matched.
function CopyGlob(pattern, destDir)
    local files = os.matchfiles(path.join(_MAIN_SCRIPT_DIR, pattern))
    local cmds = { "{MKDIR} " .. destDir }
    for _, f in ipairs(files) do
        local src = path.getrelative(_MAIN_SCRIPT_DIR, f)
        -- getrelative returns an absolute path when the two share no parent folder.
        if not path.isabsolute(src) then src = "%{wks.location}/" .. src end
        table.insert(cmds, "{COPYFILE} " .. src .. " " .. destDir)
    end
    postbuildcommands(cmds)
    return #files
end

-- Ship the Slang runtime shared libs (populated by scripts/setup.py) next to `destDir`.
-- Version-agnostic: whatever setup.py curated into Vendor/slang/runtime is copied.
function SlangRuntimeCopy(destDir)
    if CopyGlob(Dep.slang.runtime .. "/*", destDir) == 0 then
        print("premake: WARNING '" .. Dep.slang.runtime ..
              "' is empty — run 'python3 scripts/setup.py' before building.")
    end
end

-- ============================================================
-- Renderer plugins
-- ============================================================
-- `renderers` ({ name, dir } per --renderers entry, first = default) comes from root premake5.lua.

-- Declare a renderer plugin: call it from <name>/premake5.lua. That folder may be outside the
-- repo; output still goes to this repo's bin/ and bin-int/. The project stays active, so the
-- plugin can add its own settings after the call.
function RendererProject(name)
    if path.getname(_SCRIPT_DIR) ~= name then
        error("RendererProject(\"" .. name .. "\") in " .. _SCRIPT_DIR ..
              ": the name must match the folder name", 0)
    end

    project(name)
        location "."
        kind "SharedLib"

        targetname(name)   -- the engine loads the library by this name
        targetdir ("%{wks.location}/bin/" .. outputdir .. "/" .. name)
        objdir ("%{wks.location}/bin-int/" .. outputdir .. "/" .. name)

        files { "**.h", "**.hpp", "**.cpp" }

        -- "." lets the plugin's own headers be included by subfolder (ABI/RayConstants.hpp).
        includedirs { "%{wks.location}", "%{wks.location}/Echelon", "." }
        UseDeps("glm", "spdlog", "yaml", "entt", "uuid")   -- used by the engine's headers

        -- Only the engine: the OpenGL backend and glad live inside libEchelon.
        links { "Echelon" }

        filter "system:windows"
            defines { "YAML_CPP_STATIC_DEFINE" }

        -- GCC marks inline statics "unique": one object process-wide, even with RTLD_LOCAL, so
        -- two plugins would share them. Clang never does, and rejects the flag.
        filter { "system:linux", "toolset:gcc*" }
            buildoptions { "-fno-gnu-unique" }

        filter {}
end

-- Plugins that called UseRendererBase(), by name.
local usesRendererBase = {}

-- Call after RendererProject to build the plugin on RendererBase/: links the library, and
-- UseRenderers installs the base shaders (`import Base;`) into the renderer's Shaders/.
function UseRendererBase()
    usesRendererBase[path.getname(_SCRIPT_DIR)] = true
    links { "RendererBase" }
end

-- Copy one file before each build of the project: unlike a postbuild step, that also runs when
-- nothing relinks. `system` is the premake filter term the command is for (filters don't nest).
-- Unchanged files are left alone, since the editor may be running from there. `replace` removes
-- the old file first: overwriting a mapped library in place crashes its user.
local function InstallFile(system, src, dest, replace)
    local command = '{COPYFILE} "' .. src .. '" "' .. dest .. '"'
    if system ~= "windows" then
        local copy = 'cp -f "' .. src .. '" "' .. dest .. '"'
        if replace then copy = '(rm -f "' .. dest .. '" && ' .. copy .. ')' end
        command = 'cmp -s "' .. src .. '" "' .. dest .. '" || ' .. copy
    end
    filter("system:" .. system)
        prebuildcommands { command }
    filter {}
end

-- InstallFile for every file matching `pattern` (repo-root-relative or absolute).
local function InstallGlob(pattern, destDir, skipIfIn)
    prebuildcommands { "{MKDIR} " .. destDir }
    for _, f in ipairs(os.matchfiles(path.join(_MAIN_SCRIPT_DIR, pattern))) do
        local src = path.getrelative(_MAIN_SCRIPT_DIR, f)
        -- getrelative returns an absolute path when the two share no parent folder.
        if not path.isabsolute(src) then src = "%{wks.location}/" .. src end
        local dest = destDir .. "/" .. path.getname(f)
        if not (skipIfIn and os.isfile(skipIfIn .. "/" .. path.getname(f))) then
            InstallFile("not windows", src, dest)
            InstallFile("windows", src, dest)
        end
    end
end

-- For the application project: build every selected renderer first, install each one into
-- <destDir>/Renderers/<Name>/ (library, Shaders/, Templates/), and make the first one the
-- runtime default.
function UseRenderers(destDir)
    defines { "ECHELON_DEFAULT_RENDERER=\"" .. defaultRenderer .. "\"" }

    for _, r in ipairs(renderers) do
        dependson { r.name }   -- without it, make -j can copy a half-written library
        local dest = destDir .. "/Renderers/" .. r.name

        InstallGlob(r.dir .. "/Shaders/*.slang", dest .. "/Shaders")
        if usesRendererBase[r.name] then   -- a renderer's own file of the same name wins
            InstallGlob("RendererBase/Shaders/*.slang", dest .. "/Shaders", r.dir .. "/Shaders")
        end
        InstallGlob(r.dir .. "/Shaders/*.ehmaterialtype", dest .. "/Shaders")
        InstallGlob(r.dir .. "/Templates/*.ehmaterial", dest .. "/Templates")
        InstallGlob(r.dir .. "/Templates/Pipelines/*.ehpipeline", dest .. "/Templates/Pipelines")

        prebuildcommands { "{MKDIR} " .. dest }
        local built = "%{wks.location}/bin/" .. outputdir .. "/" .. r.name .. "/"
        for system, file in pairs { windows = r.name .. ".dll",
                                    linux   = "lib" .. r.name .. ".so",
                                    macosx  = "lib" .. r.name .. ".dylib" } do
            InstallFile(system, built .. file, dest .. "/" .. file, true)
        end
    end
end
