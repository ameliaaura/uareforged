#ifndef RELATIONS_H_INCLUDED
#define RELATIONS_H_INCLUDED

#include <cstdint>

// Who is friendly with whom. One rule for the whole simulation and interface: every place that asks
// "is that unit, sector or station on my side?" asks here instead of comparing owners.
//
// The default is the 1998 rule: every owner is friendly only with itself, so Friendly(a, b) is exactly
// a == b, Stance() is +1 or -1 and SightMask() is the owner's own view bit. Nothing in a normal game
// changes it; it is reset at every mission start. An alliance makes two owners friendly both ways:
//   - they do not pick each other as targets and do not take each other's sectors;
//   - they see what the other sees (SightMask);
//   - fire between them works as fire on one's own units does (blast damage hurts, no aiming);
//   - each keeps its own energy, power stations and sectors (Stance() == 0 on an ally's sector: no
//     gain, no drain).
// Sites that mean ownership (my squads, my energy, the machine that owns a unit in a network game)
// keep comparing owners; the list with the reason for each is in the alliance evidence.
namespace Relations
{
enum { MAX_OWNERS = 8 };

// bit b of g_friends[a]: b is friendly with a (a is always friendly with itself)
extern uint8_t g_friends[MAX_OWNERS];
extern bool g_any;                  // some alliance is set (false = the 1998 rule: callers may take the old path)

void Reset();                       // the 1998 rule: every owner is only its own friend
bool SetAllied(int a, int b);       // both ways; refuses owner 0 (neutral), a == b and out of range
bool AnyAlliance();                 // some owner has a friend other than itself (recomputed from the table)
inline bool Any() { return g_any; } // the same, cached: cheap enough for hot loops

// exactly a == b while no alliance is set (any values, in range or not)
inline bool Friendly(int a, int b)
{
    if ( a == b )
        return true;
    if ( !g_any || (unsigned)a >= MAX_OWNERS || (unsigned)b >= MAX_OWNERS )
        return false;
    return ((g_friends[a] >> b) & 1) != 0;
}

// friendly but not the same owner
inline bool Allied(int a, int b)
{
    return a != b && Friendly(a, b);
}

// +1 own, 0 ally, -1 anyone else (owner 0 included): for gains and drains that stay per owner
inline int Stance(int me, int other)
{
    if ( me == other )
        return 1;
    return Friendly(me, other) ? 0 : -1;
}

// view bits of every owner whose sight this owner shares (its own bit included); the cell view
// masks hold one bit per owner (yw.h cellArea::view_mask)
inline int32_t SightMask(int owner)
{
    if ( !g_any || (unsigned)owner >= MAX_OWNERS )
        return (int32_t)1 << owner;     // as cellArea::ViewMask always did
    return g_friends[owner];
}
}

#endif
