// Writes in each pixel of a cube its face, its column and its row, and a number for the level (ADR-0025, step 1).
cbuffer Settings : register(b0)
{
    float level;
};
RWTexture2DArray<float4> faces : register(u1);

[numthreads(4, 4, 6)]
void main(uint3 id : SV_DispatchThreadID)
{
    faces[id] = float4(id.z, id.x, id.y, level);	// outside the faces, nothing is written
}
