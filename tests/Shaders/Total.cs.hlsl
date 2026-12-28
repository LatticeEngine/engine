// Adds all the pixels of a texture of integers in the first pixel of another: many threads write the
// same one, one after the other (ADR-0022, step 3).
Texture2D<uint>   source : register(t0);
#ifdef __spirv__
[[vk::image_format("r32ui")]]	// Vulkan adds to a pixel only if it knows the format (ADR-0027)
#endif
RWTexture2D<uint> total  : register(u0);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    InterlockedAdd(total[uint2(0, 0)], source[id.xy]);	// outside the texture, it reads 0
}
