// Paints a triangle of the interface that shows an image (ADR-0029, section 7). The colour is already multiplied by its alpha.
Texture2D image : register(t0);
SamplerState smooth : register(s0);

float4 main(float4 color : COLOR, float2 imagePosition : IMAGE_POSITION) : SV_Target
{
    const float4 pixel = image.Sample(smooth, imagePosition);
    return color * float4(pixel.rgb * pixel.a, pixel.a);
}
