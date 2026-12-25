// Brings the scene, whose colours can be far above 1, back to what a screen shows (ADR-0021,
// section 9). The scene is already multiplied by the exposure.
cbuffer Settings : register(b0)
{
    float  sharpness;   // from 0 to 1 (ADR-0023, section 1)
    float3 padding;
};
Texture2D scene : register(t0);   // the same size as the target: one pixel for one pixel

// The film curve of ACES, in the approximation of Krzysztof Narkowicz, "ACES Filmic Tone Mapping Curve"
// (2015). 0 stays 0, 1 becomes 0.8, and the brightest colours approach 1 instead of being cut.
float3 toneMap(float3 color)
{
    return saturate((color * (2.51 * color + 0.03)) / (color * (2.43 * color + 0.59) + 0.14));
}

// What the screen shows at a pixel, without the sharpness.
float3 shown(int2 pixel)
{
    // Between 0 and the largest 16-bit float: an infinite colour would give a black pixel.
    return toneMap(clamp(scene.Load(int3(pixel, 0)).rgb, 0.0, 65504.0));
}

float4 main(float4 position : SV_Position) : SV_Target
{
    const int2 pixel = int2(position.xy);
    float3 color = shown(pixel);
    if (sharpness > 0.0)
    {
        uint width, height;
        scene.GetDimensions(width, height);
        const int2 last = int2(width, height) - 1;
        const float3 left  = shown(int2(max(pixel.x - 1, 0), pixel.y));
        const float3 right = shown(int2(min(pixel.x + 1, last.x), pixel.y));
        const float3 above = shown(int2(pixel.x, max(pixel.y - 1, 0)));
        const float3 below = shown(int2(pixel.x, min(pixel.y + 1, last.y)));
        // Away from the average of its neighbours, but never past them: no bright line along the edges.
        const float3 darkest   = min(color, min(min(left, right), min(above, below)));
        const float3 brightest = max(color, max(max(left, right), max(above, below)));
        color += (4.0 * color - left - right - above - below) * sharpness * 0.5;
        color = clamp(color, darkest, brightest);
    }
    return float4(color, 1.0);
}
