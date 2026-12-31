-- ============================================================
-- Vendor Dependencies (header-only libraries)
-- ============================================================
-- These "None" projects exist purely so IDEs can browse vendor
-- source.  All include paths are centralised in Dependencies.lua.
-- No compilation is performed for header-only libs.
-- ============================================================

local function header_only_project(name, loc, fileGlobs)
    project(name)
        location(loc)
        kind "None"
        language "C++"
        files(fileGlobs)
end

header_only_project("spdlog", "spdlog", {
    "spdlog/include/spdlog/**.h",
    "spdlog/include/spdlog/**.hpp",
})

header_only_project("glm", "glm", {
    "glm/glm/**.hpp",
    "glm/glm/**.inl",
})

header_only_project("entt", "entt", {
    "entt/single_include/entt/**.hpp",
})

header_only_project("uuid", "uuid", {
    "uuid/include/**.h",
    "uuid/include/**.hpp",
})

header_only_project("tinyobjloader", "tinyobjloader", {
    "tinyobjloader/**.h",
    "tinyobjloader/**.hpp",
    "tinyobjloader/**.cc",
})

header_only_project("stb", "stb", {
    "stb/stb_image.h",
})

-- ============================================================
-- yaml-cpp  (Compiled static library)
-- ============================================================
project "yaml-cpp"
    location "yaml"
    kind "StaticLib"
    language "C++"
    cppdialect "C++20"
    staticruntime "off"
    warnings "off"

    filter "system:linux"
        pic "On"

    targetdir ("../bin/" .. outputdir .. "/%{prj.name}")
    objdir ("../bin-int/" .. outputdir .. "/%{prj.name}")

    files
    {
        "yaml/src/**.h",
        "yaml/src/**.cpp",
        "yaml/include/**.h",
    }

    includedirs
    {
        "yaml/include",
    }

    defines
    {
        "YAML_CPP_STATIC_DEFINE",
    }

    filter "configurations:Debug"
        runtime "Debug"
        symbols "on"

    filter "configurations:Release"
        runtime "Release"
        optimize "on"

    filter {}

-- ============================================================
-- AngelScript  (Compiled static library)
-- ============================================================
-- shortcut: x64 GCC/Clang/MinGW only; MSVC and arm64 also need upstream's .asm/.S files.
project "angelscript"
    location "."   -- its Makefile must not land in the submodule
    kind "StaticLib"
    language "C++"
    cppdialect "C++20"
    staticruntime "off"
    warnings "off"
    buildoptions { "-fno-strict-aliasing" }   -- as upstream's makefile builds it

    filter "system:linux"
        pic "On"
    filter {}

    targetdir ("../bin/" .. outputdir .. "/%{prj.name}")
    objdir ("../bin-int/" .. outputdir .. "/%{prj.name}")

    files
    {
        "angelscript/sdk/angelscript/source/*.cpp",
        "angelscript/sdk/add_on/scriptstdstring/scriptstdstring.cpp",
        "angelscript/sdk/add_on/scriptmath/scriptmath.cpp",
    }

    includedirs { "angelscript/sdk/angelscript/include" }

    filter "configurations:Debug"
        runtime "Debug"
        symbols "on"

    filter "configurations:Release"
        runtime "Release"
        optimize "on"

    filter "configurations:Dist"
        runtime "Release"
        optimize "Full"

    filter {}

-- ============================================================
-- Dear ImGui  (Compiled static library — core only)
-- ============================================================
-- Only the core translation units are built here. The platform/renderer
-- backends (imgui_impl_glfw / imgui_impl_opengl3) are compiled directly into
-- libEchelon so they share the engine's single GLFW/glad instance. This core
-- archive is whole-archived into libEchelon (see Echelon/premake5.lua) so its
-- symbols are re-exported for the application/editor to call.
project "ImGUI"
    location "ImGUI"
    kind "StaticLib"
    language "C++"
    cppdialect "C++20"
    staticruntime "off"
    warnings "off"

    filter "system:linux"
        pic "On"
    filter {}

    targetdir ("../bin/" .. outputdir .. "/%{prj.name}")
    objdir ("../bin-int/" .. outputdir .. "/%{prj.name}")

    files
    {
        "ImGUI/imgui.cpp",
        "ImGUI/imgui_draw.cpp",
        "ImGUI/imgui_tables.cpp",
        "ImGUI/imgui_widgets.cpp",
        "ImGUI/imgui_demo.cpp",
    }

    includedirs
    {
        "ImGUI",
    }

    filter "configurations:Debug"
        runtime "Debug"
        symbols "on"

    filter "configurations:Release"
        runtime "Release"
        optimize "on"

    filter "configurations:Dist"
        runtime "Release"
        optimize "Full"

    filter {}

-- ============================================================
-- glad  (Compiled static library — OpenGL loader)
-- ============================================================
project "glad"
    location "glad"
    kind "StaticLib"
    language "C"
    staticruntime "off"
    warnings "off"

    filter "system:linux"
        pic "On"

    targetdir ("../bin/" .. outputdir .. "/%{prj.name}")
    objdir ("../bin-int/" .. outputdir .. "/%{prj.name}")

    files
    {
        "glad/src/gl.c",
    }

    includedirs
    {
        "glad/include",
    }

    filter "configurations:Debug"
        runtime "Debug"
        symbols "on"

    filter "configurations:Release"
        runtime "Release"
        optimize "on"

    filter {}

-- ============================================================
-- GLFW  (Compiled static library)
-- ============================================================
project "GLFW"
    location "GLFW"
    kind "StaticLib"
    language "C"
    staticruntime "off"
    warnings "off"

    targetdir ("../bin/" .. outputdir .. "/%{prj.name}")
    objdir ("../bin-int/" .. outputdir .. "/%{prj.name}")

    files
    {
        "GLFW/include/GLFW/glfw3.h",
        "GLFW/include/GLFW/glfw3native.h",
        "GLFW/src/context.c",
        "GLFW/src/init.c",
        "GLFW/src/input.c",
        "GLFW/src/monitor.c",
        "GLFW/src/platform.c",
        "GLFW/src/vulkan.c",
        "GLFW/src/window.c",
        "GLFW/src/egl_context.c",
        "GLFW/src/osmesa_context.c",
        "GLFW/src/null_init.c",
        "GLFW/src/null_monitor.c",
        "GLFW/src/null_window.c",
        "GLFW/src/null_joystick.c",
    }

    includedirs
    {
        "GLFW/include",
    }

    filter "system:windows"
        files
        {
            "GLFW/src/win32_init.c",
            "GLFW/src/win32_module.c",
            "GLFW/src/win32_joystick.c",
            "GLFW/src/win32_monitor.c",
            "GLFW/src/win32_window.c",
            "GLFW/src/win32_thread.c",
            "GLFW/src/win32_time.c",
            "GLFW/src/wgl_context.c",
        }
        defines { "_GLFW_WIN32" }

    filter "system:linux"
        files
        {
            "GLFW/src/x11_init.c",
            "GLFW/src/x11_monitor.c",
            "GLFW/src/x11_window.c",
            "GLFW/src/posix_module.c",
            "GLFW/src/posix_poll.c",
            "GLFW/src/posix_thread.c",
            "GLFW/src/posix_time.c",
            "GLFW/src/glx_context.c",
            "GLFW/src/linux_joystick.c",
            "GLFW/src/xkb_unicode.c",
        }
        defines { "_GLFW_X11" }
        
        pic "On"

    filter "system:macosx"
        files
        {
            "GLFW/src/cocoa_init.m",
            "GLFW/src/cocoa_monitor.m",
            "GLFW/src/cocoa_window.m",
            "GLFW/src/cocoa_joystick.m",
            "GLFW/src/cocoa_time.c",
            "GLFW/src/nsgl_context.m",
            "GLFW/src/posix_module.c",
            "GLFW/src/posix_thread.c",
        }
        defines { "_GLFW_COCOA" }

    filter "configurations:Debug"
        runtime "Debug"
        symbols "on"

    filter "configurations:Release"
        runtime "Release"
        optimize "on"

    filter {}
-- ============================================================
-- nativefiledialog-extended  (Compiled static library)
-- ============================================================
-- Native open/save/folder pickers behind Echelon/Platform/FileDialog. Linux uses
-- the xdg-desktop-portal backend over D-Bus (works on GNOME/KDE, X11/Wayland, no
-- GTK). It compiles against the vendored D-Bus headers (Vendor/dbus) and links the
-- system libdbus-1.so.3 (see Echelon/premake5.lua), so no -devel package is needed.
project "nfd"
    location "nfd"
    kind "StaticLib"
    language "C++"
    cppdialect "C++20"
    staticruntime "off"
    warnings "off"

    targetdir ("../bin/" .. outputdir .. "/%{prj.name}")
    objdir ("../bin-int/" .. outputdir .. "/%{prj.name}")

    files { "nfd/src/include/**.h" }
    includedirs { "nfd/src/include" }

    filter "system:linux"
        pic "On"
        files { "nfd/src/nfd_portal.cpp" }
        includedirs { "dbus/include" }
        defines { "NFD_PORTAL" }
    filter "system:windows"
        files { "nfd/src/nfd_win.cpp" }
    filter "system:macosx"
        files { "nfd/src/nfd_cocoa.m" }

    filter "configurations:Debug"
        runtime "Debug"
        symbols "on"

    filter "configurations:Release"
        runtime "Release"
        optimize "on"

    filter "configurations:Dist"
        runtime "Release"
        optimize "Full"

    filter {}
