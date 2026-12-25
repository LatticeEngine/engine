// Sorts the places of the pool that can be taken: the free ones, then those whose page was not asked for since the longest
// time (ADR-0024, section 7), and last those in use, for the coarsest levels only. Two dispatches: the first one counts the places of each age, the second one puts each place
// after the older ones.
#include "ShadowGiving.hlsli"

RWStructuredBuffer<uint>  counters  : register(u1);
RWStructuredBuffer<Place> places    : register(u2);
RWStructuredBuffer<uint>  available : register(u3);

[numthreads(64, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= poolPages * poolPages)
        return;
    const Place place = places[id.x];
    uint age = 0;       // 0 for a free place, then from the oldest to the most recent
    if (place.keptFrame == frame)
    {
        age = kSpareAge - min(frame - place.askedFrame, kSpareAge - 1);
        if (age == kSpareAge && isCoarsest(place.page))
            return;
    }
    if (isSorting == 0)
    {
        InterlockedAdd(counters[kOfAge + age], 1);
        if (age != kSpareAge)
            InterlockedAdd(counters[kAvailable], 1);
        return;
    }
    uint rank;
    InterlockedAdd(counters[kSorted + age], 1, rank);
    for (uint i = 0; i < age; ++i)
        rank += counters[kOfAge + i];
    available[rank] = id.x;
}
