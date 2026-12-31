-- ============================================================
-- EchelonTests  (headless unit tests, doctest)
-- ============================================================
-- Run: ./bin/<config>/EchelonTests/EchelonTests   (exit code 0 = all passed)
-- Files are globbed when premake runs: re-run it after adding a test file.

project "EchelonTests"
    location "."
    kind "ConsoleApp"

    targetdir ("../bin/" .. outputdir .. "/%{prj.name}")
    objdir ("../bin-int/" .. outputdir .. "/%{prj.name}")

    files { "**.hpp", "**.cpp" }
    includedirs { "%{wks.location}", "%{wks.location}/Echelon", "%{wks.location}/EchelonEditor" }
    UseDeps("doctest", "spdlog", "glm", "entt", "yaml", "uuid", "stb")
    links { "RendererBase", "Echelon" }   -- the static library first: it needs the engine
    includedirs { Dep.ImGUI.include, Dep.glad.include, Dep.angelscript.include }   -- headers only: the code is in libEchelon

    defines {
        "YAML_CPP_STATIC_DEFINE",
        -- Lets tests read files shipped in the repo (e.g. Renderers/Ray/Templates) from any working directory.
        ("ECHELON_REPO_DIR=\"" .. _MAIN_SCRIPT_DIR .. "\""),
    }

    -- Same as EchelonEditor: the linker must find libEchelon's own Slang dependency.
    filter { "system:linux" }
        linkoptions { "-Wl,-rpath-link,%{wks.location}/Vendor/slang/lib" }
    filter { "system:macosx" }
        linkoptions { "-Wl,-rpath,@loader_path" }
    filter {}
