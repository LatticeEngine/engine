// The tiny mirrors that make a surface, for the shaders that prepare the light of the sky (ADR-0025, section 4).
#ifndef LATTICE_REFLECTIONS_HLSLI
#define LATTICE_REFLECTIONS_HLSLI

// The point number i of count, spread evenly over a square: Hammersley.
float2 spreadPoint(uint i, uint count)
{
    return float2((i + 0.5) / count, reversebits(i) * 2.3283064365386963e-10);   // divided by 2^32
}

// The direction of a tiny mirror around +z, chosen as often as GGX says there are some. alpha is the roughness, squared.
float3 tinyMirror(float2 place, float alpha)
{
    const float square = (1.0 - place.x) / (1.0 + (alpha * alpha - 1.0) * place.x);   // of its cosine
    const float side = sqrt(max(1.0 - square, 0.0));
    const float turn = 2.0 * 3.14159265 * place.y;
    return float3(cos(turn) * side, sin(turn) * side, sqrt(square));
}

#endif
