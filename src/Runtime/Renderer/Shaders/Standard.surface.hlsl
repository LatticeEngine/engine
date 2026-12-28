// The surface the engine provides, for most objects (ADR-0021, section 5). Made with
// Renderer::createStandardMaterial, which gives its values a good start.
//
// Each image multiplies the value of the same name. Without one, the default texture is white, which
// changes nothing. A value of 0 hides its image: metallic must be 1 for ormMap to choose.
cbuffer Material : register(b3)
{
    float4 baseColor;   // multiplies the image, and its alpha
    float3 emissive;    // cd/m2, multiplies the image
    float  metallic;    // multiplies the blue of ormMap
    float  roughness;   // multiplies its green
};

Texture2D baseColorMap : register(t0);
Texture2D normalMap : register(t1);     // linear data; none by default
Texture2D ormMap : register(t2);        // linear data: occlusion in red, roughness in green, metal in blue, as for glTF and Unreal
Texture2D emissiveMap : register(t3);   // a colour
SamplerState surfaceSampler : register(s0);

Surface surface(SurfaceInput input)
{
    const float3 orm = ormMap.Sample(surfaceSampler, input.uv).rgb;
    const float4 color = baseColorMap.Sample(surfaceSampler, input.uv) * baseColor;

    Surface result = defaultSurface(input);
    result.baseColor = color.rgb;
    result.alpha     = color.a;
    result.normal    = normalFromMap(input, normalMap.Sample(surfaceSampler, input.uv).rgb);
    result.emissive  = emissiveMap.Sample(surfaceSampler, input.uv).rgb * emissive;
    result.occlusion = orm.r;
    result.roughness = orm.g * roughness;
    result.metallic  = orm.b * metallic;
    return result;
}
