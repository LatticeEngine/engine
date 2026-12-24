// Brings the scene, whose colours can be far above 1, back to what a screen shows (ADR-0021,
// section 9). The scene is already multiplied by the exposure.
Texture2D scene : register(t0);   // the same size as the target: one pixel for one pixel

// The film curve of ACES, in the approximation of Krzysztof Narkowicz, "ACES Filmic Tone Mapping Curve"
// (2015). 0 stays 0, 1 becomes 0.8, and the brightest colours approach 1 instead of being cut.
float3 toneMap(float3 color)
{
    return saturate((color * (2.51 * color + 0.03)) / (color * (2.43 * color + 0.59) + 0.14));
}

float4 main(float4 position : SV_Position) : SV_Target
{
    const float3 color = scene.Load(int3(position.xy, 0)).rgb;
    // Between 0 and the largest 16-bit float: an infinite colour would give a black pixel.
    return float4(toneMap(clamp(color, 0.0, 65504.0)), 1.0);
}
