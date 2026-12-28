// Toon: banded lighting and an ink rim. The look is all in Shaders/Toon.slang; the base renderer
// does the rest, so there is nothing to override here (see BaseRenderer.hpp for what you can).
#include "RendererBase/BaseRenderer.hpp"

class Toon : public Echelon::BaseRenderer {
public:
    Toon() : BaseRenderer("TOON") {}   // the tag of its log lines

    Echelon::RendererInfo GetInfo() const override {
        return { .Name = "Toon", .Version = "1.0", .Author = "Echelon" };
    }
};

// The one export the engine looks for in the library.
ECHELON_EXPORT_RENDERER(Toon)
