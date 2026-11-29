#ifndef SITUATION_ANALYZER_LOGIC_H
#define SITUATION_ANALYZER_LOGIC_H

#include <cstdint>

// Pure decisions of the situation analyzer (src/world/analyzer.cpp), kept free of the
// world so they can be tested without game data.
namespace World
{
namespace AnalyzerLogic
{

// The player's strongest power station: the entry with the highest EffectivePower among
// those whose sector the player owns (the first one wins a tie), or nullptr if the player
// owns none. The map is walked by reference so the result points at the real entry.
template <typename StationMap, typename IsOwn>
const typename StationMap::mapped_type *StrongestOwnStation(const StationMap &stations, IsOwn isOwn)
{
    const typename StationMap::mapped_type *maxPwr = nullptr;
    for (const auto &it : stations)
    {
        if (it.second.pCell && isOwn(it.second)
         && (!maxPwr || maxPwr->EffectivePower < it.second.EffectivePower))
            maxPwr = &it.second;
    }
    return maxPwr;
}

// "Conquer and stabilize land": true while the player owns less than three quarters of the
// sectors they can see (or owns none at all).
inline bool FewOwnSectors(int32_t owned, int32_t seen)
{
    if (owned <= 0 || seen <= 0)
        return true;
    return ((float)owned) / ((float)seen) < 0.75f;
}

}
}

#endif
