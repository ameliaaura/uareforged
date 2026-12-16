#ifndef HANDOVER_RULE_H_INCLUDED
#define HANDOVER_RULE_H_INCLUDED

// When a host station is destroyed, its owner's sectors go to the killer unless the owner still has another
// station (NC_STACK_ypaworld::ypaworld_func177). Only a station that is really there counts: alive or still
// forming. A wreck (dead, or in its death sequence) of the same owner does not keep the sectors. Pure, no game
// headers: tests/handover_rule_test.cpp.

namespace Handover
{

struct Station
{
    bool isStation; // a host station (BACT_TYPES_ROBO)
    bool isSelf;    // the station that is being destroyed
    int owner;
    bool dead;      // status BACT_STATUS_DEAD
    bool dying;     // death sequence started (BACT_STFLAG_DEATH1 or BACT_STFLAG_DEATH2)
};

inline bool KeepsSectors(const Station &other, int destroyedOwner)
{
    return other.isStation && !other.isSelf && other.owner == destroyedOwner && !other.dead && !other.dying;
}

// A sector hit from another machine names the sector's owner as that machine saw it. A hit sent before that machine
// learnt of a station's death can arrive after this machine handed the dead owner's sectors over; the sender hands
// them over too once it learns, so the hit's owner is the one the sectors went to here (following a later hand-over
// of that owner too). handedTo[o] = 0: owner o's sectors were not handed over.
template <int N>
inline int LateHitOwner(int sectOwner, const int (&handedTo)[N])
{
    for (int hops = 0; hops < N && sectOwner > 0 && sectOwner < N && handedTo[sectOwner]; hops++)
        sectOwner = handedTo[sectOwner];
    return sectOwner;
}

}

#endif
