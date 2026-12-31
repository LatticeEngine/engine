// Paints a triangle of the interface (ADR-0029, section 7). The colour is already multiplied by its alpha.
Texture2D<float> letters : register(t0);   // how much each pixel is covered; the first one is always full

float4 main(float4 color : COLOR, float2 imagePosition : IMAGE_POSITION) : SV_Target
{
    return color * letters.Load(int3(imagePosition, 0));
}
