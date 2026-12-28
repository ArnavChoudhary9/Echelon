-- What an everyday renderer plugin is built on (UseRendererBase in Dependencies.lua).
-- A static library: each plugin gets its own copy.
project "RendererBase"
    location "."
    kind "StaticLib"
    pic "On"   -- it goes into shared libraries

    targetdir ("%{wks.location}/bin/" .. outputdir .. "/%{prj.name}")
    objdir ("%{wks.location}/bin-int/" .. outputdir .. "/%{prj.name}")

    files { "**.hpp", "**.cpp" }

    includedirs { "%{wks.location}", "%{wks.location}/Echelon" }
    UseDeps("glm", "spdlog", "yaml", "entt", "uuid")   -- used by the engine's headers

    filter "system:windows"
        defines { "YAML_CPP_STATIC_DEFINE" }

    -- As in RendererProject: inline statics (the logger) must stay one per plugin.
    filter { "system:linux", "toolset:gcc*" }
        buildoptions { "-fno-gnu-unique" }

    filter {}
