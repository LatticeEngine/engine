// The surface the engine provides, for most objects (ADR-0021, section 5). Made with
// Renderer::createStandardMaterial, which gives its values a good start.
cbuffer Material : register(b3)
{
    float4 baseColor;   // multiplies the image
    float3 emissive;    // cd/m2
    float  metallic;
    float  roughness;
};

Texture2D baseColorMap : register(t0);
Texture2D normalMap : register(t1);     // linear data; none by default
SamplerState surfaceSampler : register(s0);

Surface surface(SurfaceInput input)
{
    Surface result = defaultSurface(input);
    result.baseColor = baseColorMap.Sample(surfaceSampler, input.uv).rgb * baseColor.rgb;
    result.normal    = normalFromMap(input, normalMap.Sample(surfaceSampler, input.uv).rgb);
    result.emissive  = emissive;
    result.metallic  = metallic;
    result.roughness = roughness;
    return result;
}
