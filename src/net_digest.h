#ifndef UA_NET_DIGEST_H
#define UA_NET_DIGEST_H

// State summary of a network game. Each machine simulates only its own station; everything else is a copy built from
// messages, and a copy that drifts used to be noticed only when a unit went missing. Every 10 s of mission each
// machine now sends what it sees (units and station energy per owner, sectors per owner); the receiver compares that
// with its own view:
//   - the SENDER's own units and station energy: the sender is the authority (it simulates them), so a difference
//     means this machine's copy drifted; twice in a row -> ask the sender for its whole structure (the existing
//     "request update" path);
//   - sectors per owner: every machine computes them itself, so a difference means the two views split (logged and
//     counted; a fix belongs to the dead-station clean-up work).
// In a shared-station session (src/net_shared.h) the host simulates EVERY owner: a guest compares the host's
// summary on the units and energy of all owners (CompareMask with every owner), the host compares a guest's on
// sectors only (the guest simulates nothing: mask 0).
// The tolerances cover what is legitimately in flight between two summaries (a squad being built, a sector changing
// hands in the same second).
// No engine headers: tests/net_digest_test.cpp checks it on its own.

#include <cstdint>
#include <cstdlib>

namespace NetDigest {

constexpr int kOwners = 8;
constexpr uint32_t kIntervalMs = 10000;

struct State
{
    int units[kOwners] = {0};
    int sectors[kOwners] = {0};
    int energy[kOwners] = {0};
};

struct Tolerance
{
    int units = 3;            // or unitsPct of the larger count, whichever is more
    int unitsPct = 5;
    int sectors = 3;
    int energy = 1000;        // or energyPct of the larger value
    int energyPct = 10;
};

enum : uint8_t
{
    DIFF_NONE = 0,
    DIFF_UNITS = 1,
    DIFF_ENERGY = 2,
    DIFF_SECTORS = 4
};

struct Result
{
    uint8_t diff = DIFF_NONE;    // what differs beyond the tolerance
    int sectorOwner = -1;        // the first owner whose sectors differ
    int unitOwner = -1;          // the first owner whose units or energy differ
    bool InStep() const { return diff == DIFF_NONE; }
};

inline bool Near(int a, int b, int abs, int pct)
{
    // in 64 bits: received values can be anywhere in the int range
    const long long d = std::llabs((long long)a - (long long)b);
    const long long aa = std::llabs((long long)a), bb = std::llabs((long long)b);
    const long long big = aa > bb ? aa : bb;
    return d <= abs || d * 100 <= big * pct;
}

// mine = this machine's view, theirs = a summary received from another machine; authMask = the owners that machine
// simulates (bit o = owner o): their units and energy are compared, sectors always
inline Result CompareMask(const State &mine, const State &theirs, uint32_t authMask, const Tolerance &t = Tolerance())
{
    Result r;
    for (int o = 0; o < kOwners; o++)
    {
        if ( !(authMask & (1u << o)) )
            continue;
        bool off = false;
        if ( !Near(mine.units[o], theirs.units[o], t.units, t.unitsPct) )
        {
            r.diff |= DIFF_UNITS;
            off = true;
        }
        if ( !Near(mine.energy[o], theirs.energy[o], t.energy, t.energyPct) )
        {
            r.diff |= DIFF_ENERGY;
            off = true;
        }
        if ( off && r.unitOwner < 0 )
            r.unitOwner = o;
    }
    for (int o = 0; o < kOwners; o++)
    {
        if ( std::abs(mine.sectors[o] - theirs.sectors[o]) > t.sectors )
        {
            r.diff |= DIFF_SECTORS;
            if ( r.sectorOwner < 0 )
                r.sectorOwner = o;
        }
    }
    return r;
}

// versus: the machine that sent the summary simulates only its own owner
inline Result Compare(const State &mine, const State &theirs, int senderOwner, const Tolerance &t = Tolerance())
{
    const uint32_t mask = (senderOwner > 0 && senderOwner < kOwners) ? (1u << senderOwner) : 0u;
    return CompareMask(mine, theirs, mask, t);
}

// Per sender: a copy is "drifted" only when two summaries in a row disagree on the sender's own units or energy
// (one summary can meet a squad half-built). Returns true when an update should be requested now.
struct Tracker
{
    int strikes[kOwners] = {0};
    uint32_t inStep = 0, outOfStep = 0, resyncs = 0, sectorSplits = 0;

    bool Feed(int senderOwner, const Result &r)
    {
        if ( r.InStep() )
            inStep++;
        else
            outOfStep++;
        if ( r.diff & DIFF_SECTORS )
            sectorSplits++;
        if ( senderOwner <= 0 || senderOwner >= kOwners )
            return false;
        if ( r.diff & (DIFF_UNITS | DIFF_ENERGY) )
        {
            if ( ++strikes[senderOwner] >= 2 )
            {
                strikes[senderOwner] = 0;
                resyncs++;
                return true;
            }
        }
        else
            strikes[senderOwner] = 0;
        return false;
    }
};

}

#endif
