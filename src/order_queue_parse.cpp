// The order text form and the checks that need no world (order_queue.h). No engine headers: unit tested alone.
#include "order_queue.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace Orders
{
const char *WhyName(Why w)
{
    switch ( w )
    {
    case WHY_OK:          return "ok";
    case WHY_NO_STATION:  return "blocked";
    case WHY_NOT_ALLOWED: return "not_allowed";
    case WHY_NO_SQUAD:    return "unknown_id";
    case WHY_PLAYER_SQUAD:return "not_allowed";
    case WHY_TARGET:      return "unknown_id";
    case WHY_ENERGY:      return "energy";
    case WHY_TYPE:        return "unknown_id";
    case WHY_BLOCKED:     return "blocked";
    case WHY_QUEUE_FULL:  return "queue_full";
    case WHY_STALE:       return "stale";
    default:            return "blocked";
    }
}

int AggrLevelValue(int level)
{
    if ( level < 0 )
        level = 0;
    if ( level > 4 )
        level = 4;
    return level * 25;
}

namespace
{
// a whole number made only of digits (no sign, no spaces), at most 9 digits
bool Num(const std::string &s, long *v)
{
    if ( s.empty() || s.size() > 9 )
        return false;
    for ( char c : s )
        if ( c < '0' || c > '9' )
            return false;
    *v = strtol(s.c_str(), nullptr, 10);
    return true;
}

// "x-y", each 0..999
bool Sector(const std::string &s, int *x, int *y)
{
    const size_t d = s.find('-');
    if ( d == std::string::npos )
        return false;
    long a, b;
    if ( !Num(s.substr(0, d), &a) || !Num(s.substr(d + 1), &b) || a > 999 || b > 999 )
        return false;
    *x = (int)a;
    *y = (int)b;
    return true;
}

std::vector<std::string> Words(const std::string &s)
{
    std::vector<std::string> w;
    std::string cur;
    for ( char c : s )
    {
        if ( c == ' ' || c == '\t' )
        {
            if ( !cur.empty() )
                w.push_back(cur), cur.clear();
        }
        else
            cur += c;
    }
    if ( !cur.empty() )
        w.push_back(cur);
    return w;
}

bool Squad(const std::string &s, Order *o)
{
    if ( s == "first" || s == "newest" )
    {
        o->squadFirst = s == "first";
        o->squadNewest = s == "newest";
        o->squad = 0;
        return true;
    }
    long v;
    if ( !Num(s, &v) || v <= 0 )
        return false;
    o->squad = (uint32_t)v;
    o->squadFirst = false;
    return true;
}

bool Fail(std::string *err, const char *why)
{
    if ( err )
        *err = why;
    return false;
}
}

bool ShapeOk(const Order &o, std::string *err)
{
    if ( o.owner < 1 || o.owner > 7 )
        return Fail(err, "owner out of range (1..7)");
    const bool sector = o.sx >= 0 && o.sy >= 0;
    switch ( o.act )
    {
    case A_MOVE:
        if ( !o.squadFirst && !o.squadNewest && o.squad == 0 )
            return Fail(err, "no squad");
        if ( sector == (o.unit != 0) )
            return Fail(err, "a move needs a sector or a unit, not both");
        return true;
    case A_NEW:
        if ( o.type < 0 || o.type > 9999 )
            return Fail(err, "bad vehicle type");
        if ( o.count < 1 || o.count > 8 )
            return Fail(err, "count out of range (1..8)");
        if ( !sector )
            return Fail(err, "no target sector");
        return true;
    case A_BUILD:
        if ( o.type < 0 || o.type > 9999 )
            return Fail(err, "bad building type");
        if ( !sector )
            return Fail(err, "no sector");
        return true;
    case A_BEAM:
        if ( !sector )
            return Fail(err, "no sector");
        return true;
    case A_AGGR:
        if ( !o.squadFirst && !o.squadNewest && o.squad == 0 )
            return Fail(err, "no squad");
        if ( o.level < 0 || o.level > 4 )
            return Fail(err, "level out of range (0..4)");
        return true;
    default:
        return Fail(err, "no action");
    }
}

bool Parse(const std::string &line, Order *out, std::string *err)
{
    if ( line.size() > 120 )
        return Fail(err, "too long");
    for ( char c : line )
        if ( (unsigned char)c < 0x20 && c != '\t' )
            return Fail(err, "control character");
    const size_t colon = line.find(':');
    if ( colon == std::string::npos )
        return Fail(err, "no station (<owner>:)");
    long owner;
    std::string ow = line.substr(0, colon);
    while ( !ow.empty() && ow.back() == ' ' )
        ow.pop_back();
    while ( !ow.empty() && ow.front() == ' ' )
        ow.erase(0, 1);
    if ( !Num(ow, &owner) )
        return Fail(err, "bad station owner");
    const std::vector<std::string> w = Words(line.substr(colon + 1));
    if ( w.empty() )
        return Fail(err, "no action");

    Order o;
    o.owner = (int)owner;
    const std::string &a = w[0];
    long v;
    if ( a == "move" && w.size() == 3 )
    {
        o.act = A_MOVE;
        if ( !Squad(w[1], &o) )
            return Fail(err, "bad squad");
        if ( !Sector(w[2], &o.sx, &o.sy) )
            return Fail(err, "bad sector");
    }
    else if ( a == "attack" && w.size() == 4 && w[2] == "unit" )
    {
        o.act = A_MOVE;
        if ( !Squad(w[1], &o) )
            return Fail(err, "bad squad");
        if ( !Num(w[3], &v) || v <= 0 )
            return Fail(err, "bad unit");
        o.unit = (uint32_t)v;
    }
    else if ( a == "new" && w.size() == 4 )
    {
        o.act = A_NEW;
        if ( !Num(w[1], &v) )
            return Fail(err, "bad vehicle type");
        o.type = (int)v;
        if ( !Num(w[2], &v) )
            return Fail(err, "bad count");
        o.count = (int)v;
        if ( !Sector(w[3], &o.sx, &o.sy) )
            return Fail(err, "bad sector");
    }
    else if ( a == "build" && w.size() == 3 )
    {
        o.act = A_BUILD;
        if ( !Num(w[1], &v) )
            return Fail(err, "bad building type");
        o.type = (int)v;
        if ( !Sector(w[2], &o.sx, &o.sy) )
            return Fail(err, "bad sector");
    }
    else if ( a == "beam" && w.size() == 2 )
    {
        o.act = A_BEAM;
        if ( !Sector(w[1], &o.sx, &o.sy) )
            return Fail(err, "bad sector");
    }
    else if ( a == "aggr" && w.size() == 3 )
    {
        o.act = A_AGGR;
        if ( !Squad(w[1], &o) )
            return Fail(err, "bad squad");
        if ( !Num(w[2], &v) )
            return Fail(err, "bad level");
        o.level = (int)v;
    }
    else
        return Fail(err, "unknown action or wrong number of words");

    if ( !ShapeOk(o, err) )
        return false;
    *out = o;
    return true;
}

std::string Format(const Order &o)
{
    char sq[16];
    if ( o.squadFirst || o.squadNewest )
        snprintf(sq, sizeof(sq), o.squadFirst ? "first" : "newest");
    else
        snprintf(sq, sizeof(sq), "%u", (unsigned)o.squad);
    char b[96];
    switch ( o.act )
    {
    case A_MOVE:
        if ( o.unit )
            snprintf(b, sizeof(b), "%d:attack %s unit %u", o.owner, sq, (unsigned)o.unit);
        else
            snprintf(b, sizeof(b), "%d:move %s %d-%d", o.owner, sq, o.sx, o.sy);
        break;
    case A_NEW:   snprintf(b, sizeof(b), "%d:new %d %d %d-%d", o.owner, o.type, o.count, o.sx, o.sy); break;
    case A_BUILD: snprintf(b, sizeof(b), "%d:build %d %d-%d", o.owner, o.type, o.sx, o.sy); break;
    case A_BEAM:  snprintf(b, sizeof(b), "%d:beam %d-%d", o.owner, o.sx, o.sy); break;
    case A_AGGR:  snprintf(b, sizeof(b), "%d:aggr %s %d", o.owner, sq, o.level); break;
    default:      snprintf(b, sizeof(b), "%d:none", o.owner); break;
    }
    return b;
}

Why BuildRule(int cellOwner, int stationOwner, int dx, int dy, int purpose, bool buildRunning, bool multiBuild, bool net)
{
    if ( cellOwner && cellOwner != stationOwner )
        return WHY_TARGET;                                 // TIP_ERR_NOTOWNED
    if ( dx < 0 ) dx = -dx;
    if ( dy < 0 ) dy = -dy;
    if ( (dx == 0 && dy == 0) || dx > 1 || dy > 1 )
        return WHY_BLOCKED;                                // too close / too far
    if ( purpose == PURPOSE_CONSTRUCTING || (!multiBuild && buildRunning) )
        return WHY_BLOCKED;                                // a build is running
    if ( purpose == PURPOSE_TECHUPGRADE || purpose == PURPOSE_GATECLOSED || purpose == PURPOSE_GATEOPENED ||
         purpose == PURPOSE_STOUDSON || (purpose == PURPOSE_TECHDEACTIVE && net) )
        return WHY_BLOCKED;                                // never built over
    return WHY_OK;
}

int BeamCost(float dist, int purpose, int cellOwner, int stationOwner)
{
    if ( purpose == PURPOSE_GATEOPENED || (purpose == PURPOSE_POWERSTATION && cellOwner == stationOwner) )
        return 0;
    return (int)(dist * dist / 230.4f);
}

Why BeamRule(bool seen, int purpose, float dist, int cost, int battery, int reserve, bool otherStation, float heightSpan,
             float x, float z, float mapX, float mapY)
{
    if ( !seen )
        return WHY_TARGET;
    if ( purpose == PURPOSE_CONSTRUCTING || dist < 100.0f )
        return WHY_BLOCKED;
    if ( cost < 0 || (long long)cost + reserve > (long long)battery )
        return WHY_ENERGY;
    if ( otherStation )
        return WHY_BLOCKED;
    if ( heightSpan > 800.0f )
        return WHY_BLOCKED;
    if ( x < 1500.0f || z > -1500.0f || x > mapX - 1500.0f || z < 1500.0f - mapY )
        return WHY_BLOCKED;
    return WHY_OK;
}

bool StillFits(int intent, bool cellFriendly, int cellOwner)
{
    switch ( intent )
    {
    case I_ATTACK: return !cellFriendly && cellOwner != 0;
    case I_DEFEND: return cellFriendly;
    case I_EXPAND: return !cellFriendly;
    default:       return true;
    }
}

bool Expired(const Order &o, int now)
{
    if ( o.maxAgeMs <= 0 || o.decidedT < 0 )
        return false;
    return o.decidedT > now || now - o.decidedT > o.maxAgeMs;
}

bool TargetStill(const Order &o, int cellOwner, int cellPurpose, bool unitThereAndSeen)
{
    if ( o.targetGid && !unitThereAndSeen )
        return false;
    if ( o.targetOwner >= 0 && cellOwner != o.targetOwner )
        return false;
    if ( o.targetPurpose >= 0 && cellPurpose != o.targetPurpose )
        return false;
    return true;
}

bool HeldBack(const Order &o, bool holdOn)
{
    if ( !holdOn || o.source == SRC_SCRIPT )
        return false;
    return o.intent == I_ATTACK || o.intent == I_EXPAND || o.act == A_BEAM;
}

uint32_t NewLeader(const std::vector<uint32_t> &before, const std::vector<uint32_t> &after)
{
    uint32_t found = 0;
    int n = 0;
    for ( uint32_t a : after )
    {
        bool old = false;
        for ( uint32_t b : before )
            old = old || a == b;
        if ( !old )
            found = a, n++;
    }
    return n == 1 ? found : 0;
}
}
