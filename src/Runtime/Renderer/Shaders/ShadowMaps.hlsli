// The virtual shadow maps (ADR-0024). The same bytes as in Private/include/Renderer/ShadowMaps.h. The surfaces include
// this file: every name starts with lattice.
#ifndef LATTICE_SHADOW_MAPS_HLSLI
#define LATTICE_SHADOW_MAPS_HLSLI

static const float LATTICE_PAGE_TEXELS = 128.0;         // the side of a page

// An element of the page table: 0 for a page without a place.
static const uint LATTICE_PAGE_GIVEN = 1u << 31;        // its place: x in bits 0 to 7, y in bits 8 to 15
static const uint LATTICE_PAGE_ASKED = 1u << 30;        // between LatticeShadowAsk and LatticeShadowGive only
static const uint LATTICE_PAGE_TO_DRAW = 1u << 29;      // given in this frame, or something changed in it
static const uint LATTICE_SHADOW_COARSER = 9;          // the counter that tells how many levels coarser the shadows are
static const uint LATTICE_NO_PREVIOUS_MAP = 0xFFFFFFFF;

struct LatticeShadowMap
{
    float4x4 viewProjection;
    float    pageWidth;     // in metres; 1 metre away from the light for a point or a spot
    uint     firstPage;     // its place in the page table. The pages follow row by row, from the top left, then level by level
    uint     pages;         // its side, in pages. Each level has half the pages of the one before
    uint     levelCount;    // 1 for a map of a directional light
    uint     previousFirstPage;     // in the page table of the previous frame, or LATTICE_NO_PREVIOUS_MAP
    int      shiftX;        // page (x, y) was at (x + shiftX, y + shiftY) there
    int      shiftY;
    int      centerX;       // of a directional light: its centre, in pages of this level from the origin of the world
    int      centerY;       // y up
    uint     padding0;
    uint     padding1;
    uint     padding2;
};

// A point light or a spot, to find what it reaches.
struct LatticeShadowLight
{
    float3 position;
    float  range;
    float3 direction;       // of a spot
    float  cosOuter;        // -2 for a point light
    uint   firstMap;
    uint   mapCount;        // 1, or the 6 faces of a cube
    float  sourceRadius;    // in metres
    uint   padding;
};

struct LatticeShadowObject
{
    float4x4 world;
    float3   boxMin;        // in the world
    uint     indexCount;
    float3   boxMax;
    uint     firstIndex;
    int      baseVertex;
    uint     block;         // its vertex and index buffers
    uint     firstDraw;     // where the draws of this block are, and how many there can be
    uint     maxDraws;
    float    radius;        // of a sphere around the centre of the box that contains the object
    uint     padding0;
    uint     padding1;
    uint     padding2;
};

// An object in a page.
struct LatticeShadowInstance
{
    float4 toX;             // from the object to the page, times w: x from 0, on the left, to 1
    float4 toY;             // y from 0, at the top, to 1
    float4 toZ;             // the depth
    float4 toW;
    uint   place;           // of the page in the pool, as in the page table
    uint   padding0;
    uint   padding1;
    uint   padding2;
};

// The side of a level, in pages.
uint latticePagesAt(LatticeShadowMap map, uint level)
{
    return map.pages >> level;
}
// The place of a page in the page table. The levels before have 4 / 3 (pages^2 - side^2) pages.
uint latticePageIndex(LatticeShadowMap map, uint level, uint2 page)
{
    const uint side = latticePagesAt(map, level);
    return map.firstPage + (map.pages * map.pages - side * side) / 3 * 4 + page.y * side + page.x;
}

// Where a point is in a level, in pages from the top left, from its place in the clip space of the map.
float2 latticePlaceInLevel(LatticeShadowMap map, uint level, float4 clip)
{
    return float2(clip.x + clip.w, clip.w - clip.y) * (0.5 * latticePagesAt(map, level) / clip.w);
}
// Whether the map covers it.
bool latticeIsInLevel(LatticeShadowMap map, uint level, float2 place)
{
    return all(place >= 0.0) && all(place < float(latticePagesAt(map, level)));
}

// The face of a cube that a direction from its centre goes through. The same calculation as cubeFace in
// Private/include/Renderer/ShadowMaps.h.
uint latticeCubeFace(float3 direction)
{
    const float3 size = abs(direction);
    if (size.x >= size.y && size.x >= size.z)
        return direction.x >= 0.0 ? 0 : 1;
    if (size.y >= size.z)
        return direction.y >= 0.0 ? 2 : 3;
    return direction.z >= 0.0 ? 4 : 5;
}

// The level to read for a pixel of this size, in metres: the coarsest whose texels are not larger. firstPageWidth is the
// width of a page of the finest one there.
uint latticeWantedLevel(float pixelSize, float firstPageWidth, uint levelCount)
{
    return uint(clamp(floor(log2(pixelSize * LATTICE_PAGE_TEXELS / firstPageWidth)), 0.0, float(levelCount - 1)));
}

// --- Soft edges (section 6). A shadow is read on a disc around the point, seen from the light. ---

static const float LATTICE_FILTER_TEXELS = 32.0;    // the largest radius of a disc: for a wider one, a coarser level is read
static const float LATTICE_SUN_REACH     = 100.0;   // in metres: beyond, objects make edges as soft as from there

// The largest disc for a directional light, in metres. No object is further than the depth the map covers.
float latticeSunRadius(LatticeShadowMap map, float sourceSize)
{
    return sourceSize * min(LATTICE_SUN_REACH, 1.0 / length(map.viewProjection[2].xyz));
}
// The one for a point light or a spot, around a point it lights: for an object at a quarter of the way.
float latticeLocalRadius(float sourceRadius)
{
    return 3.0 * sourceRadius;
}
// The level where a disc of this radius fits in LATTICE_FILTER_TEXELS. firstPageWidth is as in latticeWantedLevel.
uint latticeWideLevel(float radius, float firstPageWidth, uint levelCount)
{
    const float texels = radius * LATTICE_PAGE_TEXELS / firstPageWidth;
    return uint(clamp(ceil(log2(max(texels, 1e-6) / LATTICE_FILTER_TEXELS)), 0.0, float(levelCount - 1)));
}

// From 0 to 1, different for each pixel and well spread among neighbours (interleaved gradient noise).
float latticeNoise(float2 pixel)
{
    return frac(52.9829189 * frac(dot(pixel, float2(0.06711056, 0.00583715))));
}
// Two directions at right angles to direction, of length 1 like it.
void latticeAxes(float3 direction, out float3 side, out float3 other)
{
    side = normalize(cross(direction, abs(direction.y) > 0.9 ? float3(1.0, 0.0, 0.0) : float3(0.0, 1.0, 0.0)));
    other = cross(direction, side);
}

#endif
