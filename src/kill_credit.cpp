// 2026-12-03: adapted in part from UA-Coop-Edition by Lukimator (commit 98e9c9e), GPL-2 (see src/kill_credit.h).
#include "kill_credit.h"

namespace KillCredit
{
const char *WhyName(uint8_t why)
{
    static const char *n[W_COUNT] = {"none", "driven", "projectile", "forces", "station", "enemy", "no killer",
                                     "cascade", "friendly", "other path"};
    return why < W_COUNT ? n[why] : "?";
}

const char *KindName(uint8_t kind)
{
    static const char *n[] = {"direct", "projectile", "mgun", "blast"};
    return kind <= K_BLAST ? n[kind] : "?";
}

Origin OriginOf(const Shooter &s, uint8_t kind)
{
    Origin o;
    o.kind = kind;
    if ( !s.present )
    {
        o.why = W_NO_KILLER;
        return o;
    }
    if ( !s.ours )
    {
        o.why = W_ENEMY;
        return o;
    }
    // The station itself is never a player's kill, even while a player sits in it: in their game a player who only
    // sat in the station got the kills its guns made by themselves (their note of 19/20-11). A player in one of the
    // station's guns drives that gun (user input on the gun): that is a direct drive.
    if ( s.station )
    {
        o.cls = C_FORCES;
        o.why = W_FORCES_STATION;
        return o;
    }
    // a guest's lease first: the host's player cannot drive the unit a guest drives (the lease refuses it)
    if ( s.leaseSlot >= 1 && s.leaseSlot < kSlots && s.leaseParticipant != 0 )
    {
        o.cls = C_PLAYER;
        o.slot = (uint8_t)s.leaseSlot;
        o.participant = s.leaseParticipant;
        o.why = kind == K_PROJECTILE ? W_PROJECTILE : W_DRIVEN;
        return o;
    }
    if ( s.hostDrives && s.hostParticipant != 0 )
    {
        o.cls = C_PLAYER;
        o.slot = 0;
        o.participant = s.hostParticipant;
        o.why = kind == K_PROJECTILE ? W_PROJECTILE : W_DRIVEN;
        return o;
    }
    o.cls = C_FORCES;
    o.why = s.gun ? W_FORCES_STATION : W_FORCES_AI;
    return o;
}

Origin Resolve(const Victim &v, const Origin &shot)
{
    Origin o = shot;
    // in their game the units that die with their station are no one's kill (_coopDiedWithHost)
    if ( v.cascade )
        o.why = W_CASCADE;
    else if ( !v.hostPath )
        o.why = W_OTHER_PATH;
    else if ( shot.cls != C_NOBODY && !v.hostile )
        o.why = W_FRIENDLY;
    else
        return o;
    o.cls = C_NOBODY;
    o.slot = kNoSlot;
    o.participant = 0;
    return o;
}

void Tally::Reset()
{
    *this = Tally();
}

int Tally::RowOf(uint32_t participant, uint8_t slot)
{
    if ( participant != 0 )
        for ( size_t i = 0; i < _rows.size(); i++ )
            if ( _rows[i].participant == participant )
            {
                if ( slot < kSlots )
                    _rows[i].slot = slot;   // shown only: the seat it is in now
                return (int)i;
            }
    if ( (int)_rows.size() < kIndividual || ((int)_rows.size() == kIndividual && participant == 0) )
    {
        Row r;
        r.slot = participant ? slot : kNoSlot;
        r.participant = participant;
        _rows.push_back(r);
        return (int)_rows.size() - 1;
    }
    // more participants than rows of their own: one "other players" row after them
    if ( (int)_rows.size() == kIndividual )
    {
        Row other;
        other.slot = kNoSlot;
        _rows.push_back(other);
    }
    return kMaxRows - 1;
}

void Tally::NoteParticipant(uint32_t participant, uint8_t slot, const std::string &name, bool present)
{
    if ( participant == 0 )
        return;
    const int r = RowOf(participant, slot);
    if ( _rows[r].participant != participant )
        return;   // counted in "other players"
    if ( !name.empty() )
        _rows[r].name = name;
    _rows[r].present = present;
}

uint32_t Tally::NoteKill(const Origin &credit, uint16_t victimType)
{
    Entry e;
    e.cls = credit.cls;
    e.why = credit.why < W_COUNT ? credit.why : W_NONE;
    e.vp = victimType;
    if ( credit.cls == C_PLAYER )
    {
        const int r = RowOf(credit.participant, credit.slot);
        e.row = (uint8_t)r;
        _rows[r].kills++;
        _rows[r].byType[victimType]++;
    }
    else if ( credit.cls == C_FORCES )
        _forces++;
    _why[e.why]++;
    if ( _entries.size() < kMaxEntries )
        _entries.push_back(e);
    return _ordinal++;
}

void Tally::NoteLoss(uint32_t participant, uint8_t slot)
{
    _rows[RowOf(participant, slot)].losses++;
}

uint8_t CreditCode(const Entry &e)
{
    if ( e.cls == C_PLAYER && e.row < Tally::kMaxRows )
        return e.row;
    return e.cls == C_FORCES ? kCreditForces : kCreditNobody;
}

void ReplayCount::Kill(const std::vector<uint8_t> &credits)
{
    if ( _seen < credits.size() )
    {
        const uint8_t c = credits[_seen];
        if ( c < _rows.size() )
            _rows[c]++;
        else if ( c == kCreditForces )
            _forces++;
    }
    _seen++;
}
}
