// Copies pixels given by a test into an image, and their fourth number into a depth (ADR-0025, step 5).
cbuffer Settings : register(b0)
{
    uint width;
    uint height;
};
StructuredBuffer<float4> pixels : register(t0);
RWTexture2D<float4>      image  : register(u0);
RWTexture2D<float>       depth  : register(u1);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= width || id.y >= height)
        return;
    const float4 pixel = pixels[id.y * width + id.x];
    image[id.xy] = pixel;
    depth[id.xy] = pixel.w;
}
