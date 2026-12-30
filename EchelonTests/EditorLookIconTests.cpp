#include <doctest.h>

#include "Echelon/Core/Base.hpp"
using namespace Echelon;   // the editor headers expect their includer to do this
#include "FileKind.hpp"

#include <filesystem>
#include <string>

TEST_CASE("File icons: by extension, any case, and each has its picture in the repository") {
    CHECK(FileKindOf(".ehscene")        == FileKind::Scene);
    CHECK(FileKindOf(".obj")            == FileKind::Mesh);
    CHECK(FileKindOf(".ehmaterial")     == FileKind::Material);
    CHECK(FileKindOf(".ehmaterialtype") == FileKind::MaterialTemplate);
    CHECK(FileKindOf(".ehpipeline")     == FileKind::Pipeline);
    CHECK(FileKindOf(".slang")          == FileKind::Shader);
    CHECK(FileKindOf(".JPG")            == FileKind::Image);
    CHECK(FileKindOf(".ttf")            == FileKind::Font);
    CHECK(FileKindOf(".ehproj")         == FileKind::Project);
    CHECK(FileKindOf(".txt")            == FileKind::File);
    CHECK(FileKindOf("")                == FileKind::File);
    for (const auto& kind : kFileKinds) {
        const std::string icon = std::string(ECHELON_REPO_DIR "/EchelonEditor/Resources/Icons/Flat/") + kind.Icon;
        CAPTURE(icon);
        CHECK(fs::exists(icon + ".png"));
        CHECK(fs::exists(icon + ".svg"));
    }
}
