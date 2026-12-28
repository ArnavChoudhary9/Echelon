// Casts one ray per pixel against the stand-ins (unit boxes and spheres), plus a shadow ray.

struct Frame
{
    float4x4 inverseViewProjection;
    float4   toSun;
    float4   sunColor;
    float4   background;
    uint4    size;   // width, height, object count
};

struct Object
{
    float4x4 worldToUnit;
    uint4    info;   // round, colour seed
};

[[vk::binding(0, 0)]] ConstantBuffer<Frame> g_Frame;
[[vk::binding(1, 0)]] StructuredBuffer<Object> g_Objects;
[[vk::binding(2, 0)]] RWStructuredBuffer<uint> g_Ids;
[[vk::binding(3, 0)]] [[vk::image_format("rgba8")]] RWTexture2D<float4> g_Output;

struct Hit
{
    float  t;
    uint   id;       // object index + 1, 0 for none
    float3 normal;   // in the object's unit space
};

// shortcut: tests every object for every ray; add a grid or BVH before scenes with hundreds of meshes.
Hit trace(float3 origin, float3 direction, float maxT)
{
    Hit hit = { maxT, 0, float3(0) };
    for (uint i = 0; i < g_Frame.size.z; ++i)
    {
        // The direction is not renormalised, so t means the same for every object.
        float3 o = mul(g_Objects[i].worldToUnit, float4(origin, 1)).xyz;
        float3 d = mul(g_Objects[i].worldToUnit, float4(direction, 0)).xyz;
        if (g_Objects[i].info.x != 0)
        {
            float a = dot(d, d);
            float b = dot(o, d);
            float disc = b * b - a * (dot(o, o) - 1);
            if (disc < 0) continue;
            float t = (-b - sqrt(disc)) / a;
            if (t > 0 && t < hit.t) hit = { t, i + 1, o + t * d };
        }
        else
        {
            float3 inverse = 1 / d;
            float3 low = (-1 - o) * inverse, high = (1 - o) * inverse;
            float3 enter = min(low, high), leave = max(low, high);
            float t = max(enter.x, max(enter.y, enter.z));
            if (t <= 0 || t >= hit.t || t > min(leave.x, min(leave.y, leave.z))) continue;
            float3 face = step(t, enter);
            hit = { t, i + 1, -face * sign(d) };
        }
    }
    return hit;
}

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
    uint2 size = g_Frame.size.xy;
    if (any(id.xy >= size)) return;

    // Row 0 is the bottom, like NDC. Near to far also covers orthographic cameras.
    float2 ndc   = (float2(id.xy) + 0.5) / float2(size) * 2 - 1;
    float4 near  = mul(g_Frame.inverseViewProjection, float4(ndc, -1, 1));
    float4 far   = mul(g_Frame.inverseViewProjection, float4(ndc, 1, 1));
    float3 origin    = near.xyz / near.w;
    float3 direction = far.xyz / far.w - origin;

    Hit hit = trace(origin, direction, 1);
    g_Ids[id.y * size.x + id.x] = hit.id;
    if (hit.id == 0)
    {
        g_Output[id.xy] = float4(g_Frame.background.rgb, 1);
        return;
    }

    Object object = g_Objects[hit.id - 1];
    float3 normal = normalize(mul(transpose(object.worldToUnit), float4(hit.normal, 0)).xyz);
    float3 point  = origin + hit.t * direction;

    float sun = max(dot(normal, g_Frame.toSun.xyz), 0);
    if (sun > 0 && trace(point + normal * 0.001, g_Frame.toSun.xyz, 1e30).id != 0)
        sun = 0;

    // A bright colour per entity, then banded light: deliberately nothing like a PBR renderer.
    float3 base  = 0.55 + 0.4 * cos(float(object.info.y) * 2.4 + float3(0, 2.1, 4.2));
    float3 light = 0.25 + g_Frame.sunColor.rgb * (ceil(sun * 4) / 4) * 0.35;
    g_Output[id.xy] = float4(saturate(base * light), 1);
}
