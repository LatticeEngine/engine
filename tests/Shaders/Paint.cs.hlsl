// Red says the column and green the row of each pixel, from 0 to 255 (ADR-0022, step 3).
cbuffer Settings : register(b0)
{
    float blue;
};
RWTexture2D<float4> image : register(u1);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    image[id.xy] = float4(id.x / 255.0, id.y / 255.0, blue, 1.0);	// outside the image, nothing is written
}
