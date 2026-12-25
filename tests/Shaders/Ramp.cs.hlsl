// image = image * scale + column + 0.5: it reads the texture it writes (ADR-0022, step 3).
cbuffer Settings : register(b0)
{
    float scale;
};
RWTexture2D<float> image : register(u0);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    image[id.xy] = image[id.xy] * scale + id.x + 0.5;
}
