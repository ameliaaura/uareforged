#ifndef BLAST_AREA_H_INCLUDED
#define BLAST_AREA_H_INCLUDED

// The rock sled's blast (NC_STACK_ypacar::DoKamikaze) on units: every sector the blast can reach, in every
// direction around the sled's own sector, and every unit in them within the blast's radius. Pure, no game
// headers: tests/blast_area_test.cpp.

#include <cmath>
#include <utility>
#include <vector>

namespace BlastArea
{

// how many sectors out from its own sector a blast of this radius can reach (0: only its own sector)
inline int SectorReach(double radius, double sectorLen)
{
    if ( !(radius > 0.0) || !(sectorLen > 0.0) )
        return 0;
    return (int)std::ceil(radius / sectorLen);
}

// every sector offset (dx, dy) within the reach, each once, its own sector (0, 0) included
inline std::vector< std::pair<int, int> > Offsets(int reach)
{
    std::vector< std::pair<int, int> > out;
    for (int dy = -reach; dy <= reach; dy++)
        for (int dx = -reach; dx <= reach; dx++)
            out.push_back(std::make_pair(dx, dy));
    return out;
}

// a unit at this distance from the blast is hit (a unit exactly at the radius is)
inline bool InRange(double dist, double radius)
{
    return dist <= radius;
}

}

#endif
