// Copies the depth of the scene into the first level of the depth pyramid (ADR-0025, section 5): a ray then reads a
// single texture, whatever the level.
Texture2D<float>   depth  : register(t0);
RWTexture2D<float> result : register(u0);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    result[id.xy] = depth.Load(int3(id.xy, 0));   // outside the texture, nothing is written
}
