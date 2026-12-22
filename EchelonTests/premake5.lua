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
    -- Ray is a plugin that exports only its factory, so its testable sources are compiled in.
    files { "../Ray/Render/RenderPassGraph.cpp" }

    includedirs { "%{wks.location}", "%{wks.location}/Echelon", "%{wks.location}/EchelonEditor", "%{wks.location}/Ray" }
    UseDeps("doctest", "spdlog", "glm", "entt", "yaml", "uuid")
    links { "Echelon" }

    defines {
        "YAML_CPP_STATIC_DEFINE",
        -- Lets tests read files shipped in the repo (e.g. Ray/Templates) from any working directory.
        ("ECHELON_REPO_DIR=\"" .. _MAIN_SCRIPT_DIR .. "\""),
    }

    -- Same as EchelonEditor: the linker must find libEchelon's own Slang dependency.
    filter { "system:linux" }
        linkoptions { "-Wl,-rpath-link,%{wks.location}/Vendor/slang/lib" }
    filter { "system:macosx" }
        linkoptions { "-Wl,-rpath,@loader_path" }
    filter {}
