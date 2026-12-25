// What the passes that give the pages share (ADR-0024, sections 4 and 7). In order:
//   LatticeShadowAsk     each pixel asks for its pages, in the page table of this frame
//   LatticeShadowKeep    a page that had a place in the previous frame has it again
//   LatticeShadowCoarsen finds the pages needed with coarser shadows as well, and counts them
//   LatticeShadowForget  what changed marks the pages it touches: they must be drawn again
//   LatticeShadowClaim   each page that has a place tells it to this place
//   LatticeShadowSort    the places that no pixel needs, the free ones first, then the oldest
//   LatticeShadowGive    the pages without a place take them, in this order
#ifndef LATTICE_SHADOW_GIVING_HLSLI
#define LATTICE_SHADOW_GIVING_HLSLI
// The first precision whose pages fit in the pool is used, for all the lights (section 5).
#include "ShadowMaps.hlsli"

cbuffer Settings : register(b0)
{
    uint pageCount;     // of all the maps
    uint poolPages;     // the side of the pool, in pages
    uint sunMapCount;   // the maps of the directional lights come first
    uint mapCount;
    uint frame;
    uint previousFrame; // the one that filled the previous page table
    uint changeCount;
    uint isSorting;
    uint sunLevelCount; // the maps of each directional light
};

static const uint kSunPages   = 4096;       // of a map of a directional light
static const uint kLocalPages = 1365;       // of a map of a point or of a spot
static const uint kStamp = 16 * 4 * kSunPages + 512 * kLocalPages;  // after the last page: the frame that filled the table

// The counters.
static const uint kNeeded      = 0;         // the pages needed, for each precision from the finest
static const uint kMaxCoarser  = 4;
static const uint kTaken       = 5;         // the pages given a new place, without those of the coarsest levels
static const uint kAvailable   = 6;         // the places that no pixel needs
static const uint kUrgent      = 7;         // the pages of the coarsest levels that need a place
static const uint kUrgentTaken = 8;         // those given one
static const uint kCoarser     = LATTICE_SHADOW_COARSER;    // the precision of this frame
static const uint kUsed        = 10;        // its pages, at most as many as the pool has
static const uint kAges        = 65;
static const uint kSpareAge    = 64;        // of a place in use, that only a page of a coarsest level can take
static const uint kOfAge       = 12;        // how many places have each age
static const uint kSorted      = kOfAge + kAges;    // how many of them are sorted
static const uint kNeededShift = 16;        // bit 16 + n of a page: it is needed when everything is n levels coarser

struct Place
{
    uint page;          // the element of the page table that has it
    uint keptFrame;     // the last frame that page had it: if not this one, the place is free
    uint askedFrame;    // the last frame that asked for that page
    uint drawnFrame;    // the last frame that draws it
};
// Which map a page belongs to.
uint mapOf(uint index)
{
    const uint sunPages = sunMapCount * kSunPages;
    return index < sunPages ? index / kSunPages : sunMapCount + (index - sunPages) / kLocalPages;
}
// Whether a page is in the coarsest level of its light: the one read when all the others are missing.
bool isCoarsest(uint index)
{
    const uint map = mapOf(index);
    return map < sunMapCount ? map % max(sunLevelCount, 1) == sunLevelCount - 1 : (index - sunMapCount * kSunPages) % kLocalPages == kLocalPages - 1;
}
uint placeIndex(uint entry)
{
    return ((entry >> 8) & 0xFF) * poolPages + (entry & 0xFF);
}

#endif
