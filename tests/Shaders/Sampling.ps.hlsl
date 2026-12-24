// Shows the texture at t0 through the sampler at s0 (ADR-0020).
Texture2D image : register(t0);
SamplerState smp : register(s0);

float4 main(float2 uv : TEXCOORD) : SV_Target
{
    return image.Sample(smp, uv);
}
