// EntityID.slang — object ids for picking (BaseRenderer::Pick).
//
// Draws every scene mesh and writes its id (the entt id in g_Object.ObjectId) into an
// R32_UINT target that is cleared to 0, so it writes id + 1 and a read-back 0 means
// "nothing here". Depth-tested, so the front-most surface wins.

import Base;   // g_Frame + g_Object + VertexInput + ObjectToClip

struct VSOut
{
    float4 ClipPos : SV_Position;
};

[shader("vertex")]
VSOut vertexMain(VertexInput vin)
{
    VSOut o;
    o.ClipPos = ObjectToClip(vin.Position);   // uses g_Frame + g_Object.Model
    return o;
}

[shader("fragment")]
uint fragmentMain(VSOut i) : SV_Target
{
    return g_Object.ObjectId.x + 1u;   // +1 so the cleared 0 means "no entity"
}
