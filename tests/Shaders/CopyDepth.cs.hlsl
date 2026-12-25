// Copies the depth of each pixel in a texture of floats (ADR-0022, step 3).
Texture2D<float>   depth  : register(t0);
RWTexture2D<float> result : register(u0);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    result[id.xy] = depth[id.xy];
}
