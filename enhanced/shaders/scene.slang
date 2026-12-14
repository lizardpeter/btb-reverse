// The enhanced renderer's two drawing passes. Both use exact integer texel
// fetches so the GPU frame is pixel-identical to CpuFrameScene.

// ---- Original bitmap blit: one quad per Draw, magenta color key. ----
struct BlitConstants {
    int4 destination;   // clipped x0, y0, x1, y1 in frame pixels
    int2 source;        // source texel at destination (x0, y0)
    int keyed;          // discard 0xFF00FF texels
    int pad;
};
[[vk::push_constant]] ConstantBuffer<BlitConstants> blit;
[[vk::binding(0, 0)]] Texture2D<float4> artwork;

float4 quad_corner(int4 r, uint vertex) {
    // Triangle strip: (x0,y0) (x1,y0) (x0,y1) (x1,y1).
    float x = (vertex & 1) != 0 ? float(r.z) : float(r.x);
    float y = (vertex & 2) != 0 ? float(r.w) : float(r.y);
    return float4(x / 320.0 - 1.0, y / 240.0 - 1.0, 0.0, 1.0);
}

[shader("vertex")]
float4 blitVS(uint vertex : SV_VulkanVertexID) : SV_Position {
    return quad_corner(blit.destination, vertex);
}

[shader("fragment")]
float4 blitPS(float4 position : SV_Position) : SV_Target {
    int2 p = int2(position.xy);
    float4 c = artwork.Load(int3(p - blit.destination.xy + blit.source, 0));
    int3 v = int3(round(c.rgb * 255.0));
    if (blit.keyed != 0 && v.r == 255 && v.g == 0 && v.b == 255) discard;
    return c;
}

// ---- Native Bink frame: integer BT.601 and alpha blend over the frame. ----
struct MovieConstants { int4 destination; };
[[vk::push_constant]] ConstantBuffer<MovieConstants> movie;
[[vk::binding(0, 0)]] Texture2D<float> planeY;
[[vk::binding(1, 0)]] Texture2D<float> planeU;
[[vk::binding(2, 0)]] Texture2D<float> planeV;
[[vk::binding(3, 0)]] Texture2D<float> planeA;
[[vk::binding(4, 0)]] Texture2D<float4> backdrop;

int byte_of(float v) { return int(round(v * 255.0)); }

[shader("vertex")]
float4 movieVS(uint vertex : SV_VulkanVertexID) : SV_Position {
    return quad_corner(movie.destination, vertex);
}

[shader("fragment")]
float4 moviePS(float4 position : SV_Position) : SV_Target {
    int2 p = int2(position.xy);
    float4 old = backdrop.Load(int3(p, 0));
    int alpha = byte_of(planeA.Load(int3(p, 0)));
    if (alpha == 0) discard;
    int yy = max(0, byte_of(planeY.Load(int3(p, 0))) - 16);
    int uu = byte_of(planeU.Load(int3(p / 2, 0))) - 128;
    int vv = byte_of(planeV.Load(int3(p / 2, 0))) - 128;
    int3 rgb = clamp(int3((298 * yy + 409 * vv + 128) >> 8,
                          (298 * yy - 100 * uu - 208 * vv + 128) >> 8,
                          (298 * yy + 516 * uu + 128) >> 8), 0, 255);
    if (alpha < 255) {
        int3 o = int3(round(old.rgb * 255.0));
        rgb = (alpha * rgb + (255 - alpha) * o + 127) / 255;
    }
    return float4(float3(rgb) / 255.0, old.a);
}
