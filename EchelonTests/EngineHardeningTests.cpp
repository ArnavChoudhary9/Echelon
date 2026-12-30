// Files a project can break or abuse: shaders, pipelines and images that must be refused cleanly.
#include <doctest.h>

#include "TempDir.hpp"
#include "TempRenderer.hpp"

#include "Echelon/Asset/AssetManager.hpp"
#include "Echelon/Asset/Importers/Material/MaterialTemplateImporter.hpp"
#include "Echelon/Asset/Importers/RenderPipeline/RenderPipelineImporter.hpp"
#include "Echelon/Asset/Importers/Shader/ShaderImporter.hpp"
#include "Echelon/Asset/Importers/Texture/TextureImporter.hpp"
#include "Echelon/Asset/Material/Material.hpp"
#include "Echelon/Asset/Material/MaterialTemplate.hpp"
#include "Echelon/Asset/RenderPipeline/RenderPipelineAsset.hpp"
#include "Echelon/Asset/Shader/ShaderAsset.hpp"
#include "Echelon/Asset/Texture/TextureAsset.hpp"
#include "Echelon/Compute/ComputeShader.hpp"
#include "Echelon/GraphicsAPI/GraphicsAPI.hpp"
#include "Echelon/Logger/LogBuffer.hpp"
#include "Echelon/Platform/Window.hpp"
#include "Echelon/Project/Project.hpp"
#include "Echelon/Renderer/RendererService.hpp"
#include "RendererBase/MaterialCache.hpp"
#include "Vendor/stb/stb_image.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>

using namespace Echelon;

namespace {

    const std::string k_Body = "[shader(\"compute\")] [numthreads(1, 1, 1)] void computeMain";
    const std::string k_Out  = "[[vk::binding(0, 0)]] RWStructuredBuffer<uint> u_Out;\n";
    const std::string k_Good = k_Out + k_Body + "() { u_Out[0] = 1; }\n";

    /** @brief A temp project with a selected stand-in renderer that ships the real base and Ray shaders. */
    struct Fixture {
        TempDir       Dir;
        TempRenderer  Mine{ "HardeningTestRenderer" };
        Ref<Project>  Previous = Project::GetActive();
        AssetManager& Manager  = AssetManager::Get();
        fs::path      Assets   = Dir.Path() / "Project" / "Assets";

        Fixture() {
            Manager.Shutdown();   // Update() looks at one failed asset per call, so forget those of other tests
            Manager.RegisterImporter(CreateRef<ShaderImporter>());
            Manager.RegisterImporter(CreateRef<MaterialTemplateImporter>());
            Project::Create(Dir.Path() / "Project", "Project");
            for (const char* folder : { "RendererBase/Shaders", "Renderers/Ray/Shaders" })
                for (const auto& file : fs::directory_iterator(fs::path(ECHELON_REPO_DIR) / folder))
                    fs::copy_file(file.path(), Mine.Folder() / "Shaders" / file.path().filename());
            Renderer::Get().Select("HardeningTestRenderer");
        }
        ~Fixture() { Renderer::Get().Shutdown(); Project::SetActive(Previous); }

        /** @brief Every write gets its own time: two quick ones can otherwise share a timestamp. */
        fs::path Write(const std::string& name, const std::string& text) {
            const fs::path file = Dir.Write("Project/Assets/" + name, text);
            fs::last_write_time(file, fs::file_time_type::clock::now() + std::chrono::seconds(++m_Writes));
            return file;
        }
        ImportResult Compile(const std::string& source, const std::string& name = "Main.slang") {
            return ShaderImporter().Import(ImportContext(Write(name, source)));
        }

    private:
        int m_Writes = 0;
    };

    /** @brief Warnings and errors since then that contain the text. */
    int CountLogs(uint64_t since, const std::string& text) {
        std::vector<LogEntry> entries;
        LogBuffer::Get().ReadSince(since, entries);
        int count = 0;
        for (const auto& e : entries) count += e.Level >= LogLevel::Warn && e.Message.find(text) != std::string::npos;
        return count;
    }

} // namespace

// ---- Files next to the program -----------------------------------------------

#ifdef ECHELON_PLATFORM_LINUX
// Run by the test below, in a copy of this program that may delete itself.
TEST_CASE("EngineHardening: (child) the program's folder after the program was deleted") {
    if (!std::getenv("ECHELON_TEST_DELETE_SELF")) return;
    const fs::path exe    = fs::canonical("/proc/self/exe");
    const fs::path folder = RendererLoader::ExecutableDir();
    CHECK(folder == exe.parent_path());
    REQUIRE(fs::remove(exe));
    fs::path after;
    CHECK_NOTHROW(after = RendererLoader::ExecutableDir());
    CHECK(after == folder);
    CHECK_NOTHROW(RendererLoader::InstalledRenderers());
}

TEST_CASE("EngineHardening: the program's folder stays known after the program was deleted") {
    if (std::getenv("ECHELON_TEST_DELETE_SELF")) return;
    TempDir dir;
    fs::copy_file(fs::canonical("/proc/self/exe"), dir.Path() / "Copy");
    const std::string libraries = (RendererLoader::ExecutableDir().parent_path() / "Echelon").string();
    CHECK(std::system(("ECHELON_TEST_DELETE_SELF=1 LD_LIBRARY_PATH='" + libraries + "' '" + (dir.Path() / "Copy").string() +
                       "' -tc='EngineHardening: (child)*' > /dev/null").c_str()) == 0);
    CHECK_FALSE(fs::exists(dir.Path() / "Copy"));   // so the child really ran
}
#endif

// ---- Compute shaders a driver aborts on ----------------------------------------

TEST_CASE("EngineHardening: a compute shader with unbindable parameters is never an asset") {
    Fixture f;
    const auto result = f.Compile(k_Out + k_Body + "(uniform uint u_Entry) { u_Out[0] = u_Entry; }");
    CHECK_FALSE(result.IsSuccess());
    CHECK(result.GetMessage().find("'u_Entry'") != std::string::npos);

    CHECK(f.Compile(k_Good).IsSuccess());
    // Only compute shaders are refused: a loose uniform in a material shader works as before.
    CHECK(f.Compile("uniform float u_Loose;\n[shader(\"fragment\")] float4 fragmentMain() : SV_Target { return u_Loose; }").IsSuccess());
}

// ---- Shader failures are remembered --------------------------------------------

TEST_CASE("EngineHardening: a broken shader is compiled and reported once, until its file changes") {
    Fixture f;
    f.Write("Broken.slang", "void main() { nothing; }");
    const UUID handle = f.Manager.GetHandle("Broken.slang");
    REQUIRE_FALSE(handle.IsNull());

    uint64_t before = LogBuffer::Get().LatestSeq();
    for (int i = 0; i < 5; ++i) {
        CHECK_FALSE(f.Manager.GetAsset(handle));
        f.Manager.Update();
    }
#ifndef ECHELON_DIST
    CHECK(CountLogs(before, "Broken.slang") == 1);
#endif

    before = LogBuffer::Get().LatestSeq();
    f.Write("Broken.slang", "void main() { still; }");
    for (int i = 0; i < 5; ++i) {
        f.Manager.Update();
        CHECK_FALSE(f.Manager.GetAsset(handle));
    }
#ifndef ECHELON_DIST
    CHECK(CountLogs(before, "Broken.slang") == 1);
#endif

    const uint64_t epoch = f.Manager.GetEpoch();
    f.Write("Broken.slang", k_Good);
    f.Manager.Update();
    CHECK(f.Manager.GetAsset(handle));
    CHECK(f.Manager.GetEpoch() == epoch + 1);   // so that renderers ask again
}

TEST_CASE("EngineHardening: a broken shader recovers when only a file it imports changes") {
    Fixture f;
    const std::string part = "public uint Value() { return 1; }\n";
    std::string import = "Part";
    std::string file   = "Part.slang";
    SUBCASE("missing")            {}
    SUBCASE("in a missing folder") { import = "\"Sub/Part\""; file = "Sub/Part.slang"; }
    SUBCASE("broken")             { f.Write(file, "public uint Value() { return nothing; }\n"); }
    SUBCASE("unreadable")         {
        f.Write(file, part);
        fs::permissions(f.Assets / file, fs::perms::none);
        if (std::ifstream(f.Assets / file)) return;   // running as root
    }

    f.Write("Main.slang", "import " + import + ";\n" + k_Out + k_Body + "() { u_Out[0] = Value(); }");
    const UUID handle = f.Manager.GetHandle("Main.slang");
    const uint64_t before = LogBuffer::Get().LatestSeq();
    for (int i = 0; i < 3; ++i) {
        CHECK_FALSE(f.Manager.GetAsset(handle));
        f.Manager.Update();
    }
#ifndef ECHELON_DIST
    CHECK(CountLogs(before, "Main.slang") == 1);
#endif

    if (fs::exists(f.Assets / file)) fs::permissions(f.Assets / file, fs::perms::owner_all);
    f.Write(file, part);
    f.Manager.Update();
    CHECK(f.Manager.GetAsset(handle));
}

TEST_CASE("EngineHardening: a broken shader moved with its .meta and fixed there is found") {
    Fixture f;
    const auto old = f.Write("Old.slang", "void main() { nothing; }");
    const UUID handle = f.Manager.GetHandle("Old.slang");
    CHECK_FALSE(f.Manager.GetAsset(handle));
    fs::rename(old.string() + ".meta", f.Assets / "New.slang.meta");
    fs::remove(old);
    f.Write("New.slang", k_Good);
    CHECK(f.Manager.GetHandle("New.slang") == handle);
    CHECK(f.Manager.GetAsset(handle));
}

TEST_CASE("EngineHardening: a material that cannot be drawn is reported once, not per object and rebuild") {
    Fixture f;
    MaterialCache cache;
    const auto use = [&](const Ref<Material>& material) { cache.GetOrBuild(material, nullptr, nullptr, {}); };
    auto a = CreateRef<Material>(), b = CreateRef<Material>();
    a->TemplateSource = b->TemplateSource = "Look.ehmaterialtype";
    const uint64_t before = LogBuffer::Get().LatestSeq();

    SUBCASE("missing template") {
        a->TemplateHandle = b->TemplateHandle = UUID();   // of a file that is gone
        for (int i = 0; i < 3; ++i) { use(a); use(b); }
#ifndef ECHELON_DIST
        CHECK(CountLogs(before, "Unknown asset handle") == 1);
        CHECK(CountLogs(before, "could not resolve its template") == 1);
#endif
        CHECK_FALSE(cache.FoundMissing());
        f.Write("Look.ehmaterialtype", "MaterialTemplate:\n  Shader: S.slang\n");
        CHECK(cache.FoundMissing());   // which makes the renderer rebuild
        cache.Clear();
        use(a);
        CHECK(a->GetTemplate());
    }
    SUBCASE("missing shader") {
        f.Write("Look.ehmaterialtype", "MaterialTemplate:\n  Shader: S.slang\n");
        for (int i = 0; i < 3; ++i) { use(a); use(b); }
#ifndef ECHELON_DIST
        CHECK(CountLogs(before, "S.slang") == 2);   // the asset manager's reason, and what it means here
#endif
        CHECK_FALSE(cache.FoundMissing());
        f.Write("S.slang", "void main() { nothing; }");
        CHECK(cache.FoundMissing());
        cache.Clear();
        use(a);
        CHECK_FALSE(cache.FoundMissing());   // exists, but broken: no rebuild every frame
        CHECK(fs::exists(f.Assets / "S.slang.meta"));
    }
    SUBCASE("broken shader") {
        f.Write("Look.ehmaterialtype", "MaterialTemplate:\n  Shader: S.slang\n");
        f.Write("S.slang", "void main() { nothing; }");
        for (int i = 0; i < 3; ++i) { use(a); use(b); f.Manager.Update(); }
#ifndef ECHELON_DIST
        CHECK(CountLogs(before, "S.slang") == 2);
#endif
    }
}

// ---- What a project's shader may read ------------------------------------------

TEST_CASE("EngineHardening: a project shader cannot read files outside the project") {
    Fixture f;
    const std::string secret = "public static const uint k_Secret = 7;\n";
    const auto outside = f.Dir.Write("Outside.slang", secret);
    f.Dir.Write("Secret.txt", secret);
    std::string head;

    SUBCASE("#include ..")       { head = "#include \"../../Outside.slang\"\n"; }
    SUBCASE("#include any file") { head = "#include \"../../Secret.txt\"\n"; }
    SUBCASE("#include absolute") { head = "#include \"" + outside.string() + "\"\n"; }
    SUBCASE("import ..")         { head = "import \"../../Outside\";\n"; }
    SUBCASE("import absolute")   { head = "import \"" + (f.Dir.Path() / "Outside").string() + "\";\n"; }
    SUBCASE("through another file") {
        f.Write("Middle.slang", "#include \"../../Outside.slang\"\n");
        head = "#include \"Middle.slang\"\n";
    }
    SUBCASE("a folder that starts with the project's name") {
        f.Dir.Write("Project2/Outside.slang", secret);
        head = "#include \"../../Project2/Outside.slang\"\n";
    }
    SUBCASE("a renderer's folder, but not its shaders") {
        std::ofstream(f.Mine.Folder() / "Private.slang") << secret;
        head = "#include \"" + (f.Mine.Folder() / "Private.slang").string() + "\"\n";
    }
#ifndef ECHELON_PLATFORM_WINDOWS
    SUBCASE("linked file") {
        fs::create_symlink(outside, f.Assets / "Link.slang");
        head = "#include \"Link.slang\"\n";
    }
    SUBCASE("linked file, imported") {
        fs::create_symlink(outside, f.Assets / "Link.slang");
        head = "import Link;\n";
    }
    SUBCASE("linked folder") {
        fs::create_directory_symlink(f.Dir.Path(), f.Assets / "Folder");
        head = "#include \"Folder/Outside.slang\"\n";
    }
    SUBCASE("device") { head = "#include \"/dev/null\"\nstatic const uint k_Secret = 7;\n"; }
#endif
    CAPTURE(head);
    const auto result = f.Compile(head + k_Out + k_Body + "() { u_Out[0] = k_Secret; }");
    CHECK_FALSE(result.IsSuccess());
    CHECK(result.GetMessage().find("outside the project") != std::string::npos);
}

TEST_CASE("EngineHardening: a refused outside file is not watched") {
    Fixture f;
    const auto outside = f.Dir.Write("Outside.slang", "");
    f.Write("Main.slang", "#include \"../../Outside.slang\"\n" + k_Good);
    const UUID handle = f.Manager.GetHandle("Main.slang");
    CHECK_FALSE(f.Manager.GetAsset(handle));
    const uint64_t before = LogBuffer::Get().LatestSeq();
    for (int i = 0; i < 3; ++i) {
        std::ofstream(outside, std::ios::app) << "// a log that grows\n";
        f.Manager.Update();
    }
#ifndef ECHELON_DIST
    CHECK(CountLogs(before, "Main.slang") == 0);
#endif
    f.Write("Main.slang", k_Good);
    f.Manager.Update();
    CHECK(f.Manager.GetAsset(handle));
}

TEST_CASE("EngineHardening: a project shader still reads its own and the renderer's files") {
    Fixture f;
    const std::string part = "public static const uint k_Value = 7;\n";
    std::string head;
    SUBCASE("beside it")       { f.Write("Shaders/Part.slang", part); head = "import Part;\n"; }
    SUBCASE("#include")        { f.Write("Shaders/Part.h", part); head = "#include \"Part.h\"\n"; }
    SUBCASE("__include")       { f.Write("Shaders/Part.slang", "implementing Main;\n" + part); head = "module Main;\n__include Part;\n"; }
    SUBCASE("a sibling folder") { f.Write("Common/Part.slang", part); head = "import \"../Common/Part\";\n"; }
    SUBCASE("the project's root") { f.Dir.Write("Project/Lib/Part.slang", part); head = "import \"../../Lib/Part\";\n"; }
    SUBCASE("included twice")  {
        f.Write("Shaders/Part.h", "#pragma once\n" + part);
        f.Write("Shaders/Twice.h", "#include \"Part.h\"\n");
        head = "#include \"Part.h\"\n#include \"Twice.h\"\n#include \"../Shaders/Part.h\"\n";
    }
    SUBCASE("Base")            { head = "import Base;\nstatic const uint k_Value = 7;\n"; }
    SUBCASE("Ray")             { head = "import Ray;\nstatic const uint k_Value = 7;\n"; }
#ifndef ECHELON_PLATFORM_WINDOWS
    SUBCASE("a link inside the project") {
        fs::create_symlink(f.Write("Common/Part.slang", part), f.Assets / "Common" / "Link.slang");
        head = "import \"../Common/Link\";\n";
    }
#endif
    CAPTURE(head);
    const auto result = f.Compile(head + k_Out + k_Body + "() { u_Out[0] = k_Value; }", "Shaders/Main.slang");
    CHECK_MESSAGE(result.IsSuccess(), result.GetMessage());
}

TEST_CASE("EngineHardening: uniforms OpenGL cannot bind are refused by name in every kind of shader") {
    Fixture f;
    const std::string vertex = "[shader(\"vertex\")] float4 vertexMain(float3 p : POSITION) : SV_Position { return float4(p, 1); }\n";
    const std::string block  = "struct Push { float4 Value; };\n[[vk::push_constant]] ConstantBuffer<Push> u_Entry;\n";
    std::string text;
    SUBCASE("entry-point uniform, graphics") { text = vertex + "[shader(\"fragment\")] float4 fragmentMain(uniform float4 u_Entry) : SV_Target { return u_Entry; }"; }
    SUBCASE("push constant, graphics")       { text = block + vertex + "[shader(\"fragment\")] float4 fragmentMain() : SV_Target { return u_Entry.Value; }"; }
    SUBCASE("push constant, compute")        { text = block + k_Out + k_Body + "() { u_Out[0] = uint(u_Entry.Value.x); }"; }
    const auto result = f.Compile(text);
    CHECK_FALSE(result.IsSuccess());
    CAPTURE(result.GetMessage());
    CHECK(result.GetMessage().find("cannot bind 'u_Entry'") == 0);
}

TEST_CASE("EngineHardening: every shipped shader compiles") {
    Fixture f;
    int compiled = 0;
    for (const auto& file : fs::directory_iterator(f.Mine.Folder() / "Shaders")) {
        const std::string name = file.path().filename().string();
        if (file.path().extension() != ".slang" || name == "Base.slang" || name == "Ray.slang" || name == "IblCommon.slang") continue;
        const auto result = ShaderImporter().Import(ImportContext(file.path()));
        CHECK_MESSAGE(result.IsSuccess(), name << ": " << result.GetMessage());
        ++compiled;
    }
    CHECK(compiled >= 10);
    const fs::path tint = fs::path(ECHELON_REPO_DIR) / "DefaultProject/Assets/Shaders/BloomTint.slang";
    CHECK(ShaderImporter().Import(ImportContext(tint)).IsSuccess());
}

// ---- Pipelines -----------------------------------------------------------------

TEST_CASE("EngineHardening: an unknown name in a pipeline is refused, naming it and what is accepted") {
    TempDir dir;
    const auto import = [&](const std::string& text) {
        return RenderPipelineImporter().Import(ImportContext(dir.Write("p.ehpipeline", "RenderPipeline:\n" + text)));
    };
    const auto refused = [&](const std::string& text, const std::vector<std::string>& expected) {
        const auto result = import(text);
        CHECK_FALSE(result.IsSuccess());
        CAPTURE(result.GetMessage());
        for (const auto& part : expected) CHECK(result.GetMessage().find(part) != std::string::npos);
    };
    refused("  resources: [{ name: shadow, format: D32F }]\n", { "'shadow'", "'D32F'", "D32_FLOAT", "RGBA16_FLOAT" });
    refused("  resources: [{ name: shadow, format: [D32_FLOAT] }]\n", { "'shadow'", "D32_FLOAT" });
    refused("  passes: [{ name: blur, type: fullscren }]\n", { "'blur'", "'fullscren'", "graphics, fullscreen, compute" });
    refused("  resources: [{ name: half, size: swapchian }]\n", { "'half'", "size 'swapchian'", "swapchain, fixed" });
    refused("  passes: [{ name: blur, color: [{ resource: hdr, load: claer }] }]\n", { "'blur'", "'hdr'", "load 'claer'", "clear, load, dontcare" });
    refused("  passes: [{ name: blur, color: [{ resource: hdr, store: stroe }] }]\n", { "'blur'", "'hdr'", "store 'stroe'", "store, dontcare" });
    refused("  passes: [{ name: blur, depth: { resource: z, load: claer } }]\n", { "'blur'", "'z'", "load 'claer'" });
    refused("  passes: [{ name: blur, depth: { resource: z, store: stroe } }]\n", { "'blur'", "'z'", "store 'stroe'" });

    const auto good = import("  resources: [{ name: a }, { name: b, format: }, { name: c, format: d24s8 }, { name: d, format: rgba16_FLOAT }]\n"
                             "  passes: [{ name: a }, { name: b, type: Compute }]\n").GetAs<RenderPipelineAsset>();
    REQUIRE(good);
    const auto& d = good->GetDescription();
    CHECK((d.Resources[0].Format == TextureFormat::RGBA8_UNORM));
    CHECK((d.Resources[1].Format == TextureFormat::RGBA8_UNORM));
    CHECK((d.Resources[2].Format == TextureFormat::D24_UNORM_S8_UINT));
    CHECK((d.Resources[3].Format == TextureFormat::RGBA16_FLOAT));
    CHECK((d.Passes[0].Type == PassType::Graphics));
    CHECK((d.Passes[1].Type == PassType::Compute));

    const auto ops = import("  resources: [{ name: a }, { name: b, size: Fixed, width: 8, height: 4 }]\n"
                            "  passes: [{ name: a, color: [{ resource: a }, { resource: b, load: Load, store: DontCare }],\n"
                            "             depth: { resource: z, load: dontcare, store: } },\n"
                            "           { name: b, color: [{ resource: a, load: , store: \"\" }] }]\n").GetAs<RenderPipelineAsset>();
    REQUIRE(ops);
    const auto& o = ops->GetDescription();
    CHECK((o.Resources[0].SizePolicy == ResourceSizePolicy::SwapchainRelative));
    CHECK((o.Resources[1].SizePolicy == ResourceSizePolicy::Fixed));
    CHECK(o.Resources[1].Width == 8);
    const auto& color = o.Passes[0].ColorOutputs;
    CHECK((color[0].Load == LoadOp::Clear));
    CHECK((color[0].Store == StoreOp::Store));
    CHECK((color[1].Load == LoadOp::Load));
    CHECK((color[1].Store == StoreOp::DontCare));
    CHECK((o.Passes[0].DepthOutput->Load == LoadOp::DontCare));
    CHECK((o.Passes[0].DepthOutput->Store == StoreOp::DontCare));   // a key without a value always meant this
    CHECK((o.Passes[1].ColorOutputs[0].Load == LoadOp::DontCare));
    CHECK((o.Passes[1].ColorOutputs[0].Store == StoreOp::DontCare));
}

TEST_CASE("EngineHardening: every shipped pipeline loads") {
    int loaded = 0;
    for (const char* folder : { "Renderers", "DefaultProject" })
        for (const auto& entry : fs::recursive_directory_iterator(fs::path(ECHELON_REPO_DIR) / folder)) {
            if (entry.path().extension() != ".ehpipeline") continue;
            const auto result = RenderPipelineImporter().Import(ImportContext(entry.path()));
            CHECK_MESSAGE(result.IsSuccess(), entry.path().string() << ": " << result.GetMessage());
            ++loaded;
        }
    CHECK(loaded >= 6);
}

// ---- Images --------------------------------------------------------------------

namespace {
    std::string BigEndian(uint32_t v) { return { char(v >> 24), char(v >> 16), char(v >> 8), char(v) }; }

    /** @param kind Bit depth, colour type, and three zeros. */
    std::string Png(uint32_t width, uint32_t height, const std::string& kind, const std::string& data) {
        const auto chunk = [](const std::string& type, const std::string& body) {
            return BigEndian(static_cast<uint32_t>(body.size())) + type + body + BigEndian(0);
        };
        return "\x89PNG\r\n\x1a\n" + chunk("IHDR", BigEndian(width) + BigEndian(height) + kind) +
               chunk("IDAT", data) + chunk("IEND", "");
    }

    /** @brief A 1x1 grey PNG whose data inflates to `size` zero bytes. stb checks no checksums. */
    std::string InflatingPng(size_t size) {
        std::string data = "\x78\x01";
        uint32_t bits = 0; int count = 0;
        const auto put = [&](uint32_t value, int n) {   // least significant bit first
            for (bits |= value << count, count += n; count >= 8; count -= 8, bits >>= 8) data += char(bits & 0xFF);
        };
        put(0b011, 3);        // last block, fixed Huffman codes
        put(0b00001100, 8);   // a zero byte (its code, reversed)
        for (size_t done = 1; done < size; done += 258) { put(0b10100011, 8); put(0, 5); }   // 258 more, from distance 1
        put(0, 7); put(0, 8);
        return Png(1, 1, std::string("\x08\0\0\0\0", 5), data);
    }

    /** @brief A 16-bit RGBA PNG stored without compression: the most memory stb needs per pixel. */
    std::string StoredPng(uint32_t width, uint32_t height) {
        const size_t size = (size_t(width) * 8 + 1) * height;   // each row starts with a filter byte, 0
        std::string data = "\x78\x01";
        for (size_t done = 0; done < size;) {
            const size_t n = std::min<size_t>(size - done, 65535);
            const char lo = char(n & 0xFF), hi = char(n >> 8);
            data += { char(done + n == size), lo, hi, char(~lo), char(~hi) };
            data.append(n, '\0');
            done += n;
        }
        return Png(width, height, std::string("\x10\x06\0\0\0", 5), data);
    }

    std::string GreyTga(int width, int height) {
        std::string s(18, '\0');
        s[2]  = 3;
        s[12] = static_cast<char>(width & 0xff);  s[13] = static_cast<char>(width >> 8);
        s[14] = static_cast<char>(height & 0xff); s[15] = static_cast<char>(height >> 8);
        s[16] = 8;
        return s + std::string(static_cast<size_t>(width) * height, '\x7f');
    }
}

TEST_CASE("EngineHardening: an image cannot inflate far past the size in its header") {
    TempDir dir;
    TextureImporter importer;
    CHECK(importer.Import(ImportContext(dir.Write("ok.png", InflatingPng(2)))).IsSuccess());
    CHECK_FALSE(importer.Import(ImportContext(dir.Write("bomb.png", InflatingPng(size_t(32) << 20)))).IsSuccess());
}

TEST_CASE("EngineHardening: an image whose header is refused gets no big buffer") {
    // The PIC decoder allocates the whole picture before it reads the part that stbi_info() refuses here.
    std::string pic = "\x53\x80\xF6\x34" + std::string(84, '\0') + "PICT";
    pic += { '\x10', '\0', '\x10', '\0' };             // 4096x4096: 64 MiB
    pic += std::string(8, '\0') + std::string(8, '\1');   // a packet of 1 bit per channel
    TempDir dir;
    const auto result = TextureImporter().Import(ImportContext(dir.Write("a.png", pic)));
    CHECK_FALSE(result.IsSuccess());
    CHECK(result.GetMessage() == "stb_image: outofmem");
}

TEST_CASE("EngineHardening: every shipped image loads, in the importer and in the editor's own loader") {
    // The editor decodes its icons with stb_image directly, before and after imports.
    TempDir dir;
    TextureImporter importer;
    int images = 0;
    for (int round = 0; round < 2; ++round) {
        for (const char* folder : { "EchelonEditor/Resources/Icons", "EchelonEditor/Resources/Icons/Flat", "DefaultProject/Assets/Images" })
            for (const auto& entry : fs::directory_iterator(fs::path(ECHELON_REPO_DIR) / folder)) {
                if (entry.path().extension() != ".png" && entry.path().extension() != ".jpg") continue;
                const std::string file = entry.path().string();
                CAPTURE(file);
                int w = 0, h = 0, channels = 0;
                unsigned char* pixels = stbi_load(file.c_str(), &w, &h, &channels, 4);
                CHECK(pixels);
                stbi_image_free(pixels);
                CHECK(importer.Import(ImportContext(file)).IsSuccess());
                ++images;
            }
        CHECK_FALSE(importer.Import(ImportContext(dir.Write("bad.png", "not an image"))).IsSuccess());
    }
    CHECK(images >= 2 * 13);
}

TEST_CASE("EngineHardening: legal images of any shape load, also when they do not compress") {
    TempDir dir;
    for (const auto& [w, h] : { std::pair{ 1u, 1u }, { 7u, 3u }, { 16384u, 1u }, { 1u, 16384u }, { 2048u, 2048u } }) {
        CAPTURE(w); CAPTURE(h);
        const auto result = TextureImporter().Import(ImportContext(dir.Write("big.png", StoredPng(w, h))));
        CHECK_MESSAGE(result.IsSuccess(), result.GetMessage());
    }
}

TEST_CASE("EngineHardening: textures have a memory limit together") {
    TempDir dir;
    TextureImporter importer(3 << 20);   // 1 MiB per image below, decoded
    const auto import = [&](const char* name) { return importer.Import(ImportContext(dir.Write(name, GreyTga(512, 512)))); };

    auto a = import("a.tga").GetAs<TextureAsset>();
    auto b = import("b.tga").GetAs<TextureAsset>();
    auto c = import("c.tga").GetAs<TextureAsset>();
    REQUIRE((a && b && c));
    const auto refused = import("d.tga");
    CHECK_FALSE(refused.IsSuccess());
    CHECK(refused.GetMessage().find("too much texture memory") == 0);

    // A hot reload of one of them replaces it, also twice.
    for (int i = 0; i < 2; ++i) {
        const auto fresh = import("b.tga").GetAs<TextureAsset>();
        REQUIRE(fresh);
        b->ReloadFrom(fresh);
    }
    CHECK_FALSE(import("d.tga").IsSuccess());
    a = nullptr;
    CHECK(import("d.tga").IsSuccess());
}

TEST_CASE("EngineHardening: deleting a texture's file makes room for one that was refused") {
    Fixture f;
    f.Manager.RegisterImporter(CreateRef<TextureImporter>(1 << 20));
    const auto old = f.Write("Old.tga", GreyTga(512, 512));
    f.Write("New.tga", GreyTga(512, 512));
    const auto kept   = f.Manager.GetAsset(f.Manager.GetHandle("Old.tga"));
    const UUID handle = f.Manager.GetHandle("New.tga");
    REQUIRE(kept);
    CHECK_FALSE(f.Manager.GetAsset(handle));
    f.Manager.Update();
    CHECK_FALSE(f.Manager.GetAsset(handle));
    fs::remove(old);
    f.Manager.Update();
    CHECK(f.Manager.GetAsset(handle));
    f.Manager.RegisterImporter(CreateRef<TextureImporter>());
    CHECK(TextureImporter::DefaultMaxTotalBytes() >= size_t(4) << 30);
}

TEST_CASE("EngineHardening: a texture over the limit is reported with its file") {
    Fixture f;
    f.Manager.RegisterImporter(CreateRef<TextureImporter>(1 << 20));
    f.Write("Big.tga", GreyTga(1024, 512));
    const uint64_t before = LogBuffer::Get().LatestSeq();
    CHECK_FALSE(f.Manager.GetAsset(f.Manager.GetHandle("Big.tga")));
    f.Manager.RegisterImporter(CreateRef<TextureImporter>());
#ifndef ECHELON_DIST
    CHECK(CountLogs(before, "Big.tga': too much texture memory") == 1);
#endif
}

// ---- On the GPU ----------------------------------------------------------------

// Needs a window and a GPU, so it is skipped (and counted as skipped) unless asked for:
//   ECHELON_GPU_TESTS=1 EchelonTests -tc="*GPU*"
TEST_CASE("EngineHardening: framebuffers and push constants on the GPU"
          * doctest::skip(!std::getenv("ECHELON_GPU_TESTS"))) {
    auto window = Window::Create();
    REQUIRE(window);
    REQUIRE(GraphicsAPI::Init());
    const auto device = GraphicsAPI::GetDevice();
    {
        FramebufferDesc fb;
        fb.Width = fb.Height = 16;
        fb.HasDepthAttachment     = true;
        fb.DepthAttachment.Format = TextureFormat::D32_FLOAT;
        CHECK(device->CreateFramebuffer(fb));
        fb.Samples = 4;
        CHECK(device->CreateFramebuffer(fb));   // depth only: nothing to resolve
        fb.ColorAttachments.push_back({ nullptr, TextureFormat::RGBA16_FLOAT });
        CHECK(device->CreateFramebuffer(fb));

        fb.DepthAttachment.Format = TextureFormat::RGBA8_UNORM;
        CHECK_FALSE(device->CreateFramebuffer(fb));
        fb.Samples = 1;
        CHECK_FALSE(device->CreateFramebuffer(fb));
    }
    {
        // Without the refusal, AMD's driver ends the process here.
        Fixture f;
        const std::string vertex = "[shader(\"vertex\")] float4 vertexMain(float3 p : POSITION) : SV_Position { return float4(p, 1); }\n";
        f.Write("Compute.slang", k_Out + k_Body + "(uniform uint u_Entry) { u_Out[0] = u_Entry; }");
        f.Write("Material.slang", vertex + "[shader(\"fragment\")] float4 fragmentMain(uniform float4 u_Entry) : SV_Target { return u_Entry; }");
        CHECK_FALSE(f.Manager.GetAsset(f.Manager.GetHandle("Compute.slang")));
        CHECK_FALSE(f.Manager.GetAsset(f.Manager.GetHandle("Material.slang")));

        // One entry point too many for a program: it compiles, and fails to link. Reported once, too.
        const std::string fragment = "[shader(\"fragment\")] float4 fragmentMain() : SV_Target { return 1; }\n";
        f.Write("Look.ehmaterialtype", "MaterialTemplate:\n  Shader: S.slang\n");
        f.Write("S.slang", k_Out + vertex + fragment + k_Body + "() { u_Out[0] = 1; }");
        MaterialCache cache;
        auto a = CreateRef<Material>(), b = CreateRef<Material>();
        a->TemplateSource = b->TemplateSource = "Look.ehmaterialtype";
        const uint64_t before = LogBuffer::Get().LatestSeq();
        const auto rebuild = [&] {
            f.Manager.Update();
            for (const auto& material : { a, b }) cache.GetOrBuild(material, device, nullptr, {});
        };
        for (int i = 0; i < 3; ++i) rebuild();
        const UUID linked = f.Manager.GetHandle("S.slang");
        REQUIRE(f.Manager.GetAsset(linked));
        CHECK_FALSE(f.Manager.GetAsset(linked)->IsValid());
#ifndef ECHELON_DIST
        CHECK(CountLogs(before, "link failure") == 1);
        CHECK(CountLogs(before, "failed to build a GPU program") == 1);
#endif
        f.Write("S.slang", vertex + fragment);
        f.Manager.ReloadAsset(linked);   // what the file watcher does
        CHECK(f.Manager.GetAsset(linked)->IsValid());
        f.Manager.GetAsset(linked)->ReleaseGPU();

        // A link failure that comes from an included file, and is fixed only there: at the first load...
        const auto update = [&] { for (int i = 0; i < 3; ++i) f.Manager.Update(); };   // one failed asset each; two are above
        const std::string extra = k_Out + k_Body + "() { u_Out[0] = 1; }";
        f.Write("Extra.h", extra);
        f.Write("Main.slang", "#include \"Extra.h\"\n" + vertex + fragment);
        const UUID main = f.Manager.GetHandle("Main.slang");
        const auto shader = f.Manager.GetAsset(main);
        REQUIRE(shader);
        update();
        CHECK_FALSE(shader->IsValid());
        uint64_t epoch = f.Manager.GetEpoch();
        f.Write("Extra.h", "");
        update();
        CHECK(shader->IsValid());
        CHECK(f.Manager.GetEpoch() == epoch + 1);
        // ...and at a hot reload, which meanwhile keeps the working program.
        f.Write("Extra.h", extra);
        CHECK_FALSE(f.Manager.ReloadAsset(main));
        CHECK(shader->IsValid());
        epoch = f.Manager.GetEpoch();
        update();
        CHECK(f.Manager.GetEpoch() == epoch);
        f.Write("Extra.h", "");
        update();
        CHECK(f.Manager.GetEpoch() == epoch + 1);
        update();
        CHECK(f.Manager.GetEpoch() == epoch + 1);
        shader->ReleaseGPU();

        // The same through a hot reload, which keeps the working one.
        f.Write("Good.slang", k_Good);
        const UUID good = f.Manager.GetHandle("Good.slang");
        REQUIRE(f.Manager.GetAsset(good));
        f.Write("Good.slang", k_Out + k_Body + "(uniform uint u_Entry) { u_Out[0] = u_Entry; }");
        CHECK_FALSE(f.Manager.ReloadAsset(good));
        CHECK(f.Manager.GetAsset(good)->IsValid());
        f.Manager.GetAsset(good)->ReleaseGPU();
    }
    GraphicsAPI::Shutdown();
}
