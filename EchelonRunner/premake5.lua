-- ============================================================
-- EchelonRunner  (plays a project without the editor)
-- ============================================================
-- Run from the build tree: ./bin/<config>/EchelonRunner/EchelonRunner <project>

project "EchelonRunner"
    location "."
    kind "ConsoleApp"

    targetdir ("../bin/" .. outputdir .. "/%{prj.name}")
    objdir ("../bin-int/" .. outputdir .. "/%{prj.name}")

    files { "**.hpp", "**.cpp", "../Echelon/Application/EntryPoint.cpp" }

    includedirs { "%{wks.location}", "%{wks.location}/Echelon" }
    UseDeps("spdlog", "glm", "entt", "yaml", "uuid")
    links { "Echelon" }
    defines { "YAML_CPP_STATIC_DEFINE" }

    -- As EchelonEditor: find libEchelon's Slang dependency at link time, and libraries beside the exe.
    filter { "system:linux" }
        linkoptions { "-Wl,-rpath-link,%{wks.location}/Vendor/slang/lib", "-Wl,-rpath,'$$ORIGIN'" }
    filter { "system:macosx" }
        linkoptions { "-Wl,-rpath,@loader_path" }
    filter {}

    -- <exe>/Renderers/ and the runtime default, as for the editor.
    UseRenderers("%{cfg.buildtarget.directory}")
    SlangRuntimeCopy("%{cfg.buildtarget.directory}")
    CopyGlob("LICENSE", "%{cfg.buildtarget.directory}")
    CopyGlob("THIRD_PARTY_NOTICES.md", "%{cfg.buildtarget.directory}")

    local engine = "%{wks.location}/bin/" .. outputdir .. "/Echelon/"
    filter "system:windows"
        postbuildcommands { "{COPYFILE} " .. engine .. "Echelon.dll %{cfg.buildtarget.directory}" }
    filter "system:linux"
        postbuildcommands { "{COPYFILE} " .. engine .. "libEchelon.so %{cfg.buildtarget.directory}" }
    filter "system:macosx"
        postbuildcommands { "{COPYFILE} " .. engine .. "libEchelon.dylib %{cfg.buildtarget.directory}" }
    filter {}
