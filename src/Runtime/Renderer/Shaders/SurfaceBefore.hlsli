// What comes before the code of a surface (ADR-0021, section 5): the constants of the engine and the
// types a surface uses. lattice_add_surfaces compiles this file, then <Name>.surface.hlsl, then
// SurfaceAfter.hlsli, as one pixel shader. LatticeSurface.vs.hlsl includes it too.
//
// Slots: b3, t0 to t7 and s0 to s3 belong to the surface, all the others to the engine. The build
// refuses a surface that reads an engine slot: there, only names starting with Lattice are allowed.
#ifndef LATTICE_SURFACE_BEFORE_HLSLI
#define LATTICE_SURFACE_BEFORE_HLSLI

// The same bytes as in Private/include/Renderer/SurfaceConstants.h.

struct LatticeDirectionalLight
{
    float3 toLight;       // of length 1
    uint   firstShadowMap;   // its first map, in LatticeShadowMaps
    float3 illuminance;   // on a surface facing it, in lux, times the exposure
    uint   shadowMapCount;   // 0: it has no shadows
    float  sourceSize;    // its radius seen from 1 metre: 0 gives hard shadows
    float3 padding;
};

// Once per frame.
cbuffer LatticeFrame : register(b0)
{
    float4x4 latticeViewProjection;
    float3   latticeEye;             // where the camera is, in the world
    float    latticeExposure;        // what light is multiplied by, from the EV100 of the camera
    float3   latticeAmbientSky;      // in lux, times the exposure
    uint     latticeDirectionalLightCount;
    float3   latticeAmbientGround;   // in lux, times the exposure
    float    latticePixelSize;       // the size of a pixel, in metres, 1 metre in front of the camera
    LatticeDirectionalLight latticeDirectionalLights[4];
    // Without the jitter of the temporal anti-aliasing, which latticeViewProjection has (ADR-0023):
    // where a point is in this image, and where it was in the previous one.
    float4x4 latticeStillViewProjection;
    float4x4 latticePreviousViewProjection;
    float    latticeShadowDistance;  // from the camera: no shadow of a directional light beyond
    uint     latticeShadowSamples;   // for each soft edge
    uint     latticeShadowTurn;      // changes the samples from an image to the next
    uint     latticeHasSky;          // 0: the sky gives no light
    float3   latticeSkyIlluminance;  // of the sun above the air, in lux, times the exposure: what the sky is multiplied by
    // The screen reflections (ADR-0025, section 5).
    uint     latticeReflectionSteps;         // of a ray; 0: there are none
    float2   latticeSceneSize;               // in pixels
    float    latticeMaxReflectionRoughness;  // above, a surface only reflects the sky
    float    latticeReflectionExposure;      // the exposure of this image / the one of the image before
    float2   latticeDepthToDistance;         // distance = y / (depth - x)
    uint     latticeDepthLevels;             // of LatticeDepthPyramid
    uint     latticePadding;
};

// Once per object.
cbuffer LatticeObject : register(b1)
{
    float4x4 latticeWorld;
    float4x4 latticeNormalMatrix;   // turns normals: the inverse transpose of latticeWorld, up to a factor
    float4x4 latticePreviousWorld;  // the one of the previous image
    float    latticeSide;           // -1 for a mirror, which turns the triangles over; 1 for the others
    float    latticeAlphaCutoff;    // of its material, if it is masked: below it, there is a hole
    float2   latticeObjectPadding;
};

// Where a vertex is, in the world and on the screen. The objects are drawn twice, first for their depth,
// and only the same depth is kept the second time (ADR-0023, section 3): precise makes every shader
// that calls this compute the same bits.
void latticePlace(float3 position, out float4 worldPosition, out float4 clipPosition)
{
    precise const float4 inWorld = mul(latticeWorld, float4(position, 1.0));
    precise const float4 onScreen = mul(latticeViewProjection, inWorld);
    worldPosition = inWorld;
    clipPosition = onScreen;
}

// A point light, or a spot.
struct LatticeLocalLight
{
    float3 position;
    float  inverseSquareRange;
    float3 intensity;     // in candelas, times the exposure
    float  coneScale;     // with coneOffset, 1 inside the inner cone and 0 outside the outer one
    float3 toLight;       // against the direction of a spot, of length 1
    float  coneOffset;
    uint   firstShadowMap;  // its first map, in LatticeShadowMaps
    uint   shadowMapCount;  // 0: it has no shadows; 1 for a spot, 6 for a point light
    float  sourceRadius;    // in metres: 0 gives hard shadows
    uint   padding;
};

// Once per object: the lights that give it the most light.
cbuffer LatticeLocalLights : register(b2)
{
    LatticeLocalLight latticeLocalLights[8];
    uint latticeLocalLightCount;
};

// From the vertex shader to the pixel shader. SV_Position comes last: a pixel shader may leave it out.
struct LatticeInterpolants
{
    float3 worldPosition : WORLDPOSITION;
    float3 normal        : NORMAL;
    float2 uv            : TEXCOORD;
    float4 tangent       : TANGENT;
    float4 position      : SV_Position;
};

// What a surface knows about the point to colour.
struct SurfaceInput
{
    float3 worldPosition;   // in metres
    float3 normal;          // of the mesh, in the world, of length 1, on the side that is seen
    float2 uv;              // where in the image: (0, 0) is its top left corner
    float4 tangent;         // of the mesh, in the world, of any length: xyz is the right of the image, w the side of
                            // its top, 1 or -1 (ADR-0026, section 4). All 0 if the mesh has none
    float  side;            // 1 when the triangle is seen from the front, -1 from behind, for a two-sided material
};

// From what the vertex shader gives.
SurfaceInput latticeInput(LatticeInterpolants interpolants, bool isClockwise)
{
    SurfaceInput input;
    input.worldPosition = interpolants.worldPosition;
    input.side          = isClockwise == (latticeSide > 0.0) ? 1.0 : -1.0;
    input.normal        = normalize(interpolants.normal) * input.side;  // shorter than 1 between two vertices
    input.uv            = interpolants.uv;
    input.tangent       = interpolants.tangent;
    return input;
}

// What a surface describes: the material at this point, not its lighting.
struct Surface
{
    float3 baseColor;   // linear: the diffuse colour, or the reflection of a metal
    float  metallic;    // 0: not a metal, 1: a metal
    float  roughness;   // 0: a mirror, 1: rough
    float3 normal;      // in the world, of length 1
    float3 emissive;    // light the surface gives out, in cd/m2: about 100 for a screen, 10000 for a lamp
    float  occlusion;   // how much ambient light reaches this point: 1 is all of it
    float  alpha;       // for a masked material only: below its cutoff, there is a hole. In a shadow map, only uv is
                        // known: worldPosition, normal and tangent are 0
};

// A white, non-metallic, half rough surface with the normal of the mesh. Start from it: what is added
// to Surface later then keeps a good value.
Surface defaultSurface(SurfaceInput input)
{
    Surface result;
    result.baseColor = float3(1.0, 1.0, 1.0);
    result.metallic  = 0.0;
    result.roughness = 0.5;
    result.normal    = input.normal;
    result.emissive  = float3(0.0, 0.0, 0.0);
    result.occlusion = 1.0;
    result.alpha     = 1.0;
    return result;
}

// The normal, in the world, given by a pixel of a normal map:
//
//     result.normal = normalFromMap(input, normalMap.Sample(surfaceSampler, input.uv).rgb);
//
// The map is loaded as linear data. Its red leans the normal to the right of the image and its green to
// the top, as for glTF, Blender and Unity; the green of a map made for Unreal or DirectX is upside down.
// Its blue is not read: a normal has a length of 1, so the two others give it. A map of two channels
// (BC5) is then enough (ADR-0026, section 5).
// Seen from behind, a bump is a hollow: the whole normal is turned over (ADR-0026, section 7).
// Without a map, the default texture is white, which is not a normal: the one of the mesh is kept.
//
// The directions of the image come from the tangent of the mesh, the ones the map was made with
// (ADR-0026, section 4). Without one, they come from how the position and the coordinates change from one
// pixel to the next. After Morten Mikkelsen, "Bump Mapping Unparametrized Surfaces on the GPU" (2010).
float3 normalFromMap(SurfaceInput input, float3 texel)
{
    // Before any if: they compare neighbouring pixels, which must all compute them.
    const float3 positionX = ddx(input.worldPosition);
    const float3 positionY = ddy(input.worldPosition);
    const float2 uvX = ddx(input.uv);
    const float2 uvY = ddy(input.uv);

    if (all(texel.xy > 0.999))
        return input.normal;

    const float3 front = input.normal * input.side;     // of the side the map was made for
    float3 right;
    float3 top;
    if (any(input.tangent.xyz != 0.0))
    {
        // Between two vertices, it is no longer exactly on the surface.
        right = normalize(input.tangent.xyz - front * dot(front, input.tangent.xyz));
        top = cross(front, right) * input.tangent.w;
    }
    else
    {
        // The directions in which u and v grow the fastest along the surface. The sign makes them right
        // for a mirrored image as well.
        const float3 acrossY = cross(positionY, front);
        const float3 acrossX = cross(front, positionX);
        const float side = dot(positionX, acrossY) < 0.0 ? -1.0 : 1.0;
        const float3 alongU = (acrossY * uvX.x + acrossX * uvY.x) * side;
        const float3 alongV = (acrossY * uvX.y + acrossX * uvY.y) * side;
        const float squareU = dot(alongU, alongU);
        const float squareV = dot(alongV, alongV);

        // A mesh without coordinates has no directions either.
        if (squareU == 0.0 || squareV == 0.0)
            return input.normal;
        right = alongU * rsqrt(squareU);
        top = -alongV * rsqrt(squareV);     // v goes down in the image
    }

    // From [0, 1] to [-1, 1], with 128 out of 255 as an exact 0: a flat map then changes nothing.
    const float2 leaning = texel.xy * (255.0 / 127.0) - 128.0 / 127.0;
    const float straight = sqrt(saturate(1.0 - dot(leaning, leaning)));
    return normalize(right * leaning.x + top * leaning.y + front * straight) * input.side;
}

#endif
