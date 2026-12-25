// Temporal anti-aliasing and upscaling (ADR-0023, section 6): blends the scene, drawn a little beside its
// place at each frame, with the previous ones. The result has the size of the window, the scene can be
// smaller. After Brian Karis, "High Quality Temporal Supersampling" (2014).
cbuffer Settings : register(b0)
{
    uint2  sceneSize;       // in pixels
    uint2  windowSize;
    float2 jitter;          // how much the scene was moved, in its pixels: right and down
    float  exposureRatio;   // the exposure of this frame / the one of the history
    uint   hasHistory;      // 0: the first frame, or the first one after a cut
};
Texture2D<float4>   scene   : register(t0);
Texture2D<float>    depth   : register(t1);
Texture2D<float2>   motion  : register(t2);
Texture2D<float4>   history : register(t3);   // alpha: how much it has gathered, in frames
SamplerState        linearClamp : register(s0);
RWTexture2D<float4> result  : register(u0);

static const float kMaxGathered = 9.0;    // a new frame then counts for 1 / (1 + 9)
static const float kBoxSize     = 1.25;   // in standard deviations

float luminance(float3 color)
{
    return dot(color, float3(0.2126, 0.7152, 0.0722));
}

// Averages are made between these: a very bright pixel counts less, and does not flicker. Undone at the
// end. The clamp also removes what is infinite or not a number.
float3 weigh(float3 color)
{
    color = clamp(color, 0.0, 65504.0);
    return color / (1.0 + luminance(color));
}
float3 unweigh(float3 color)
{
    return color / max(1.0 - luminance(color), 1.0 / 65505.0);
}

// Brightness on one axis, colour on the two others: the box around the colours is then tighter.
float3 toYCoCg(float3 c)
{
    return float3(dot(c, float3(0.25, 0.5, 0.25)), dot(c, float3(0.5, 0.0, -0.5)), dot(c, float3(-0.25, 0.5, -0.25)));
}
float3 fromYCoCg(float3 c)
{
    return float3(c.x + c.y - c.z, c.x + c.z, c.x - c.y - c.z);
}

// A Catmull-Rom filter over 4 x 4 pixels, in 9 reads that each blend up to four of them. A linear filter would
// blur the image a little more at each frame that moves.
float3 readHistory(float2 uv)
{
    const float2 size = float2(windowSize);
    const float2 place = uv * size;
    const float2 center = floor(place - 0.5) + 0.5;
    const float2 f = place - center;
    const float2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    const float2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    const float2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    const float2 w3 = f * f * (-0.5 + 0.5 * f);
    const float2 w12 = w1 + w2;

    const float2 places[3] = { (center - 1.0) / size, (center + w2 / w12) / size, (center + 2.0) / size };
    const float2 weights[3] = { w0, w12, w3 };
    float3 sum = 0.0;
    for (uint y = 0; y < 3; ++y)
        for (uint x = 0; x < 3; ++x)
            sum += history.SampleLevel(linearClamp, float2(places[x].x, places[y].y), 0.0).rgb * weights[x].x * weights[y].y;
    return max(sum, 0.0);   // two of the weights are negative
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= windowSize))
        return;
    const float2 uv = (id.xy + 0.5) / float2(windowSize);
    const float2 place = uv * sceneSize;
    const float2 perScenePixel = float2(windowSize) / float2(sceneSize);

    // The 3 x 3 pixels around: what this frame says of this place, and the colours it could have.
    const int2 middle = int2(floor(place + jitter));
    float3 color = 0.0;
    float weight = 0.0;
    float3 mean = 0.0;
    float3 meanSquare = 0.0;
    float count = 0.0;
    float3 slopeX = 0.0;   // how the colour changes from one pixel to the next
    float3 slopeY = 0.0;
    float closestDepth = -1.0;
    int2 closest = 0;
    for (int y = -1; y <= 1; ++y)
    {
        for (int x = -1; x <= 1; ++x)
        {
            const int2 pixel = middle + int2(x, y);
            if (any(pixel < 0) || any(pixel >= int2(sceneSize)))
                continue;
            const float3 value = toYCoCg(weigh(scene.Load(int3(pixel, 0)).rgb));
            // Where this pixel really looked, from here, in pixels of the window.
            const float2 away = (pixel + 0.5 - jitter - place) * perScenePixel;
            const float w = exp(-2.29 * dot(away, away));
            color += value * w;
            weight += w;
            mean += value;
            meanSquare += value * value;
            count += 1.0;
            slopeX += value * x / 6.0;
            slopeY += value * y / 6.0;
            // 1 is the closest depth.
            const float pixelDepth = depth.Load(int3(pixel, 0));
            if (pixelDepth > closestDepth)
            {
                closestDepth = pixelDepth;
                closest = pixel;
            }
        }
    }
    color /= weight;
    // The sum of w is pi / 2.29 on average at full size: 1 is a whole frame.
    weight = max(weight * 2.29 / 3.14159265, 1e-4);

    float gathered = 0.0;
    const float2 previousUv = uv + motion.Load(int3(closest, 0));
    if (hasHistory != 0 && all(previousUv >= 0.0) && all(previousUv <= 1.0))
    {
        mean /= count;
        const float3 deviation = sqrt(max(meanSquare / count - mean * mean, 0.0)) * kBoxSize;
        // Several pixels of the window share these 3 x 3: each one moves the box to its own place. With the same
        // box for all of them, a reflection that moves would show the grid of the scene.
        if (count == 9.0)
        {
            const float2 fromMiddle = place + jitter - (middle + 0.5);
            mean += slopeX * fromMiddle.x + slopeY * fromMiddle.y;
        }
        const float3 previous = toYCoCg(weigh(readHistory(previousUv) * exposureRatio));
        gathered = min(history.SampleLevel(linearClamp, previousUv, 0.0).a, kMaxGathered);
        color = lerp(clamp(previous, mean - deviation, mean + deviation), color, weight / (gathered + weight));
    }
    result[id.xy] = float4(unweigh(max(fromYCoCg(color), 0.0)), min(gathered + weight, kMaxGathered));
}
