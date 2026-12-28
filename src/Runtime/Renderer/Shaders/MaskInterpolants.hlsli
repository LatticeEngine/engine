// From LatticeMotionMask.vs.hlsl to SurfaceMask.hlsli.
#ifndef LATTICE_MASK_INTERPOLANTS_HLSLI
#define LATTICE_MASK_INTERPOLANTS_HLSLI
#include "SurfaceBefore.hlsli"

struct LatticeMaskInterpolants
{
    float4 current  : CURRENT;    // on the screen, without the jitter
    float4 previous : PREVIOUS;   // the same in the previous image
    LatticeInterpolants surface;
};

#endif
