#ifndef UA_NET_UPDATE_CHECK_H
#define UA_NET_UPDATE_CHECK_H

// A full update replaces this machine's whole copy of another player's station tree. It is checked as a whole
// BEFORE the old copy is removed (src/yw_net.cpp yw_netRecvUpdate): a malformed one is refused and the old copy
// stays. The records come in the sender's order:
//   1 station (once, first) · 4 missile of the record before · 2 commander · 5 station gun · 3 unit of the last
//   commander · 0 end (once, last; the declared count includes it)
// No engine headers: tests/net_update_check_test.cpp checks it on its own.

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <set>

namespace NetUpdateCheck {

constexpr uint32_t kMaxRecords = 1024;

struct Record
{
    uint8_t type = 0;
    uint32_t proto = 0;      // vehicle prototype (types 1, 2, 3, 5) or weapon prototype (type 4)
    uint32_t gid = 0;
    double x = 0, y = 0, z = 0;
};

struct Limits
{
    uint8_t owner = 0;           // whose station tree this is (unit ids carry it in the top byte)
    size_t vehicleProtos = 0;
    size_t weaponProtos = 0;
    double sizeX = 0;            // the map: x in [0, sizeX], z in [-sizeZ, 0], with one sector of margin
    double sizeZ = 0;
    double margin = 1200.0;
    double maxHeight = 100000.0;
};

enum Result : uint8_t
{
    OK = 0,
    BAD_COUNT,         // fewer than station + end, or more than the message holds
    NO_STATION,        // the first record is not the station, or a second station follows
    BAD_END,           // no end record at the declared end, or one before it
    BAD_TYPE,          // a record kind that does not exist
    NO_PARENT,         // a unit without a commander before it
    BAD_PROTO,         // a prototype id outside the tables
    BAD_ID,            // a unit id of another owner, or one used twice
    BAD_POSITION       // not finite, or too large to convert (off the map is only counted: Verdict::offMap)
};

inline const char *Why(Result r)
{
    switch ( r )
    {
    case OK: return "ok";
    case BAD_COUNT: return "record count";
    case NO_STATION: return "station record missing or repeated";
    case BAD_END: return "end record missing or early";
    case BAD_TYPE: return "unknown record kind";
    case NO_PARENT: return "unit without its commander";
    case BAD_PROTO: return "prototype out of range";
    case BAD_ID: return "unit id of another owner or repeated";
    case BAD_POSITION: return "position not finite or too large to convert";
    default: return "?";
    }
}

struct Verdict
{
    Result result = OK;
    uint32_t at = 0;     // the record that failed
    uint32_t offMap = 0; // records off the map or above the height cap (not proven from the sender: counted only)
};

inline Verdict Check(const Record *r, uint32_t num, const Limits &l)
{
    Verdict v;
    if ( !r || num < 2 || num > kMaxRecords )
    {
        v.result = BAD_COUNT;
        return v;
    }
    std::set<uint32_t> ids;
    int lastParent = 0;   // 2 after a commander, 5 after a station gun
    for (uint32_t i = 0; i < num; i++)
    {
        v.at = i;
        const Record &d = r[i];
        if ( i == num - 1 )
        {
            if ( d.type != 0 )
                v.result = BAD_END;
            return v;
        }
        if ( d.type == 0 )
        {
            v.result = BAD_END;
            return v;
        }
        if ( d.type > 5 )
        {
            v.result = BAD_TYPE;
            return v;
        }
        if ( (i == 0) != (d.type == 1) )
        {
            v.result = NO_STATION;
            return v;
        }
        if ( d.type == 3 && lastParent != 2 )
        {
            v.result = NO_PARENT;
            return v;
        }
        if ( d.type == 2 || d.type == 5 )
            lastParent = d.type;
        if ( d.proto >= (d.type == 4 ? l.weaponProtos : l.vehicleProtos) )
        {
            v.result = BAD_PROTO;
            return v;
        }
        if ( d.type != 4 && (d.gid >> 24) != l.owner )
        {
            v.result = BAD_ID;
            return v;
        }
        if ( !ids.insert(d.gid).second )
        {
            v.result = BAD_ID;
            return v;
        }
        if ( !std::isfinite(d.x) || !std::isfinite(d.y) || !std::isfinite(d.z) ||
             std::fabs(d.x) > 1e7 || std::fabs(d.y) > 1e7 || std::fabs(d.z) > 1e7 )
        {
            v.result = BAD_POSITION;
            return v;
        }
        if ( d.x < -l.margin || d.x > l.sizeX + l.margin || d.z > l.margin || d.z < -(l.sizeZ + l.margin) ||
             std::fabs(d.y) > l.maxHeight )
            v.offMap++;
    }
    return v;
}

}

#endif
