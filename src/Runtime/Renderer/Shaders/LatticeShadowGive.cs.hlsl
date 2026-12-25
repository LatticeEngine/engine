// Gives a place in the pool to each page needed that has none, as long as there are some (ADR-0024, section 4). Those of the
// coarsest levels come first, and can take the place of a finer page: a page that is missing falls back on them (section 5).
#include "ShadowGiving.hlsli"

StructuredBuffer<uint>    available : register(t0);     // the places, the first to take first
RWStructuredBuffer<uint>  table     : register(u0);
RWStructuredBuffer<uint>  counters  : register(u1);
RWStructuredBuffer<Place> places    : register(u2);

[numthreads(64, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (id.x == 0)
        table[kStamp] = frame;
    // The other threads can take the place of a page that already has one: it is never written here.
    if (id.x >= pageCount || table[id.x] != LATTICE_PAGE_ASKED)
        return;
    uint rank;
    uint limit = counters[kAvailable];
    if (isCoarsest(id.x))
    {
        InterlockedAdd(counters[kUrgentTaken], 1, rank);
        limit += counters[kOfAge + kSpareAge];
    }
    else
    {
        InterlockedAdd(counters[kTaken], 1, rank);
        rank += counters[kUrgent];
    }
    if (rank >= limit)
    {
        table[id.x] = 0;
        return;
    }
    const uint index = available[rank];
    if (places[index].keptFrame == frame)
        table[places[index].page] = 0;
    Place place;
    place.page = id.x;
    place.keptFrame = frame;
    place.askedFrame = frame;
    place.drawnFrame = frame;
    places[index] = place;
    table[id.x] = LATTICE_PAGE_GIVEN | LATTICE_PAGE_TO_DRAW | (index / poolPages) << 8 | (index % poolPages);
}
