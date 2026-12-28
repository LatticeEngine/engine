// What comes after the code of a surface for its masked materials (ADR-0026, section 7), instead of
// SurfaceAfter.hlsli: a pixel whose alpha is below the cutoff is dropped, and nothing is lit. The compiler
// removes what the alpha does not need.
//
// lattice_add_surfaces compiles it twice: for the depth and the motion, then, with LATTICE_SHADOW, for the shadow
// maps.
#ifdef LATTICE_SHADOW

void main(float2 uv : TEXCOORD)
{
    SurfaceInput input = (SurfaceInput)0;   // the rest is not known there
    input.uv   = uv;
    input.side = 1.0;
    if (surface(input).alpha < latticeAlphaCutoff)
        discard;
}

#else
#include "MaskInterpolants.hlsli"
#include "Motion.hlsli"

float2 main(LatticeMaskInterpolants interpolants, bool isClockwise : SV_IsFrontFace) : SV_Target
{
    if (surface(latticeInput(interpolants.surface, isClockwise)).alpha < latticeAlphaCutoff)
        discard;
    return latticeMotion(interpolants.current, interpolants.previous);
}

#endif
