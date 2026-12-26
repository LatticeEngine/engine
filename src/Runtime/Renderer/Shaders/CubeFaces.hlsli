// The faces of a cube map, in the order of the three APIs: +X, -X, +Y, -Y, +Z, -Z (ADR-0025, section 6).
#ifndef LATTICE_CUBE_FACES_HLSLI
#define LATTICE_CUBE_FACES_HLSLI

// The direction of a point of a face, from -1 to 1, to the right and down. Of length 1.
float3 directionOf(uint face, float2 place)
{
    switch (face)
    {
    case 0:  return normalize(float3(1.0, -place.y, -place.x));
    case 1:  return normalize(float3(-1.0, -place.y, place.x));
    case 2:  return normalize(float3(place.x, 1.0, place.y));
    case 3:  return normalize(float3(place.x, -1.0, -place.y));
    case 4:  return normalize(float3(place.x, -place.y, 1.0));
    default: return normalize(float3(-place.x, -place.y, -1.0));
    }
}

#endif
