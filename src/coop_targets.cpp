// 2026-12-06: contains code adapted in part from UA-Coop-Edition by Lukimator (commit 98e9c9e), GPL-2 (see
// src/coop_targets.h for what, and how this differs).
//
// The engine side of src/coop_targets.h: the host's table of the shared squads' targets and routes, its pages, and a
// guest's cache of them. Everything here is inert outside a shared-station mission (g_on is false there).
#include "coop_targets.h"

#include <SDL2/SDL.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>

#include "coop_control.h"
#include "coop_flow_net.h"
#include "fmtlib/printf.h"
#include "net_msgcheck.h"
#include "net_seats.h"
#include "order_queue.h"
#include "remote_orders.h"
#include "shared_play.h"
#include "yw.h"
#include "yw_net.h"
#include "ypabact.h"
#include "yparobo.h"

namespace CoopTargets
{
bool g_guest = false;
uint32_t g_drawKey = 0;

namespace
{
bool g_on = false;

// host
HostTable s_table;
std::vector<Rec> s_fresh, s_dirty, s_keySnap, s_seatSnap;
uint32_t s_keyNum = 0;                     // the numbers' allocator (broadcast keyframes and repairs to one seat)
uint32_t s_keyBcast = 0;                   // the broadcast keyframe going out keeps its own number: a repair in between
                                           // never renumbers it
uint32_t s_keySerial = 0, s_lastKey = 0, s_lastNetSend = 0;
uint16_t s_keyPage = 0, s_keyPages = 0;   // the keyframe going out (0 pages: none)
bool s_keyPartial = false;
size_t s_keyPos = 0, s_keyRotate = 0;      // a table too large for one keyframe: where the next partial one starts
size_t s_repairRotate = 0;                 // ... and the next partial repair to one seat (its own cursor)
// per seat, its last route click the host ran (or refused): the next click of the same hold is checked against it
struct SeatEdit
{
    bool valid = false, ok = false;
    uint32_t squad = 0;
    uint16_t seqLow = 0, tagAfter = 0;
};
SeatEdit s_seatEdit[8];
bool s_keyNow = false;                     // a keyframe at the next send (a join)
uint8_t s_askMask = 0;                     // seats that asked: a whole keyframe to each of them, reliable
uint32_t s_askHeard[NetSeats::kSeats] = {0};
uint32_t s_pagesSent = 0, s_deltasSent = 0, s_capped = 0, s_repairs = 0, s_heldSends = 0, s_lastHeldSend = 0;
bool s_tableCapped = false;
uint8_t s_buf[kMaxPayload];
size_t s_pageCap = kMaxPayload;            // test builds: smaller pages (UA_TGT_TEST "pagecap")
int s_pagesPerSend = kPagesPerSend;        // test builds: fewer keyframe pages per send ("batch")

// guest
Mirror s_mirror;
Pending s_pending;
bool s_holdReset = false;                  // the interface's Shift hold starts over at its next click (a refused or
                                           // undecidable route click)
uint32_t s_joinFloor = 0;                  // the join's floor (kJoinExt), until the seed takes it
std::vector<Rec> s_recs;
// every unit here by id (sorted). Built and refreshed only by the frame services (NetFrame, Frame), never by a draw;
// an object going away nulls its slot at once; a draw only reads it.
struct Slot
{
    uint32_t gid;
    NC_STACK_ypabact *u;
};
std::vector<Slot> s_index;
bool s_indexDirty = true;
uint32_t s_indexAt = 0;
uint32_t s_askAt = 0;                      // wall ms when this guest asks for a keyframe (0: no ask due)
uint32_t s_lastAsk = 0, s_lastService = 0, s_asks = 0;
uint32_t s_refused[V_REPEAT + 1] = {0};
uint32_t s_unknown = 0;                    // records for a unit not (yet) here: skipped
// draw-path counters (logged): lookups, index rebuilds (services only), its storage growing, objects gone
uint32_t s_lookups = 0, s_reindex = 0, s_indexGrow = 0, s_released = 0, s_dirtyLookups = 0;
#ifdef UA_TEST_HOOKS
uint32_t s_testLoseUntil = 0;              // test builds: deltas and page 1 of every keyframe lost until then
uint32_t s_testLost = 0;
uint32_t s_lossPct = 0, s_lossUntil = 0, s_lossSeed = 12345, s_lossDropped = 0, s_lossSeen = 0;   // random loss
uint32_t s_askEvery = 0, s_askEveryUntil = 0, s_askForced = 0;   // asks again and again (a repair between batches)
int s_race = 0;                            // the host's own route change just before the next guest route clicks
#endif

uint32_t Wall() { return SDL_GetTicks(); }

NC_STACK_ypabact *Station(NC_STACK_ypaworld *yw) { return yw ? yw->_userRobo : nullptr; }

bool Held() { return CoopFlowNet::Held() || CoopFlowNet::SnapshotHeld(); }

Bounds MapBounds(NC_STACK_ypaworld *yw)
{
    Bounds b;
    b.width = (uint32_t)std::max(0, yw->_mapSize.x);
    b.cells = b.width * (uint32_t)std::max(0, yw->_mapSize.y);
    b.maxX = (float)yw->_mapLength.x;
    b.maxZ = (float)yw->_mapLength.y;
    return b;
}

bool Dead(const NC_STACK_ypabact *u) { return !u || u->_status == BACT_STATUS_DEAD || (u->_status_flg & BACT_STFLAG_DEATH1); }

// a unit target is drawn only while alive and seen by the shared station's side (the map's own rule for unit icons)
bool Visible(NC_STACK_ypaworld *yw, const NC_STACK_ypabact *u)
{
    const NC_STACK_ypabact *st = Station(yw);
    if ( Dead(u) || !st )
        return false;
    return u->_owner == st->_owner || Orders::SideSees(yw, u, st->_owner);
}

// one target of a unit as the map draws it: a sector by the sector its point lies in, a unit by its id only
void TargetOf(NC_STACK_ypaworld *yw, const Bounds &b, int type, const NC_STACK_ypabact *unit, const cellArea *cell, const vec3d &pos,
              uint8_t *kind, uint32_t *id, float *x, float *z)
{
    *kind = K_NONE;
    *id = 0;
    *x = *z = 0;
    if ( type == BACT_TGT_TYPE_CELL && cell )
    {
        const float px = (float)pos.x, pz = (float)pos.z;
        const long cx = (long)std::floor(px / Bounds::kSector), cy = (long)std::floor(-pz / Bounds::kSector);
        if ( cx >= 0 && cy >= 0 && cx < yw->_mapSize.x && cy < yw->_mapSize.y )
        {
            const uint32_t idx = (uint32_t)(cy * yw->_mapSize.x + cx);
            if ( ValidTarget(K_CELL, idx, px, pz, b) )
            {
                *kind = K_CELL;
                *id = idx;
                *x = px;
                *z = pz;
            }
        }
    }
    else if ( type == BACT_TGT_TYPE_UNIT && unit && unit->_gid && Visible(yw, unit) )
    {
        *kind = K_UNIT;
        *id = unit->_gid;
    }
}

// what the map, the squad list and the route clicks need of one unit, from its own fields (the host's units; a
// joiner's units right after its mission state put them in); false = nothing. Routes are a squad leader's only.
bool RecOf(NC_STACK_ypaworld *yw, const Bounds &b, NC_STACK_ypabact *u, bool leader, Rec *r)
{
    *r = Rec();
    r->unit = u->_gid;
    TargetOf(yw, b, u->_primTtype, u->_primT.pbact, u->_primT.pcell, u->_primTpos, &r->pk, &r->pid, &r->px, &r->pz);
    TargetOf(yw, b, u->_secndTtype, u->_secndT.pbact, u->_secndT.pcell, u->_sencdTpos, &r->sk, &r->sid, &r->sx, &r->sz);
    // (a unit's two target fields share one union: a unit's id is only read for a unit target, a sector's for a
    // sector target, as the 1998 drawing reads them)
    const int n = std::min<int>(kMaxPoints, u->_waypoints_count);
    if ( leader && (u->_status_flg & BACT_STFLAG_WAYPOINT) && n > 0 )
    {
        bool ok = true;
        for ( int i = 0; i < n; i++ )
        {
            r->pts[i][0] = (float)u->_waypoints[i].x;
            r->pts[i][1] = (float)u->_waypoints[i].z;
            ok = ok && b.Point(r->pts[i][0], r->pts[i][1]);
        }
        if ( ok )
        {
            r->rcount = (uint8_t)n;
            r->rflags = (uint8_t)(R_ROUTE | ((u->_status_flg & BACT_STFLAG_WAYPOINTCCL) ? R_LOOP : 0));
            r->current = (int16_t)std::max(0, std::min<int>(n, u->_current_waypoint));
        }
    }
    if ( !r->rcount )
        memset(r->pts, 0, sizeof(r->pts));
    if ( u->_primTtype == BACT_TGT_TYPE_UNIT || (leader && u->_m_cmdID != 0) )
        r->rflags |= R_ATTACK;
    if ( u->_primTtype != BACT_TGT_TYPE_NONE )
        r->rflags |= R_PRIM;
    if ( u->_secndTtype != BACT_TGT_TYPE_NONE )
        r->rflags |= R_SEC;
    return !r->Empty();
}

// every unit of the shared station's tree (leaders and their units, alive; station guns left out), sorted by id
void Capture(NC_STACK_ypaworld *yw, std::vector<Rec> *out, bool *capped)
{
    out->clear();
    *capped = false;
    NC_STACK_ypabact *st = Station(yw);
    if ( !st )
        return;
    const Bounds b = MapBounds(yw);
    Rec r;
    for ( NC_STACK_ypabact *c : st->_kidList )
    {
        if ( c->_bact_type == BACT_TYPES_GUN || c->_status == BACT_STATUS_DEAD )
            continue;
        if ( RecOf(yw, b, c, true, &r) )
        {
            if ( out->size() < kMaxEntries )
                out->push_back(r);
            else
                *capped = true;
        }
        for ( NC_STACK_ypabact *k : c->_kidList )
            if ( k->_status != BACT_STATUS_DEAD && RecOf(yw, b, k, false, &r) )
            {
                if ( out->size() < kMaxEntries )
                    out->push_back(r);
                else
                    *capped = true;
            }
    }
    std::sort(out->begin(), out->end(), [](const Rec &a, const Rec &c) { return a.unit < c.unit; });
    out->erase(std::unique(out->begin(), out->end(), [](const Rec &a, const Rec &c) { return a.unit == c.unit; }), out->end());
}

// ---- the guest's lookup of units by id ----
void Reindex(NC_STACK_ypaworld *yw)
{
    const size_t cap = s_index.capacity();
    s_index.clear();
    for ( NC_STACK_ypabact *robo : yw->_unitsList )
    {
        s_index.push_back({robo->_gid, robo});
        for ( NC_STACK_ypabact *c : robo->_kidList )
        {
            s_index.push_back({c->_gid, c});
            for ( NC_STACK_ypabact *k : c->_kidList )
                s_index.push_back({k->_gid, k});
        }
    }
    std::sort(s_index.begin(), s_index.end(), [](const Slot &a, const Slot &b) { return a.gid < b.gid; });
    if ( s_index.capacity() != cap )
        s_indexGrow++;
    s_indexDirty = false;
    s_indexAt = Wall();
    s_reindex++;
}

// read only: a draw never rebuilds the index (a unit that came since the last service is found at the next one)
NC_STACK_ypabact *Resolve(uint32_t gid)
{
    if ( !gid )
        return nullptr;
    s_lookups++;
    if ( s_indexDirty )
        s_dirtyLookups++;
    auto it = std::lower_bound(s_index.begin(), s_index.end(), gid, [](const Slot &e, uint32_t g) { return e.gid < g; });
    // (an object recycled for another unit since the index was built has another id: not taken)
    return (it != s_index.end() && it->gid == gid && it->u && it->u->_gid == gid) ? it->u : nullptr;
}

// 1 = a leader or a unit of the shared station here (alive), 0 = not here (or dying), -1 = here in another tree
int SharedUnit(NC_STACK_ypaworld *yw, uint32_t gid)
{
    NC_STACK_ypabact *u = Resolve(gid);
    NC_STACK_ypabact *st = Station(yw);
    if ( !u )
        return 0;
    if ( !st || u == st || u->_bact_type == BACT_TYPES_GUN )
        return -1;
    if ( u->_parent == st || (u->_parent && u->_parent->_parent == st) )
        return u->_status == BACT_STATUS_DEAD ? 0 : 1;
    return -1;
}

#ifdef UA_TEST_HOOKS
// the records of the station's squad leaders here (the comparisons' "leaders digest"; units' records in "all")
uint32_t LeaderDigest(NC_STACK_ypaworld *yw, const std::vector<Rec> &v, size_t *n)
{
    static std::vector<Rec> leaders;
    leaders.clear();
    if ( NC_STACK_ypabact *st = Station(yw) )
        for ( NC_STACK_ypabact *c : st->_kidList )
        {
            if ( c->_bact_type == BACT_TYPES_GUN || c->_status == BACT_STATUS_DEAD )
                continue;
            auto it = std::lower_bound(v.begin(), v.end(), c->_gid, [](const Rec &r, uint32_t u) { return r.unit < u; });
            if ( it != v.end() && it->unit == c->_gid && !it->Empty() )
                leaders.push_back(*it);
        }
    std::sort(leaders.begin(), leaders.end(), [](const Rec &a, const Rec &b) { return a.unit < b.unit; });
    return Digest(leaders, n);
}
#endif

void Changed()
{
    g_drawKey = s_mirror.revision + 7919u * (s_pending.n + s_pending.unit);
}

#ifdef UA_TEST_HOOKS
std::string Describe(const Rec &r);
#endif

// ---- the host's pages ----
size_t PageFor(PageHead h, const std::vector<Rec> &recs, size_t pos, size_t *taken)
{
    size_t at = kPageHead, k = 0;
    while ( pos + k < recs.size() && at + recs[pos + k].Bytes() <= s_pageCap )
        at += EncodeRec(recs[pos + k++], s_buf + at);
    h.records = (uint16_t)k;
    EncodeHead(h, s_buf);
    *taken = k;
    return at;
}
size_t PagesOf(const std::vector<Rec> &recs, size_t from, size_t maxPages, size_t *end)
{
    size_t pages = 0, k = from;
    do
    {
        size_t at = kPageHead;
        while ( k < recs.size() && at + recs[k].Bytes() <= s_pageCap )
            at += recs[k++].Bytes();
        pages++;
    } while ( k < recs.size() && pages < maxPages );
    *end = k;
    return pages;
}

// the changes: at most kDeltaPagesPerSend pages; more than that and a keyframe carries them all at once
void SendDeltas(NC_STACK_ypaworld *yw)
{
    PageHead h;
    h.station = Station(yw)->_gid;
    h.serial = s_table.serial;
    size_t pos = 0;
    int pages = 0;
    while ( pos < s_dirty.size() )
    {
        if ( pages == kDeltaPagesPerSend )
        {
            s_keyNow = true;
            break;
        }
        size_t taken = 0;
        const size_t n = PageFor(h, s_dirty, pos, &taken);
        CoopControl::SendToActive(yw, kPageKind, s_buf, (uint16_t)n, false);
        s_pagesSent++;
        s_deltasSent++;
        pages++;
        pos += taken;
    }
}

// the table from the world now (also during a hold: a change made just before it is not lost); its changes sent
void Refresh(NC_STACK_ypaworld *yw)
{
    Capture(yw, &s_fresh, &s_tableCapped);
    if ( s_tableCapped )
        s_capped++;
    if ( s_table.Update(&s_fresh, &s_dirty) )
    {
        SendDeltas(yw);
#ifdef UA_TEST_HOOKS
        if ( s_dirty.size() <= 4 )
            for ( const Rec &r : s_dirty )
                printf("[TGT] t=%u host: unit %u serial %u:%s\n", yw->_timeStamp, r.unit, r.serial, Describe(r).c_str());
        else
            printf("[TGT] t=%u host: %zu units changed (serial %u)\n", yw->_timeStamp, s_dirty.size(), s_table.serial);
        fflush(stdout);
#endif
    }
    if ( !s_table.serial )
        s_table.serial = 1;   // (a page's serial is never 0)
}

// the records a keyframe carries: the whole table, or (a table larger than kMaxPages pages or capped) the next window
// of it as a partial keyframe
void KeyframeRecords(std::vector<Rec> *snap, bool *partial, size_t *rotate)
{
    size_t end = 0;
    const size_t pages = PagesOf(s_table.cur, 0, (size_t)kMaxPages + 1, &end);
    *partial = s_tableCapped || pages > kMaxPages;
    if ( !*partial )
    {
        *snap = s_table.cur;
        return;
    }
    if ( *rotate >= s_table.cur.size() )
        *rotate = 0;
    PagesOf(s_table.cur, *rotate, kMaxPages, &end);
    snap->assign(s_table.cur.begin() + (long)*rotate, s_table.cur.begin() + (long)end);
    *rotate = end >= s_table.cur.size() ? 0 : end;
}

void StartKeyframe(NC_STACK_ypaworld *yw)
{
    KeyframeRecords(&s_keySnap, &s_keyPartial, &s_keyRotate);
    s_keySerial = s_table.serial;
    s_keyBcast = s_keyNum = Next(s_keyNum);
    size_t end = 0;
    s_keyPages = (uint16_t)PagesOf(s_keySnap, 0, kMaxPages, &end);
    s_keyPage = 0;
    s_keyPos = 0;
    s_lastKey = Wall();
    s_keyNow = false;
#ifdef UA_TEST_HOOKS
    size_t nl = 0, na = 0;
    const uint32_t ld = LeaderDigest(yw, s_keySnap, &nl), ad = Digest(s_keySnap, &na);
    printf("[TGT] t=%u host: keyframe %u serial %u: %zu leaders, %zu units, %d pages%s; leaders digest %08x, all digest %08x\n",
           yw->_timeStamp, s_keyBcast, s_keySerial, nl, na, (int)s_keyPages, s_keyPartial ? " (partial)" : "", ld, ad);
    fflush(stdout);
#endif
    (void)yw;
}

void SendKeyframe(NC_STACK_ypaworld *yw)
{
    if ( !s_keyPages )
        return;
    PageHead h;
    h.station = Station(yw)->_gid;
    h.keyframe = s_keyBcast;
    h.serial = s_keySerial;
    h.count = s_keyPages;
    h.flags = (uint16_t)(PG_KEYFRAME | (s_keyPartial ? PG_PARTIAL : 0));
    for ( int i = 0; i < s_pagesPerSend && s_keyPage < s_keyPages; i++ )
    {
        h.index = s_keyPage;
        size_t taken = 0;
        const size_t n = PageFor(h, s_keySnap, s_keyPos, &taken);
        CoopControl::SendToActive(yw, kPageKind, s_buf, (uint16_t)n, false);
        s_pagesSent++;
        s_keyPos += taken;
        s_keyPage++;
    }
    if ( s_keyPage >= s_keyPages )
        s_keyPages = 0;
}

// a whole keyframe of its own to one seat, reliable: a repair that survives a lost page (an ask, a join)
void SendRepair(NC_STACK_ypaworld *yw, int seat)
{
    const NetSeats::Slot &sl = g_netShared.table.slots[seat];
    if ( !sl.Bound() || sl.state == NetSeats::JOINING || sl.provisional )
        return;   // a seat still joining gets nothing
    bool partial = false;
    KeyframeRecords(&s_seatSnap, &partial, &s_repairRotate);
    PageHead h;
    h.station = Station(yw)->_gid;
    h.keyframe = s_keyNum = Next(s_keyNum);
    h.serial = s_table.serial;
    size_t end = 0;
    h.count = (uint16_t)PagesOf(s_seatSnap, 0, kMaxPages, &end);
    h.flags = (uint16_t)(PG_KEYFRAME | (partial ? PG_PARTIAL : 0));
    size_t pos = 0;
    for ( uint16_t p = 0; p < h.count; p++ )
    {
        h.index = p;
        size_t taken = 0;
        const size_t n = PageFor(h, s_seatSnap, pos, &taken);
        CoopControl::SendToSeat(yw, seat, kPageKind, s_buf, (uint16_t)n, true);
        s_pagesSent++;
        pos += taken;
    }
    s_repairs++;
#ifdef UA_TEST_HOOKS
    size_t nl = 0, na = 0;
    const uint32_t ld = LeaderDigest(yw, s_seatSnap, &nl), ad = Digest(s_seatSnap, &na);
    printf("[TGT] t=%u host: keyframe %u serial %u: %zu leaders, %zu units, %d pages, to seat %d (reliable); leaders digest %08x, "
           "all digest %08x\n", yw->_timeStamp, h.keyframe, h.serial, nl, na, (int)h.count, seat, ld, ad);
    fflush(stdout);
#endif
}

void AskSoon(uint32_t inMs)
{
    const uint32_t at = Wall() + inMs;
    if ( !s_askAt || (int32_t)(at - s_askAt) < 0 )
        s_askAt = at ? at : 1;
}

bool OnPage(const CoopControl::Inbound &in)
{
    NC_STACK_ypaworld *yw = in.yw;
    if ( !g_on || !g_guest || !yw || !Station(yw) || in.msg.mission != SharedPlay::MissionNumber() )
        return false;
    PageHead h;
    Verdict v = DecodePage(in.msg.payload, in.msg.payloadBytes, MapBounds(yw), &h, &s_recs);
#ifdef UA_TEST_HOOKS
    if ( v == V_OK && s_testLoseUntil && (int32_t)(Wall() - s_testLoseUntil) < 0 && (!h.Keyframe() || h.index == 1) )
    {
        s_testLost++;
        return true;   // lost on the way (test builds: a lossy link)
    }
    if ( s_lossPct && (int32_t)(Wall() - s_lossUntil) < 0 )
    {
        s_lossSeen++;
        s_lossSeed = s_lossSeed * 1103515245u + 12345u;
        if ( ((s_lossSeed >> 16) % 100) < s_lossPct )
        {
            s_lossDropped++;
            return true;   // lost at random (test builds)
        }
    }
#endif
    if ( v == V_OK && h.station != Station(yw)->_gid )
        v = V_STATION;
    // every unit must be one of the shared tree here: checked for the whole page before anything changes (a unit of
    // another tree refuses the page); then a unit not here (yet, or dying) is left out: the next keyframe brings it
    for ( size_t i = 0; i < s_recs.size() && v == V_OK; i++ )
        if ( SharedUnit(yw, s_recs[i].unit) < 0 )
            v = V_FOREIGN;
    if ( v == V_OK )
    {
        size_t keep = 0;
        bool unknown = false;
        for ( size_t i = 0; i < s_recs.size(); i++ )
        {
            if ( SharedUnit(yw, s_recs[i].unit) == 0 && !s_recs[i].Empty() )
            {
                s_unknown++;
                unknown = true;
            }
            else
                s_recs[keep++] = s_recs[i];
        }
        s_recs.resize(keep);
#ifdef UA_TEST_HOOKS
        const uint32_t keyframesBefore = s_mirror.keyframes;
#endif
        v = s_mirror.Take(h, s_recs, Wall());
        if ( v == V_OK && unknown && !h.Keyframe() )
            AskSoon(300);   // (a keyframe that lacks it is not asked again: the next one comes)
#ifdef UA_TEST_HOOKS
        if ( v == V_OK && s_mirror.keyframes != keyframesBefore )
        {
            size_t nl = 0, na = 0;
            int newer = 0;
            for ( const Rec &r : s_mirror.entries )
                newer += Newer(r.serial, s_mirror.base) ? 1 : 0;
            const uint32_t ld = LeaderDigest(yw, s_mirror.entries, &nl), ad = Digest(s_mirror.entries, &na);
            printf("[TGT] t=%u guest: keyframe %u serial %u shown%s: %zu leaders, %zu units; leaders digest %08x, all digest %08x; %d "
                   "entries newer than it\n", yw->_timeStamp, s_mirror.shownKeyframe, h.serial, h.Partial() ? " (partial)" : "", nl, na,
                   ld, ad, newer);
            fflush(stdout);
        }
#endif
    }
    if ( v != V_OK )
    {
        s_refused[v]++;
#ifdef UA_TEST_HOOKS
        if ( v != V_REPEAT && v != V_OLD )
            printf("[TGT] t=%u guest: a target page refused: %s\n", yw->_timeStamp, VerdictName(v));
#endif
        return v == V_REPEAT || v == V_OLD;   // (a repeat is still the host heard)
    }
    Changed();
    return true;
}

bool OnAsk(const CoopControl::Inbound &in)
{
    if ( !g_on || g_guest || !g_netShared.Host() || !NetSeats::GuestSeat(in.seat) || in.msg.payloadBytes != kAskBytes ||
         in.msg.mission != SharedPlay::MissionNumber() || Get32(in.msg.payload) != 0 )
        return false;
    const NetSeats::Slot &sl = g_netShared.table.slots[in.seat];
    if ( sl.state == NetSeats::JOINING || sl.provisional )
        return true;   // a seat still joining gets nothing (its keyframe follows its commit)
    const uint32_t now = Wall();
    if ( s_askHeard[in.seat] && (uint32_t)(now - s_askHeard[in.seat]) < kAskGapMs )
        return true;
    s_askHeard[in.seat] = now ? now : 1;
    s_askMask |= (uint8_t)(1u << in.seat);
#ifdef UA_TEST_HOOKS
    printf("[TGT] t=%u host: seat %d asked for the targets: a whole keyframe to it at the next send\n", in.yw->_timeStamp, in.seat);
    fflush(stdout);
#endif
    return true;
}

void Register()
{
    static bool done = false;
    if ( done )
        return;
    done = true;
    NetMsgCheck::ControlKind k;
    k.kind = kPageKind;
    k.version = 1;
    k.minPayload = kPageHead;
    k.maxPayload = (uint16_t)kMaxPayload;
    k.phases = NetMsgCheck::PB_MISSION;
    k.direction = NetMsgCheck::DIR_HOST_TO_GUEST;
    k.missionBound = true;
    k.reliable = false;   // (a repair to one seat goes reliable)
    k.name = "target page";
    if ( !CoopControl::Register(k, OnPage) )
        printf("[TGT] the target page control kind %d could not be registered\n", (int)kPageKind);
    k = NetMsgCheck::ControlKind();
    k.kind = kAskKind;
    k.version = 1;
    k.minPayload = k.maxPayload = kAskBytes;
    k.phases = NetMsgCheck::PB_MISSION;
    k.direction = NetMsgCheck::DIR_GUEST_TO_HOST;
    k.missionBound = true;
    k.reliable = true;
    k.name = "target ask";
    if ( !CoopControl::Register(k, OnAsk) )
        printf("[TGT] the target ask control kind %d could not be registered\n", (int)kAskKind);
}

void ClearAll()
{
    s_table.Clear();
    s_fresh.clear();
    s_dirty.clear();
    s_keySnap.clear();
    s_seatSnap.clear();
    s_keySerial = s_lastKey = 0;
    s_keyPage = s_keyPages = 0;
    s_keyPartial = false;
    s_keyPos = s_keyRotate = s_repairRotate = 0;
    s_keyBcast = s_lastNetSend = 0;
    for ( SeatEdit &e : s_seatEdit )
        e = SeatEdit();
    s_holdReset = false;
    s_keyNow = false;
    s_askMask = 0;
    for ( uint32_t &a : s_askHeard )
        a = 0;
    s_pagesSent = s_deltasSent = s_capped = s_repairs = s_heldSends = s_lastHeldSend = 0;
    s_tableCapped = false;
    s_mirror.Clear();
    s_pending.Clear();
    s_joinFloor = 0;
    s_recs.clear();
    s_index.clear();
    s_indexDirty = true;
    s_askAt = s_lastAsk = s_lastService = s_asks = 0;
    for ( uint32_t &r : s_refused )
        r = 0;
    s_unknown = 0;
    s_lookups = s_reindex = s_indexGrow = s_released = s_dirtyLookups = 0;
    s_pagesPerSend = kPagesPerSend;
#ifdef UA_TEST_HOOKS
    s_testLoseUntil = s_testLost = 0;
    s_lossPct = s_lossUntil = s_lossDropped = s_lossSeen = 0;
    s_lossSeed = 12345;
    s_askEvery = s_askEveryUntil = s_askForced = 0;
    s_race = 0;
#endif
    g_guest = false;
    Changed();
    g_drawKey++;
}

#ifdef UA_TEST_HOOKS
// ---- test aid: UA_TGT_TEST="<s>:<cmd>;..." (seconds of mission time, from the mission's first frame here). Everyone:
// "dump <label>" (the table the host sends / the cache a guest shows: per squad leader its targets and route, and a
// digest of the leaders and of every unit). Host (its own station's click path, as its interface clicks): "route
// <squad> <x-y> <x-y> ... [loop]" (a new route through those sectors' centres, then the loop click), "attack <squad>
// nearest", "kill <squad>" (that squad's unit target is destroyed: the real damage path), "merge <squad> <squad>"
// (the first squad's units join the second: the squad list's regroup), "die <squad>" (every unit of that squad is
// destroyed), "kill any" (the first unit target of any squad or squad unit is destroyed), "move <squad> <x-y>" (a
// plain move: its route goes), "pagecap <bytes>" (pages at most that long: keyframes of several pages), "pause" /
// "resume" (this player's shared pause key). Everyone: "pick <squad>" (selected in this machine's interface). Guest:
// "shift <squad> <x-y> ..." (one Shift-click a frame through the interface's own route-click decision, with "Shift
// adds to route" on for that hold only: the profile keeps its setting), "lose <s>" (this guest loses every change page
// and page 1 of every keyframe for s seconds). <squad> = first | routed | looped | fighting | newest | #<n> (the n-th
// squad of the station, from 0) | a unit id; <x-y> a sector, or
// r<dx>,<dy> one relative to the station's.
struct TestStep
{
    int hold = 0;      // 0: mission seconds; 1 "phold+<s>": wall seconds into a player's pause; 2 "jhold+<s>": into a
                       // join's snapshot hold (the steps then run from the network frame, while held)
    int at = 0;
    std::string cmd, arg;
    bool done = false;
};
std::vector<TestStep> s_test;
bool s_testRead = false;
uint32_t s_t0 = 0;
// a guest's scripted Shift-clicks (one a frame) and the profile setting it restores after the hold
struct ShiftClick
{
    uint32_t squad = 0;
    int x = 0, y = 0;
};
std::vector<ShiftClick> s_shift;
size_t s_shiftPos = 0;
int s_shiftPrefs = -1;

void TestRead()
{
    s_testRead = true;
    const char *e = getenv("UA_TGT_TEST");
    if ( !e )
        return;
    std::string all = std::string(e) + ";", item;
    for ( char ch : all )
    {
        if ( ch != ';' )
        {
            item += ch;
            continue;
        }
        const size_t colon = item.find(':');
        if ( colon != std::string::npos )
        {
            TestStep t;
            std::string rest = item;
            if ( rest.compare(0, 6, "phold+") == 0 || rest.compare(0, 6, "jhold+") == 0 )
            {
                t.hold = rest[0] == 'p' ? 1 : 2;
                rest = rest.substr(6);
            }
            t.at = atoi(rest.c_str());
            std::string c = rest.substr(rest.find(':') + 1);
            const size_t sp = c.find(' ');
            t.cmd = c.substr(0, sp);
            t.arg = sp == std::string::npos ? "" : c.substr(sp + 1);
            s_test.push_back(t);
        }
        item.clear();
    }
}

std::vector<std::string> Words(const std::string &s)
{
    std::vector<std::string> w;
    std::string cur;
    for ( char c : s + " " )
    {
        if ( c == ' ' )
        {
            if ( !cur.empty() )
                w.push_back(cur);
            cur.clear();
        }
        else
            cur += c;
    }
    return w;
}

NC_STACK_ypabact *Squad(NC_STACK_ypaworld *yw, const std::string &w)
{
    NC_STACK_ypabact *st = Station(yw), *best = nullptr;
    if ( !st )
        return nullptr;
    int nth = (!w.empty() && w[0] == '#') ? atoi(w.c_str() + 1) : -1;
    for ( NC_STACK_ypabact *c : st->_kidList )
    {
        if ( c->_bact_type == BACT_TYPES_GUN || c->_status == BACT_STATUS_DEAD )
            continue;
        if ( nth >= 0 )
        {
            if ( nth-- == 0 )
                return c;
            continue;
        }
        if ( w == "first" )
            return c;
        if ( w == "routed" || w == "fighting" || w == "looped" )
        {
            // the first squad with a route / with a unit as a target / with a looped route, as this machine shows it
            bool route = false, unit = false, loop = false;
            if ( g_guest )
            {
                View v;
                if ( Look(yw, c, &v) )
                {
                    route = v.route && v.count > 0;
                    loop = route && v.loop;
                    unit = (v.pk == K_UNIT && v.pUnit) || (v.sk == K_UNIT && v.sUnit);
                }
            }
            else
            {
                route = (c->_status_flg & BACT_STFLAG_WAYPOINT) && c->_waypoints_count > 0;
                loop = route && (c->_status_flg & BACT_STFLAG_WAYPOINTCCL);
                unit = (c->_primTtype == BACT_TGT_TYPE_UNIT && c->_primT.pbact) || (c->_secndTtype == BACT_TGT_TYPE_UNIT && c->_secndT.pbact);
            }
            if ( (w == "routed" && route) || (w == "fighting" && unit) || (w == "looped" && loop) )
                return c;
            continue;
        }
        if ( w == "newest" )
        {
            if ( !best || c->_gid > best->_gid )
                best = c;
            continue;
        }
        if ( c->_gid == (uint32_t)strtoul(w.c_str(), nullptr, 10) )
            return c;
    }
    return best;
}

std::string Describe(const Rec &r)
{
    std::string s;
    auto tgt = [&](const char *n, uint8_t k, uint32_t id, float x, float z) {
        if ( k == K_UNIT )
            s += fmt::sprintf(" %s unit %u", n, id);
        else if ( k == K_CELL )
            s += fmt::sprintf(" %s sector %u at %.0f,%.0f", n, id, x, z);
        else
            s += fmt::sprintf(" %s none", n);
    };
    tgt("primary", r.pk, r.pid, r.px, r.pz);
    tgt("secondary", r.sk, r.sid, r.sx, r.sz);
    if ( r.rcount )
    {
        s += fmt::sprintf(" route %d%s at %d:", (int)r.rcount, (r.rflags & R_LOOP) ? " loop" : "", (int)r.current);
        for ( int i = 0; i < r.rcount; i++ )
            s += fmt::sprintf(" %.0f,%.0f", r.pts[i][0], r.pts[i][1]);
    }
    else
        s += " no route";
    return s;
}

void Dump(NC_STACK_ypaworld *yw, const std::string &label)
{
    NC_STACK_ypabact *st = Station(yw);
    const std::vector<Rec> &v = g_guest ? s_mirror.entries : s_table.cur;
    std::vector<Rec> leaders;
    int squads = 0;
    if ( st )
        for ( NC_STACK_ypabact *c : st->_kidList )
        {
            if ( c->_bact_type == BACT_TYPES_GUN || c->_status == BACT_STATUS_DEAD )
                continue;
            squads++;
            for ( const Rec &r : v )
                if ( r.unit == c->_gid && !r.Empty() )
                    leaders.push_back(r);
        }
    std::sort(leaders.begin(), leaders.end(), [](const Rec &a, const Rec &b) { return a.unit < b.unit; });
    size_t shownAll = 0, shownLeaders = 0;
    const uint32_t all = Digest(v, &shownAll), lead = Digest(leaders, &shownLeaders);
    printf("[TGT] t=%u %s: dump %s: %d squads, %zu leaders and %zu units with targets or routes; leaders digest %08x, all digest %08x "
           "(%s)\n", yw->_timeStamp, g_guest ? "guest" : "host", label.c_str(), squads, shownLeaders, shownAll, lead, all,
           g_guest ? fmt::sprintf("keyframe %u at serial %u, %u deltas, %u records taken, %u stale, %u unknown",
                                  s_mirror.shownKeyframe, s_mirror.base, s_mirror.deltas, s_mirror.applied, s_mirror.stale, s_unknown).c_str()
                   : fmt::sprintf("serial %u, keyframe %u, %u pages sent", s_table.serial, s_keyNum, s_pagesSent).c_str());
    for ( const Rec &r : leaders )
        printf("[TGT] %s: dump %s: squad %u:%s\n", g_guest ? "guest" : "host", label.c_str(), r.unit, Describe(r).c_str());
    if ( g_guest )
        printf("[TGT] guest: dump %s: %s; lookups %u, index rebuilds %u (frame services), index storage grew %u times, objects "
               "gone %u, lookups while a rebuild was due %u (the draw path rebuilds nothing); pending clicks %d (squad %u)\n", label.c_str(), s_mirror.hidden ? "HIDDEN (age)" : "shown",
               s_lookups, s_reindex, s_indexGrow, s_released, s_dirtyLookups, s_pending.n, s_pending.unit);
    // what the draw sites take for each squad here (the guest: from the cache, targets resolved now)
    if ( g_guest && st )
        for ( NC_STACK_ypabact *c : st->_kidList )
        {
            View w;
            if ( c->_bact_type == BACT_TYPES_GUN || c->_status == BACT_STATUS_DEAD || !Look(yw, c, &w) )
                continue;
            printf("[TGT] guest: dump %s: draws for squad %u: primary %d%s, secondary %d%s, route %s%d points from %d\n", label.c_str(),
                   c->_gid, (int)w.pk, w.pk == K_UNIT ? (w.pUnit ? " (here)" : " (not here: nothing drawn)") : "", (int)w.sk,
                   w.sk == K_UNIT ? (w.sUnit ? " (here)" : " (not here)") : "", w.loop ? "loop " : "", w.count, w.current);
        }
    fflush(stdout);
}

void Click(NC_STACK_ypaworld *yw, int action, NC_STACK_ypabact *sq, int x, int y, NC_STACK_ypabact *target)
{
    update_msg m = yw->_updateMessage;
    m.user_action = action;
    m.selectBact = sq;
    m.energy = 0;
    m.protoID = 0;
    m.target_Bact = target;
    m.target_Sect = nullptr;
    if ( x >= 0 )
    {
        m.target_Sect = &yw->SectorAt(x, y);
        m.target_point = World::SectorIDToCenterPos3(Common::Point(x, y));
        m.target_point.y = m.target_Sect->height;
    }
    else if ( target )
        m.target_point = target->_position;
    static_cast<NC_STACK_yparobo *>(Station(yw))->QueuedCommand(&m);
}

void Kill(NC_STACK_ypaworld *yw, NC_STACK_ypabact *u)
{
    bact_arg84 a;
    a.energy = -(u->_energy_max * 4 + 100000);
    a.unit = Station(yw);
    u->ModifyEnergy(&a);
}

void TestRun(NC_STACK_ypaworld *yw, int hold, int t);

// one scripted Shift-click a frame on a guest, as the interface makes it: the hold starts, the click goes through
// ypaworld_func64__sub21__sub4 (the route-click decision) and the decided action is this frame's click (sent to the
// host as the interface's click is); the frame after the last one the hold ends and the setting is restored
void TestShiftFrame(NC_STACK_ypaworld *yw)
{
    if ( s_shift.empty() )
        return;
    if ( s_shiftPos >= s_shift.size() )
    {
        TInputState up;
        yw->ypaworld_func64__sub21__sub4(&up, World::DOACTION_0);   // Shift released: the hold ends
        if ( s_shiftPrefs >= 0 )
            yw->_preferences = s_shiftPrefs;
        s_shiftPrefs = -1;
        s_shift.clear();
        s_shiftPos = 0;
        return;
    }
    if ( yw->_updateMessage.user_action != World::DOACTION_0 )
        return;   // the interface has a click this frame: the next frame
    const ShiftClick c = s_shift[s_shiftPos++];
    NC_STACK_ypabact *sq = nullptr;
    for ( size_t i = 0; i < yw->_cmdrsRemap.size(); i++ )
        if ( yw->_cmdrsRemap[i]->_gid == c.squad )
        {
            sq = yw->_cmdrsRemap[i];
            yw->_activeCmdrRemapIndex = (int)i;
            yw->_activeCmdrID = sq->_commandID;
        }
    if ( !sq || c.x <= 0 || c.y <= 0 || c.x >= yw->_mapSize.x - 1 || c.y >= yw->_mapSize.y - 1 )
        return;
    if ( s_shiftPrefs < 0 )
    {
        s_shiftPrefs = yw->_preferences;
        yw->_preferences |= World::PREF_ROUTE_APPEND;
    }
    cellArea &cell = yw->SectorAt(c.x, c.y);
    vec3d at = World::SectorIDToCenterPos3(Common::Point(c.x, c.y));
    at.y = cell.height;
    yw->_cellMouseIsectPos = at;
    TInputState in;
    in.Buttons.Set(4);
    in.ClickInf.flag = TClickBoxInf::FLAG_LM_DOWN;
    const RouteState rs = ClickState(sq);
    const int a = yw->ypaworld_func64__sub21__sub4(&in, World::DOACTION_2);
    static const char *const names[] = {"begin", "add", "cycle", "after", "append"};
    const int k = a == World::DOACTION_WP_BEGIN ? 0 : a == World::DOACTION_WP_ADD ? 1 : a == World::DOACTION_WP_CYCLE ? 2
                : a == World::DOACTION_WP_AFTER ? 3 : a == World::DOACTION_WP_APPEND ? 4 : -1;
    printf("[TGT] t=%u guest: test: Shift-click %zu on squad %u at %d,%d decided on the host's state (route %d points%s%s%s): %s\n",
           yw->_timeStamp, s_shiftPos, sq->_gid, c.x, c.y, rs.count, rs.loop ? ", loop" : "", rs.attacking ? ", attacking" : "",
           rs.cellTarget ? ", map target" : "", k >= 0 ? names[k] : "no route click");
    fflush(stdout);
    if ( k < 0 )
        return;
    yw->_updateMessage.user_action = a;
    yw->_updateMessage.selectBact = sq;
    yw->_updateMessage.target_Sect = &cell;
    yw->_updateMessage.target_Bact = nullptr;
    yw->_updateMessage.target_point = at;
}

void TestFrame(NC_STACK_ypaworld *yw)
{
    if ( g_guest )
        TestShiftFrame(yw);
    if ( !s_testRead )
        TestRead();
    if ( s_test.empty() )
        return;
    TestRun(yw, 0, (int)((yw->_timeStamp - s_t0) / 1000));
}

// the steps timed into a hold (from the network frame, held or not)
int s_holdKind = 0;
uint32_t s_holdStart = 0;
void TestHoldFrame(NC_STACK_ypaworld *yw)
{
    if ( !s_testRead )
        TestRead();
    const int kind = CoopFlowNet::SnapshotHeld() ? 2 : CoopFlowNet::Held() ? 1 : 0;
    if ( kind != s_holdKind )
    {
        s_holdKind = kind;
        s_holdStart = Wall();
        if ( kind )
        {
            printf("[TGT] t=%u %s: test: %s began\n", yw->_timeStamp, g_guest ? "guest" : "host", kind == 2 ? "a join's hold" : "a pause");
            fflush(stdout);
        }
    }
    // (a hold in the mission's first 20 s, as a friend joining at the start, is not the one the steps mean)
    if ( kind && !s_test.empty() && (yw->_timeStamp - s_t0) >= 20000 )
        TestRun(yw, kind, (int)((Wall() - s_holdStart) / 1000));
}

void TestRun(NC_STACK_ypaworld *yw, int hold, int t)
{
    for ( TestStep &st : s_test )
    {
        if ( st.done || st.hold != hold || t < st.at )
            continue;
        st.done = true;
        const std::vector<std::string> w = Words(st.arg);
        if ( st.cmd == "dump" )
        {
            Dump(yw, st.arg.empty() ? fmt::sprintf("%ds", st.at) : st.arg);
            continue;
        }
        if ( st.cmd == "loss" && g_guest && w.size() >= 2 )
        {
            s_lossPct = (uint32_t)std::max(0, std::min(100, atoi(w[0].c_str())));
            s_lossUntil = Wall() + (uint32_t)std::max(1, atoi(w[1].c_str())) * 1000u;
            printf("[TGT] t=%u guest: test: %u %% of the target pages lost at random for %s s\n", yw->_timeStamp, s_lossPct, w[1].c_str());
            fflush(stdout);
            continue;
        }
        if ( st.cmd == "askevery" && g_guest && w.size() >= 2 )
        {
            s_askEvery = (uint32_t)std::max(100, atoi(w[0].c_str()));
            s_askEveryUntil = Wall() + (uint32_t)std::max(1, atoi(w[1].c_str())) * 1000u;
            continue;
        }
        if ( st.cmd == "batch" && !g_guest && !w.empty() )
        {
            s_pagesPerSend = std::max(1, std::min(kPagesPerSend, atoi(w[0].c_str())));
            printf("[TGT] t=%u host: test: %d keyframe pages per send\n", yw->_timeStamp, s_pagesPerSend);
            fflush(stdout);
            continue;
        }
        if ( st.cmd == "race" && !g_guest && !w.empty() )
        {
            s_race = std::max(0, atoi(w[0].c_str()));
            printf("[TGT] t=%u host: test: the next %d guest route clicks find the squad's route changed by the host just before\n",
                   yw->_timeStamp, s_race);
            fflush(stdout);
            continue;
        }
        if ( st.cmd == "lose" && g_guest && !w.empty() )
        {
            s_testLoseUntil = Wall() + (uint32_t)std::max(1, atoi(w[0].c_str())) * 1000u;
            printf("[TGT] t=%u guest: test: every change page and page 1 of every keyframe lost for %s s\n", yw->_timeStamp, w[0].c_str());
            fflush(stdout);
            continue;
        }
        if ( st.cmd == "shift" && g_guest && w.size() >= 2 )
        {
            if ( NC_STACK_ypabact *p = Squad(yw, w[0]) )
            {
                s_shift.clear();
                s_shiftPos = 0;
                for ( size_t i = 1; i < w.size(); i++ )
                {
                    ShiftClick c;
                    c.squad = p->_gid;
                    if ( (w[i][0] == 'r' && sscanf(w[i].c_str() + 1, "%d,%d", &c.x, &c.y) == 2 &&
                          (c.x += Station(yw)->_cellId.x, c.y += Station(yw)->_cellId.y, true)) ||
                         sscanf(w[i].c_str(), "%d-%d", &c.x, &c.y) == 2 )
                        s_shift.push_back(c);
                }
            }
            continue;
        }
        if ( st.cmd == "pagecap" && !g_guest && !w.empty() )
        {
            s_pageCap = (size_t)std::max<int>(kPageHead + kRecHead + 8 * kMaxPoints, std::min<int>((int)kMaxPayload, atoi(w[0].c_str())));
            printf("[TGT] t=%u host: test: pages at most %zu bytes\n", yw->_timeStamp, s_pageCap);
            fflush(stdout);
            continue;
        }
        if ( (st.cmd == "pause" || st.cmd == "resume") && !g_guest )
        {
            if ( CoopFlowNet::Held() != (st.cmd == "pause") )
                CoopFlowNet::TogglePause(yw);
            printf("[TGT] t=%u host: test: the shared pause key (%s)\n", yw->_timeStamp, st.cmd.c_str());
            fflush(stdout);
            continue;
        }
        if ( st.cmd == "pick" && !w.empty() )
        {
            // the squad selected in this machine's interface (its map then marks that squad's target and route)
            if ( NC_STACK_ypabact *p = Squad(yw, w[0]) )
            {
                yw->_activeCmdrID = p->_commandID;
                printf("[TGT] t=%u %s: test: squad %u selected\n", yw->_timeStamp, g_guest ? "guest" : "host", p->_gid);
            }
            continue;
        }
        if ( g_guest || !Station(yw) || w.empty() )
            continue;
        if ( st.cmd == "kill" && w[0] == "any" )
        {
            // the first squad (or squad unit) with a unit as its target: that unit is destroyed
            for ( NC_STACK_ypabact *c : Station(yw)->_kidList )
            {
                NC_STACK_ypabact *who = nullptr, *tg = nullptr;
                auto look = [&](NC_STACK_ypabact *u) {
                    if ( tg || u->_status == BACT_STATUS_DEAD )
                        return;
                    if ( u->_primTtype == BACT_TGT_TYPE_UNIT && u->_primT.pbact )
                        tg = u->_primT.pbact;
                    else if ( u->_secndTtype == BACT_TGT_TYPE_UNIT && u->_secndT.pbact )
                        tg = u->_secndT.pbact;
                    if ( tg )
                        who = u;
                };
                if ( c->_bact_type == BACT_TYPES_GUN )
                    continue;
                look(c);
                for ( NC_STACK_ypabact *k : c->_kidList )
                    look(k);
                if ( tg && !(tg->_status_flg & BACT_STFLAG_DEATH1) )
                {
                    const uint32_t id = tg->_gid;
                    Kill(yw, tg);
                    printf("[TGT] t=%u host: test: unit %u (squad %u)'s target unit %u destroyed: its targets now %d/%d\n", yw->_timeStamp,
                           who->_gid, c->_gid, id, who->_primTtype, who->_secndTtype);
                    break;
                }
            }
            fflush(stdout);
            continue;
        }
        NC_STACK_ypabact *sq = Squad(yw, w[0]);
        if ( !sq )
        {
            printf("[TGT] t=%u host: test: %s: no squad %s\n", yw->_timeStamp, st.cmd.c_str(), w[0].c_str());
            continue;
        }
        if ( st.cmd == "move" && w.size() >= 2 )
        {
            int x, y;
            if ( (w[1][0] == 'r' && sscanf(w[1].c_str() + 1, "%d,%d", &x, &y) == 2 && (x += Station(yw)->_cellId.x, y += Station(yw)->_cellId.y, true)) ||
                 sscanf(w[1].c_str(), "%d-%d", &x, &y) == 2 )
                Click(yw, World::DOACTION_2, sq, x, y, nullptr);
            printf("[TGT] t=%u host: test: squad %u moves to a sector: route flags now %x, %d points\n", yw->_timeStamp, sq->_gid,
                   (unsigned)(sq->_status_flg & (BACT_STFLAG_WAYPOINT | BACT_STFLAG_WAYPOINTCCL)), sq->_waypoints_count);
        }
        else if ( st.cmd == "route" )
        {
            int n = 0;
            for ( size_t i = 1; i < w.size(); i++ )
            {
                int x, y;
                if ( w[i] == "loop" )
                    Click(yw, World::DOACTION_WP_CYCLE, sq, -1, -1, nullptr);
                else if ( ((w[i][0] == 'r' && sscanf(w[i].c_str() + 1, "%d,%d", &x, &y) == 2 &&
                            (x += Station(yw)->_cellId.x, y += Station(yw)->_cellId.y, true)) ||
                           sscanf(w[i].c_str(), "%d-%d", &x, &y) == 2) &&
                          x > 0 && y > 0 && x < yw->_mapSize.x - 1 && y < yw->_mapSize.y - 1 )
                    Click(yw, n++ ? World::DOACTION_WP_ADD : World::DOACTION_WP_BEGIN, sq, x, y, nullptr);
            }
            printf("[TGT] t=%u host: test: route for squad %u: %d stops%s -> %d points, %s, flags %x\n", yw->_timeStamp, sq->_gid, n,
                   st.arg.find("loop") != std::string::npos ? " and the loop click" : "", sq->_waypoints_count,
                   (sq->_status_flg & BACT_STFLAG_WAYPOINTCCL) ? "looped" : "not looped",
                   (unsigned)(sq->_status_flg & (BACT_STFLAG_WAYPOINT | BACT_STFLAG_WAYPOINTCCL)));
        }
        else if ( st.cmd == "attack" )
        {
            NC_STACK_ypabact *best = nullptr;
            float bd = 1e30f;
            for ( NC_STACK_ypabact *r : yw->_unitsList )
            {
                if ( r->_owner == Station(yw)->_owner || r->_owner == 0 )
                    continue;
                for ( NC_STACK_ypabact *c : r->_kidList )
                    if ( c->_bact_type != BACT_TYPES_GUN && c->_status != BACT_STATUS_DEAD &&
                         !(c->_status_flg & BACT_STFLAG_DEATH1) && (c->_position - sq->_position).length() < bd )
                    {
                        bd = (c->_position - sq->_position).length();
                        best = c;
                    }
            }
            if ( best )
                Click(yw, World::DOACTION_2, sq, -1, -1, best);
            printf("[TGT] t=%u host: test: squad %u attacks unit %u: primary target type %d unit %u\n", yw->_timeStamp, sq->_gid,
                   best ? best->_gid : 0, sq->_primTtype, (sq->_primTtype == BACT_TGT_TYPE_UNIT && sq->_primT.pbact) ? sq->_primT.pbact->_gid : 0);
        }
        else if ( st.cmd == "kill" )
        {
            NC_STACK_ypabact *tg = (sq->_primTtype == BACT_TGT_TYPE_UNIT) ? sq->_primT.pbact : nullptr;
            if ( tg )
            {
                const uint32_t id = tg->_gid;
                Kill(yw, tg);
                printf("[TGT] t=%u host: test: squad %u's target unit %u destroyed: the squad's primary target type is now %d\n",
                       yw->_timeStamp, sq->_gid, id, sq->_primTtype);
            }
            else
                printf("[TGT] t=%u host: test: squad %u has no unit target to destroy\n", yw->_timeStamp, sq->_gid);
        }
        else if ( st.cmd == "merge" && w.size() >= 2 )
        {
            NC_STACK_ypabact *to = Squad(yw, w[1]);
            if ( to && to != sq )
            {
                RemoteOrders::Order o;
                o.action = RemoteOrders::ACT_REGROUP;
                o.value = RemoteOrders::RG_MERGE_TAIL;
                o.squad = sq->_gid;
                o.unit = to->_gid;
                const uint32_t from = sq->_gid;
                const uint8_t why = RemoteOrders::TestRunNow(yw, 1, o);
                printf("[TGT] t=%u host: test: squad %u merged into squad %u: %s\n", yw->_timeStamp, from, to->_gid, RemoteOrders::WhyName(why));
            }
        }
        else if ( st.cmd == "die" )
        {
            const uint32_t id = sq->_gid;
            std::vector<NC_STACK_ypabact *> all(sq->_kidList.begin(), sq->_kidList.end());
            all.push_back(sq);
            for ( NC_STACK_ypabact *u : all )
                Kill(yw, u);
            printf("[TGT] t=%u host: test: squad %u destroyed (%zu units)\n", yw->_timeStamp, id, all.size());
        }
        fflush(stdout);
    }
}
#endif
} // namespace

namespace
{
// the shared station's leader / squad unit here (its role now: a route is drawn for a leader only)
int RoleOf(NC_STACK_ypaworld *yw, const NC_STACK_ypabact *u)
{
    const NC_STACK_ypabact *st = Station(yw);
    if ( !st || !u || u == st || u->_status == BACT_STATUS_DEAD || u->_bact_type == BACT_TYPES_GUN )
        return 0;
    if ( u->_parent == st )
        return 2;
    return (u->_parent && u->_parent->_parent == st) ? 1 : 0;
}


// a guest's frame service (every network frame, held or not, and every frame): the lookup, the ageing (standing still
// in a pause), the asks, the pending clicks
void GuestService(NC_STACK_ypaworld *yw)
{
    const uint32_t now = Wall();
    if ( now == s_lastService )
        return;
    // a stall with no service for a second (a load): no silence of the host. A shared pause or a join's hold is no
    // reason: the host serves keyframes and asks through them, so repair is never put off by a hold.
    if ( s_lastService && (uint32_t)(now - s_lastService) > 1000 )
        s_mirror.Reanchor(now);
    s_lastService = now;
    if ( s_indexDirty || (uint32_t)(now - s_indexAt) >= 200 )
        Reindex(yw);
    if ( s_mirror.WantAsk(now) )
        AskSoon(0);
#ifdef UA_TEST_HOOKS
    if ( s_askEveryUntil && (int32_t)(now - s_askEveryUntil) < 0 && (uint32_t)(now - s_askForced) >= s_askEvery )
    {
        s_askForced = now;
        AskSoon(0);
    }
#endif   // no whole keyframe for 3 s (one is due every 2 s): a whole one to this guest, asked until it comes
    if ( s_mirror.Expire(now, kExpireMs) )
    {
        Changed();
        printf("[TGT] t=%u guest: no whole keyframe for %u ms and no answer to an ask for %u ms: no targets or routes shown until "
               "the next\n", yw->_timeStamp, (unsigned)(now - s_mirror.confirmed), kRepairGraceMs);
        fflush(stdout);
    }
    if ( s_mirror.GatherOverdue(now, kStageLimitMs) )
    {
        AskSoon(0);
        printf("[TGT] t=%u guest: keyframe %u still misses pages after %u ms: a whole one asked\n", yw->_timeStamp, s_mirror.stKey,
               kStageLimitMs);
        fflush(stdout);
    }
    if ( s_pending.Active() && s_pending.Service(RouteTag(s_mirror.Shown(s_pending.unit)), now) )
        Changed();
    if ( s_askAt && (int32_t)(now - s_askAt) >= 0 && (!s_lastAsk || (uint32_t)(now - s_lastAsk) >= kAskGapMs) )
    {
        uint8_t b[kAskBytes] = {0, 0, 0, 0};
        if ( CoopControl::SendToHost(yw, kAskKind, b, kAskBytes, true) )
        {
            s_lastAsk = now ? now : 1;
            s_mirror.NoteAsk(now);
            s_asks++;
        }
        s_askAt = 0;
    }
}
} // namespace

bool Look(NC_STACK_ypaworld *yw, const NC_STACK_ypabact *u, View *v)
{
    *v = View();
    if ( !g_guest || !u )
        return false;
    const int role = RoleOf(yw, u);
    const Rec *r = role ? s_mirror.Shown(u->_gid) : nullptr;
    const bool pend = role == 2 && s_pending.unit == u->_gid && (s_pending.n > 0 || s_pending.closes);
    if ( !r && !pend )
        return false;
    if ( pend )
    {
        v->pendingN = s_pending.n;
        v->pendingPts = s_pending.pts;
        v->pendingFrom = s_pending.from;
        v->pendingFromPt = s_pending.fromPt;
        v->pendingCloses = s_pending.closes;
        v->pendingFirst = s_pending.st.first;
    }
    if ( !r )
        return true;
    v->pk = r->pk;
    v->sk = r->sk;
    if ( r->pk == K_UNIT )
    {
        v->pUnit = Resolve(r->pid);
        if ( v->pUnit && !Visible(yw, v->pUnit) )
            v->pUnit = nullptr;   // dead, dying or not seen by the shared side: no line to it
        if ( v->pUnit )
        {
            v->px = (float)v->pUnit->_position.x;
            v->pz = (float)v->pUnit->_position.z;
        }
    }
    else if ( r->pk == K_CELL )
    {
        v->pCell = &yw->SectorAt((size_t)r->pid);
        v->px = r->px;
        v->pz = r->pz;
    }
    if ( r->sk == K_UNIT )
    {
        v->sUnit = Resolve(r->sid);
        if ( v->sUnit && !Visible(yw, v->sUnit) )
            v->sUnit = nullptr;
        if ( v->sUnit )
        {
            v->sx = (float)v->sUnit->_position.x;
            v->sz = (float)v->sUnit->_position.z;
        }
    }
    else if ( r->sk == K_CELL )
    {
        v->sx = r->sx;
        v->sz = r->sz;
    }
    if ( role == 2 )
    {
        v->route = (r->rflags & R_ROUTE) != 0;
        v->loop = (r->rflags & R_LOOP) != 0;
        v->count = r->rcount;
        v->current = r->current;
        v->pts = r->pts;
    }
    return true;
}

int Activity(const NC_STACK_ypabact *u)
{
    const Rec *r = (g_guest && u) ? s_mirror.Shown(u->_gid) : nullptr;
    return !r ? 0 : (r->sk || (r->rflags & R_SEC)) ? 2 : (r->pk || (r->rflags & R_PRIM)) ? 1 : 0;
}

RouteState ClickState(const NC_STACK_ypabact *u)
{
    if ( !g_guest || !u )
        return RouteState();
    return s_pending.For(u->_gid, s_mirror.Shown(u->_gid));
}

void GuestEditSent(uint32_t squad, uint32_t seq, uint8_t kind, float x, float z)
{
    if ( !g_guest || !squad )
        return;
    s_pending.Sent(squad, s_mirror.Shown(squad), seq, kind, x, z, Wall());
    Changed();
}

void GuestEditResult(uint32_t seq, bool ok)
{
    if ( !g_guest )
        return;
    if ( !ok )
    {
        // refused (the route changed first, or it was full): the hold starts over and the host's state is asked for
        s_holdReset = true;
        AskSoon(0);
    }
    if ( s_pending.Active() && s_pending.Result(seq, ok, Wall()) )
        Changed();
}

uint16_t GuestRouteTag(uint32_t squad)
{
    if ( !g_guest || !squad )
        return 0;
    const Rec *e = s_mirror.Find(squad);
    const bool known = !s_mirror.hidden && (s_mirror.shownKeyframe || s_mirror.haveBase) && !(e && e->retired);
    return s_pending.TagFor(squad, s_mirror.Shown(squad), known);
}

void GuestRouteUnknown()
{
    s_holdReset = true;
    AskSoon(0);
}

bool TakeHoldReset()
{
    const bool r = s_holdReset;
    s_holdReset = false;
    return r;
}

namespace
{
uint16_t HostTagOf(NC_STACK_ypaworld *yw, NC_STACK_ypabact *sq)
{
    Rec r;
    const bool any = RecOf(yw, MapBounds(yw), sq, true, &r);
    return RouteTag(any ? &r : nullptr);
}
}

bool HostRouteMatches(NC_STACK_ypaworld *yw, int seat, NC_STACK_ypabact *sq, uint16_t tag)
{
    if ( !yw || !sq || seat < 0 || seat >= 8 )
        return false;
    const uint16_t now = HostTagOf(yw, sq);
    bool ok;
    if ( tag & kTagAfterMine )
    {
        const SeatEdit &e = s_seatEdit[seat];
        ok = e.valid && e.ok && e.squad == sq->_gid && e.seqLow == (tag & 0x7FFF) && e.tagAfter == now;
    }
    else
        ok = now == tag;
    if ( !ok )
        printf("[TGT] t=%u host: seat %d's route click on squad %u refused: it was decided on route %04x, the squad's route is now "
               "%04x\n", yw->_timeStamp, seat, sq->_gid, tag, now);
    return ok;
}

void HostRouteEdited(NC_STACK_ypaworld *yw, int seat, uint32_t seq, NC_STACK_ypabact *sq, bool ok)
{
    if ( !yw || !sq || seat < 0 || seat >= 8 )
        return;
    SeatEdit &e = s_seatEdit[seat];
    e.valid = true;
    e.ok = ok;
    e.squad = sq->_gid;
    e.seqLow = (uint16_t)(seq & 0x7FFF);
    e.tagAfter = ok ? HostTagOf(yw, sq) : 0;
}

void MissionStart(NC_STACK_ypaworld *yw)
{
    if ( !g_netShared.Active() )
        return;
    Register();
    ClearAll();
    g_on = true;
    g_guest = g_netShared.Guest();
    s_index.reserve(4096);   // the lookup's storage, once (it grows only in a frame service, never in a draw)
#ifdef UA_TEST_HOOKS
    s_t0 = yw->_timeStamp;
    for ( TestStep &st : s_test )
        st.done = false;
#endif
    if ( g_guest )
        AskSoon(500);   // the host's keyframe soon after entering play (one comes every 2 s anyway)
    printf("[TGT] %s: the shared squads' targets and routes %s\n", g_guest ? "guest" : "host", g_guest ? "come from the host" : "go to the guests");
    fflush(stdout);
    (void)yw;
}

namespace
{
std::string LossNote()
{
#ifdef UA_TEST_HOOKS
    if ( s_lossSeen || s_testLost )
        return fmt::sprintf(" (test: %u of %u target pages lost at random, %u in the loss window)", s_lossDropped, s_lossSeen, s_testLost);
#endif
    return "";
}
}

void MissionStop(NC_STACK_ypaworld *yw)
{
    if ( !g_on )
        return;
    if ( g_guest )
        printf("[TGT] guest: mission over: %u keyframes and %u deltas taken (%u records, %u stale, %u for units not here), %u hidden "
               "by age; refused: %u malformed, %u other station, %u outside the shared tree, %u old, %u repeats; lookups %u, index "
               "rebuilds %u (frame services), index storage grew %u times, objects gone %u, lookups while a rebuild was due %u (the draw path rebuilds nothing); %u asks%s\n",
               s_mirror.keyframes, s_mirror.deltas, s_mirror.applied, s_mirror.stale, s_unknown, s_mirror.expiries,
               s_refused[V_MALFORMED], s_refused[V_STATION], s_refused[V_FOREIGN], s_refused[V_OLD], s_refused[V_REPEAT], s_lookups,
               s_reindex, s_indexGrow, s_released, s_dirtyLookups, s_asks, LossNote().c_str());
    else
        printf("[TGT] host: mission over: %u pages sent (%u deltas, %u keyframes, %u repairs to one seat, %u sends while held), "
               "serial %u, %zu units in the table%s\n", s_pagesSent, s_deltasSent, s_keyNum, s_repairs, s_heldSends, s_table.serial,
               s_table.cur.size(), s_capped ? " (the table was capped: partial keyframes)" : "");
    fflush(stdout);
    ClearAll();
    g_on = false;
    (void)yw;
}

void Frame(NC_STACK_ypaworld *yw)
{
    if ( !g_on )
        return;
#ifdef UA_TEST_HOOKS
    TestFrame(yw);
#endif
    if ( g_guest )
        GuestService(yw);
}

#ifdef UA_TEST_HOOKS
void TestRouteRace(NC_STACK_ypaworld *yw, NC_STACK_ypabact *sq)
{
    if ( !g_on || g_guest || s_race <= 0 || !sq || !Station(yw) )
        return;
    s_race--;
    const int x = Station(yw)->_cellId.x, y = Station(yw)->_cellId.y;
    Click(yw, World::DOACTION_WP_BEGIN, sq, x - 2, y - 1, nullptr);
    Click(yw, World::DOACTION_WP_ADD, sq, x - 2, y + 1, nullptr);
    printf("[TGT] t=%u host: test: the host's own new route for squad %u (%d points) just before a guest's route click runs\n",
           yw->_timeStamp, sq->_gid, sq->_waypoints_count);
    fflush(stdout);
}
#endif

void NetFrame(NC_STACK_ypaworld *yw)
{
    if ( !g_on || !yw )
        return;
#ifdef UA_TEST_HOOKS
    TestHoldFrame(yw);
#endif
    if ( g_guest )
    {
        GuestService(yw);
        return;
    }
    // the host, by the wall clock (also while the shared pause or a join's hold stops the unit-data sends, and on a
    // slow unit-data cadence): an ask is answered, a keyframe still going out goes on, the next one is not late; at most
    // every 250 ms
    const uint32_t now = Wall();
    if ( (uint32_t)(now - s_lastNetSend) < 250 )
        return;
    const bool held = Held();
    if ( held || s_askMask || s_keyPages || !s_lastKey || (uint32_t)(now - s_lastKey) >= kKeyframeMs )
    {
        s_lastNetSend = now;
        if ( held )
            s_heldSends++;
        HostSend(yw);
    }
}

void HostSend(NC_STACK_ypaworld *yw)
{
    if ( !g_on || g_guest || !g_netShared.Host() || !Station(yw) || !yw->_isNetGameStarted )
        return;
    Refresh(yw);
    for ( int seat = 1; seat < NetSeats::kSeats; seat++ )
        if ( s_askMask & (1u << seat) )
            SendRepair(yw, seat);
    s_askMask = 0;
    if ( !s_keyPages && (s_keyNow || !s_lastKey || (uint32_t)(Wall() - s_lastKey) >= kKeyframeMs) )
        StartKeyframe(yw);
    SendKeyframe(yw);
}

void HostJoinCommitted(NC_STACK_ypaworld *yw, int seat)
{
    if ( !g_on || g_guest || !NetSeats::GuestSeat(seat) )
        return;
    // the table from the held world now (a change made after the last unit-data send is in it), then a fresh keyframe
    // to every active guest and a whole one, reliable, to the joiner
    Refresh(yw);
    s_keyPages = 0;   // (a keyframe still going out is replaced by this one)
    StartKeyframe(yw);
    SendKeyframe(yw);
    SendRepair(yw, seat);
    printf("[TGT] t=%u host: seat %d joined: the table refreshed (serial %u), keyframe %u (%zu units) sent\n", yw->_timeStamp, seat,
           s_table.serial, s_keyNum, s_table.cur.size());
    fflush(stdout);
}

std::vector<uint8_t> JoinCapture(NC_STACK_ypaworld *yw)
{
    std::vector<uint8_t> b(kJoinBytes, 0);
    if ( g_on && !g_guest && Station(yw) )
        Refresh(yw);   // the table as the world is at the capture: the joiner's floor
    Put32(b.data(), s_table.serial ? s_table.serial : 1);
    return b;
}

bool JoinCheck(NC_STACK_ypaworld *yw, const uint8_t *p, size_t n)
{
    uint32_t serial = 0;
    (void)yw;
    return DecodeJoin(p, n, &serial) && serial != 0;
}

void JoinApply(NC_STACK_ypaworld *yw, const uint8_t *p, size_t n)
{
    (void)yw;
    if ( !DecodeJoin(p, n, &s_joinFloor) )
        s_joinFloor = 0;
}

void JoinSeed(NC_STACK_ypaworld *yw)
{
    if ( !g_on || !g_guest || !Station(yw) )
        return;
    // the units' fields hold the host's targets and routes as the mission state carried them: the same capture the
    // host makes, at the host's serial of that capture
    std::vector<Rec> seed;
    bool capped = false;
    Capture(yw, &seed, &capped);
    s_mirror.Seed(Station(yw)->_gid, seed, s_joinFloor, Wall());
    s_indexDirty = true;
    AskSoon(0);
    Changed();
    size_t nl = 0, na = 0;
    uint32_t ld = 0;
#ifdef UA_TEST_HOOKS
    ld = LeaderDigest(yw, s_mirror.entries, &nl);
#endif
    const uint32_t ad = Digest(s_mirror.entries, &na);
    printf("[TGT] t=%u guest: the mission state's targets and routes shown for %zu units (%zu leaders) at the host's serial %u until "
           "the host's pages; leaders digest %08x, all digest %08x\n", yw->_timeStamp, na, nl, s_joinFloor, ld, ad);
    fflush(stdout);
}

void BeforeWorldRefresh(NC_STACK_ypaworld *yw)
{
    if ( !g_on || !g_guest )
        return;
    // the units are rebuilt: no pointer of the old tree stays in the lookup; what is known stays by id (with its serials)
    // but is not shown until the host confirms it (a whole keyframe, asked for now, reliable)
    for ( Slot &s : s_index )
        s.u = nullptr;
    s_indexDirty = true;
    s_mirror.RetireAll();
    s_mirror.DropGathering();   // (a late page of a keyframe from before cannot complete it and show old states)
    s_pending.Clear();
    s_holdReset = true;
    AskSoon(0);
    Changed();
    printf("[TGT] t=%u guest: the world is rebuilt from the host's full update: %zu units' targets kept by id, shown again once the "
           "host's keyframe (asked) confirms them\n", yw ? yw->_timeStamp : 0, s_mirror.entries.size());
    fflush(stdout);
}

void UnitGone(NC_STACK_ypabact *u)
{
    if ( !g_on || !g_guest || !u || u->_bact_type == BACT_TYPES_MISSLE )
        return;   // (projectiles are never in the lookup)
    s_released++;
    // its slot is emptied at once (found by its id, else by the object); its state is not shown again until confirmed
    auto it = std::lower_bound(s_index.begin(), s_index.end(), u->_gid, [](const Slot &e, uint32_t g) { return e.gid < g; });
    if ( it != s_index.end() && it->gid == u->_gid && it->u == u )
        it->u = nullptr;
    else
        for ( Slot &s : s_index )
            if ( s.u == u )
                s.u = nullptr;
    s_mirror.Retire(u->_gid);
    Changed();   // (no rebuild: the slot is empty; new units are found by the next timed rebuild of a frame service)
}
} // namespace CoopTargets
