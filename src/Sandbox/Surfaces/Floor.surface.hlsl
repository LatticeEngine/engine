// The floor of the demo: one image of a tile, repeated (ADR-0021, sections 5 and 8). The joints between
// the tiles are darker and rougher.
cbuffer Material : register(b3)
{
    float3 tileColor;
    float  tileRoughness;
    float3 jointColor;
    float  tiles;           // on each side of the floor
};

Texture2D tileNormals : register(t0);   // linear data; alpha is 1 on the tile and 0 on the joint
SamplerState tileSampler : register(s0);

Surface surface(SurfaceInput input)
{
    const float4 tile = tileNormals.Sample(tileSampler, input.uv * tiles);

    Surface result = defaultSurface(input);
    result.baseColor = lerp(jointColor, tileColor, tile.a);
    result.roughness = lerp(0.9, tileRoughness, tile.a);
    // input.uv, not repeated: the directions of the image are the same.
    result.normal    = normalFromMap(input, tile.rgb);
    return result;
}
