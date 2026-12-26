// Reads a cube in several directions (ADR-0025, step 1). At the last slot: the table of 24 is used as well.
StructuredBuffer<float4>   directions : register(t0);	// w: the level to read
TextureCube                cube       : register(t23);
SamplerState               reading    : register(s0);
RWStructuredBuffer<float4> found      : register(u0);

[numthreads(64, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    uint count, stride;
    directions.GetDimensions(count, stride);
    if (id.x < count)
        found[id.x] = cube.SampleLevel(reading, directions[id.x].xyz, directions[id.x].w);
}
