// Counts the pixels of the scene by brightness, for the automatic exposure (ADR-0022, section 8).
// The CPU sets the counts to 0 before, and reads them after: Renderer/Exposure.h.
cbuffer Settings : register(b0)
{
    uint2 size;          // of the image, in pixels
    float exposure;      // the image is multiplied by it
    uint  hasDepth;      // 0: every pixel counts, as with a sky
    float firstStep;     // EV100 where the first step starts
    float stepsPerEv;
};
Texture2D<float4>        scene     : register(t0);
Texture2D<float>         depth     : register(t1);
RWStructuredBuffer<uint> histogram : register(u0);

static const uint kNone = 0xFFFFFFFF;   // a pixel that does not count
groupshared uint steps[64];             // of the pixels of the group

// The step of a pixel, or kNone.
uint stepOf(uint2 pixel)
{
    if (any(pixel >= size))
        return kNone;
    // 0 is the farthest depth: nothing was drawn there, and the background is not a light.
    if (hasDepth != 0 && depth.Load(int3(pixel, 0)) == 0.0)
        return kNone;

    // In cd/m2, as in the scene. A reflected light meter reads EV100 = log2(luminance * 100 / 12.5).
    const float luminance = dot(scene.Load(int3(pixel, 0)).rgb, float3(0.2126, 0.7152, 0.0722)) / exposure;
    uint stepCount, stride;
    histogram.GetDimensions(stepCount, stride);
    // Black, and what is not a number, go to the first step.
    if (luminance > 0.0)
        return uint(clamp((log2(luminance * 8.0) - firstStep) * stepsPerEv, 0.0, stepCount - 1.0));
    return 0;
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID, uint self : SV_GroupIndex)
{
    steps[self] = stepOf(id.xy);
    GroupMemoryBarrierWithGroupSync();

    // Almost all the pixels of a sky are in the same step: if each one added 1 to it, they would all wait for each
    // other. The first pixel of each step adds all those of the group.
    const uint mine = steps[self];
    if (mine == kNone)
        return;
    uint count = 0;
    bool isFirst = true;
    for (uint i = 0; i < 64; ++i)
    {
        if (steps[i] != mine)
            continue;
        ++count;
        if (i < self)
            isFirst = false;
    }
    if (isFirst)
        InterlockedAdd(histogram[mine], count);
}
