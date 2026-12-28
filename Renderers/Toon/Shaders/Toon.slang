// Cel shading: each light falls on the surface in flat bands instead of a smooth gradient.
import Base;   // vertex layout, g_Frame, g_Object, g_Lights

// The material's parameters, matched by name with Toon.ehmaterialtype.
struct MaterialParams { float4 BaseColor; };
ConstantBuffer<MaterialParams> g_Material;

static const float3 AMBIENT = float3(0.25, 0.25, 0.3);   // flat, slightly cool shadows

[shader("vertex")]
VertexOutput vertexMain(VertexInput v)
{
    VertexOutput o;
    o.ClipPos  = ObjectToClip(v.Position);
    o.WorldNrm = mul((float3x3)g_Object.NormalMatrix, v.Normal);
    o.TexCoord = v.TexCoord;
    o.WorldPos = mul(g_Object.Model, float4(v.Position, 1.0)).xyz;
    return o;
}

// Unlit, half lit, fully lit. This is what makes it look toon.
float Band(float x)
{
    return x > 0.55 ? 1.0 : (x > 0.1 ? 0.45 : 0.0);
}

float3 Shade(GpuLight light, float3 n, float3 worldPos)
{
    float3 toLight = -light.Direction.xyz;
    float  reach   = 1.0;
    int    type    = int(light.Position.w);           // 0 = directional, 1 = point, 2 = spot
    if (type != 0)
    {
        toLight = light.Position.xyz - worldPos;
        float d = length(toLight) / max(light.Direction.w, 0.001);   // w = range
        reach   = saturate(1.0 - d * d);
    }
    toLight = normalize(toLight);
    if (type == 2)
        reach *= smoothstep(light.SpotParams.y, light.SpotParams.x, dot(-toLight, normalize(light.Direction.xyz)));

    // Band the whole amount, so range and cone edges are hard steps too. Intensity is capped and
    // scaled down: scenes are often tuned for HDR, and this renderer has no tonemapping.
    return light.Color.rgb * min(light.Color.w, 1.0) * 0.6 * Band(saturate(dot(n, toLight)) * reach);
}

[shader("fragment")]
float4 fragmentMain(VertexOutput f) : SV_Target
{
    float3 n = normalize(f.WorldNrm);

    float3 light = AMBIENT;
    for (int i = 0; i < g_Lights.Count.x; ++i)
        light += Shade(g_Lights.Lights[i], n, f.WorldPos);

    // Ink rim: darken where a curved surface turns away. Flat faces are left alone, or a floor
    // seen at a shallow angle would turn black.
    float3 toEye = normalize(g_Frame.CameraPosition.xyz - f.WorldPos);
    if (dot(n, toEye) < 0.3 && length(fwidth(n)) > 0.002)
        return float4(0.05, 0.05, 0.07, 1.0);

    return float4(g_Material.BaseColor.rgb * light, 1.0);
}
