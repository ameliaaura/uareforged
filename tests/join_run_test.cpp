// Joining a running shared mission (src/join_run.h): the baseline's records (frame, order, sizes, counts, every typed
// record's ranges), the admission rule and the transport's admission state, a returning player's debriefing row (reserved,
// used up, handed back), the host-wide hold budget, the queue of joiners and what a provisional joiner may send. No SDL.
//   c++ -std=c++14 -Wall -Isrc tests/join_run_test.cpp -o join_run_test
#include "join_run.h"
#include "net_seats.h"

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace JR = JoinRun;

static int g_checks = 0, g_failed = 0;

static void Check(bool ok, const std::string &what)
{
    g_checks++;
    if ( !ok )
    {
        g_failed++;
        printf("FAIL: %s\n", what.c_str());
    }
}

// a small, valid baseline: header, stations, one message, a sector, a construction, occupancy, build numbers, end
static std::vector<uint8_t> Baseline(JR::Header *hOut = nullptr, int extraRecords = 0)
{
    JR::Writer body;
    uint8_t st[8] = {1, 0, 0, 0, 0x34, 0x12, 0, 0x01};
    body.Add(JR::REC_STATIONS, st, sizeof(st));
    std::vector<uint8_t> msg(40, 0);
    msg[0] = 0x38;   // a message id (the engine judges the content)
    body.Add(JR::REC_MESSAGE, msg.data(), msg.size());
    JR::Cell cell;
    cell.index = 7;
    cell.owner = 1;
    cell.typeId = 12;
    uint8_t cellb[JR::kCellBytes];
    JR::EncodeCell(cell, cellb);
    body.Add(JR::REC_CELL, cellb, sizeof(cellb));
    JR::Construct c;
    c.x = 5;
    c.y = 6;
    c.building = 3;
    c.owner = 1;
    c.seq = 2;
    c.time = 4000;
    c.total = 9000;
    uint8_t cb[JR::kConstructBytes];
    JR::EncodeConstruct(c, cb);
    body.Add(JR::REC_CONSTRUCT, cb, sizeof(cb));
    uint8_t occ[8] = {1, 0, 0, 0, 0, 0, 0, 0};
    body.Add(JR::REC_OCCUPANCY, occ, sizeof(occ));
    uint8_t wm[12] = {4, 0, 0, 0, 1, 0, 0, 0, 0x05, 0x06, 2, 0};
    body.Add(JR::REC_WATERMARK, wm, sizeof(wm));
    for ( int i = 0; i < extraRecords; i++ )
        body.Add(JR::REC_MESSAGE, msg.data(), msg.size());
    JR::Header h;
    h.level = 21;
    h.startId = 0x00ABCD02u;
    h.hostTime = 120000;
    h.pauseRev = 3;
    h.pauseFlags = 2;
    h.station = 0x01001234u;
    h.fingerprint = 0xdeadbeef;
    h.records = body.records + 2;
    JR::Writer all;
    uint8_t hb[JR::kHeaderBytes];
    JR::EncodeHeader(h, hb);
    all.Add(JR::REC_HEADER, hb, sizeof(hb));
    all.bytes.insert(all.bytes.end(), body.bytes.begin(), body.bytes.end());
    all.records += body.records;
    all.Add(JR::REC_END, nullptr, 0);
    if ( hOut )
        *hOut = h;
    return all.bytes;
}

static void Frames()
{
    JR::Header h, want;
    std::vector<JR::Record> r;
    std::vector<uint8_t> b = Baseline(&want);
    Check(JR::Parse(b.data(), b.size(), &h, &r) == JR::PARSE_OK && r.size() == 8, "a valid baseline parses: 8 records");
    Check(h.level == 21 && h.startId == want.startId && h.hostTime == 120000 && h.pauseFlags == 2 && h.station == want.station &&
          h.fingerprint == 0xdeadbeef, "the header decodes as encoded");
    Check(r.front().type == JR::REC_HEADER && r.back().type == JR::REC_END, "header first, end last");
    // every truncation fails, never reads past the end
    int truncOk = 0;
    for ( size_t n = 0; n < b.size(); n++ )
        if ( JR::Parse(b.data(), n, &h, &r) != JR::PARSE_OK && r.empty() )
            truncOk++;
    Check(truncOk == (int)b.size(), "every truncation refused, nothing kept");
    // one byte more: bytes after the end
    std::vector<uint8_t> x = b;
    x.push_back(0);
    Check(JR::Parse(x.data(), x.size(), &h, &r) == JR::PARSE_TRAILING, "bytes after END refused");
    // a reserved byte, a version, an unknown type
    x = b;
    x[2] = 1;
    Check(JR::Parse(x.data(), x.size(), &h, &r) == JR::PARSE_TYPE, "a reserved byte set refused");
    x = b;
    x[1] = 2;
    Check(JR::Parse(x.data(), x.size(), &h, &r) == JR::PARSE_TYPE, "another version refused");
    x = b;
    const size_t second = JR::kRecordHead + JR::kHeaderBytes;
    x[second] = 99;
    Check(JR::Parse(x.data(), x.size(), &h, &r) == JR::PARSE_TYPE, "an unknown record type refused");
    // a length out of its type's rule (stations of 3 bytes)
    x = b;
    JR::PutU32(&x[second + 4], 3);
    Check(JR::Parse(x.data(), x.size(), &h, &r) != JR::PARSE_OK, "a length outside its rule refused");
    // the header names another record count
    {
        JR::Header hh = want;
        hh.records = want.records + 1;
        x = b;
        JR::EncodeHeader(hh, &x[JR::kRecordHead]);
        Check(JR::Parse(x.data(), x.size(), &h, &r) == JR::PARSE_COUNT, "a record count the header does not state refused");
    }
    // header twice / not first: a baseline that starts with another record
    x.assign(b.begin() + second, b.end());
    Check(JR::Parse(x.data(), x.size(), &h, &r) == JR::PARSE_ORDER, "no header first refused");
    // a bad header (magic, level 0, start 0, station 0, a reserved byte)
    for ( int k = 0; k < 4; k++ )
    {
        x = b;
        uint8_t *hp = &x[JR::kRecordHead];
        if ( k == 0 ) hp[0] ^= 1;
        if ( k == 1 ) JR::PutU32(hp + 4, 0);
        if ( k == 2 ) JR::PutU32(hp + 8, 0);
        if ( k == 3 ) hp[22] = 1;
        Check(JR::Parse(x.data(), x.size(), &h, &r) == JR::PARSE_HEADER, "a header that does not decode refused (" + std::to_string(k) + ")");
    }
    // no stations record: refused (the joiner must know which stations are alive)
    {
        JR::Writer w;
        JR::Header hh = want;
        hh.records = 2;
        uint8_t hb[JR::kHeaderBytes];
        JR::EncodeHeader(hh, hb);
        w.Add(JR::REC_HEADER, hb, sizeof(hb));
        w.Add(JR::REC_END, nullptr, 0);
        Check(JR::Parse(w.bytes.data(), w.bytes.size(), &h, &r) == JR::PARSE_ORDER, "no station list refused");
    }
    // a second stations or occupancy record: refused
    {
        std::vector<uint8_t> two = Baseline();
        JR::Header hh;
        std::vector<JR::Record> rr;
        JR::Parse(two.data(), two.size(), &hh, &rr);
        JR::Writer w;
        hh.records += 1;
        uint8_t hb[JR::kHeaderBytes];
        JR::EncodeHeader(hh, hb);
        w.Add(JR::REC_HEADER, hb, sizeof(hb));
        for ( size_t i = 1; i < rr.size(); i++ )
        {
            w.Add(rr[i].type, rr[i].p, rr[i].n);
            if ( rr[i].type == JR::REC_STATIONS )
                w.Add(rr[i].type, rr[i].p, rr[i].n);
        }
        Check(JR::Parse(w.bytes.data(), w.bytes.size(), &h, &r) == JR::PARSE_ORDER, "two station lists refused");
    }
    // without its build numbers, or with the first format's gun list (type 4): refused
    {
        JR::Header hh;
        std::vector<JR::Record> rr;
        std::vector<uint8_t> full = Baseline();
        JR::Parse(full.data(), full.size(), &hh, &rr);
        for ( int variant = 0; variant < 2; variant++ )
        {
            JR::Writer w;
            JR::Header h2 = hh;
            uint8_t hb[JR::kHeaderBytes];
            JR::EncodeHeader(h2, hb);
            w.Add(JR::REC_HEADER, hb, sizeof(hb));
            for ( size_t i = 1; i < rr.size(); i++ )
            {
                if ( rr[i].type == JR::REC_WATERMARK )
                {
                    if ( variant == 0 )
                    {
                        uint8_t g[8] = {0};
                        w.Add(JR::REC_MESSAGE, g, 0);   // (kept the count; an empty message is refused by size too)
                        continue;
                    }
                    w.Add(JR::REC_UNUSED_4, rr[i].p, rr[i].n);
                    continue;
                }
                w.Add(rr[i].type, rr[i].p, rr[i].n);
            }
            Check(JR::Parse(w.bytes.data(), w.bytes.size(), &h, &r) != JR::PARSE_OK,
                  variant == 0 ? "no build numbers refused" : "the first format's gun list refused");
        }
        // the build numbers alone missing (every other record valid): out of order
        JR::Writer w;
        JR::Header h2 = hh;
        h2.records = hh.records - 1;
        uint8_t hb[JR::kHeaderBytes];
        JR::EncodeHeader(h2, hb);
        w.Add(JR::REC_HEADER, hb, sizeof(hb));
        for ( size_t i = 1; i < rr.size(); i++ )
            if ( rr[i].type != JR::REC_WATERMARK )
                w.Add(rr[i].type, rr[i].p, rr[i].n);
        Check(JR::Parse(w.bytes.data(), w.bytes.size(), &h, &r) == JR::PARSE_ORDER, "a baseline without build numbers: out of order");
    }
    // the writer refuses to grow past the maximum (an oversized world is caught by the host before it sends)
    {
        JR::Writer w;
        std::vector<uint8_t> big(JR::kMaxMessageBytes, 1);
        for ( int i = 0; i < 80 && !w.overflow; i++ )
            w.Add(JR::REC_MESSAGE, big.data(), big.size());
        Check(w.overflow && w.bytes.size() <= JR::kMaxBaseline, "the writer stops at the maximum");
    }
}

static void Records()
{
    std::vector<uint32_t> st;
    uint8_t s1[12] = {2, 0, 0, 0, 1, 0, 0, 1, 2, 0, 0, 1};
    Check(JR::DecodeStations(s1, sizeof(s1), &st) && st.size() == 2, "stations: two");
    uint8_t s2[12] = {2, 0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1};
    Check(!JR::DecodeStations(s2, sizeof(s2), &st), "stations: one listed twice refused");
    uint8_t s3[8] = {1, 0, 0, 0, 0, 0, 0, 0};
    Check(!JR::DecodeStations(s3, sizeof(s3), &st), "stations: id 0 refused");
    uint8_t s4[8] = {2, 0, 0, 0, 1, 0, 0, 1};
    Check(!JR::DecodeStations(s4, sizeof(s4), &st), "stations: a count the length does not hold refused");
    JR::Construct c;
    uint8_t cb[JR::kConstructBytes];
    c.owner = 8;
    JR::EncodeConstruct(c, cb);
    Check(!JR::DecodeConstruct(cb, sizeof(cb), &c), "construction: an owner past 7 refused");
    c.owner = 1;
    c.time = -1;
    JR::EncodeConstruct(c, cb);
    Check(!JR::DecodeConstruct(cb, sizeof(cb), &c), "construction: a negative time refused");
    c.time = 500;
    c.total = 9000;
    JR::EncodeConstruct(c, cb);
    JR::Construct d;
    Check(JR::DecodeConstruct(cb, sizeof(cb), &d) && d.time == 500 && d.total == 9000, "construction: decodes as encoded");
    c.total = 0x7fffffff;   // the cap is checked before the sum (no overflow on the way)
    c.time = 0x7ffffff0;
    JR::EncodeConstruct(c, cb);
    Check(!JR::DecodeConstruct(cb, sizeof(cb), &d), "construction: a total past the cap refused without overflow");

    // sectors
    {
        JR::Cell k, o;
        k.index = 300;
        k.owner = 3;
        k.sectorType = 1;
        k.typeId = 44;
        k.purpose = 6;
        k.building = 9;
        k.purposeIndex = 2;
        k.power = 500;
        for ( int i = 0; i < 9; i++ )
            k.health[i] = (uint8_t)(10 * i);
        uint8_t b[JR::kCellBytes];
        JR::EncodeCell(k, b);
        Check(JR::DecodeCell(b, sizeof(b), &o) && o.index == 300 && o.owner == 3 && o.sectorType == 1 && o.typeId == 44 &&
              o.purpose == 6 && o.building == 9 && o.purposeIndex == 2 && o.power == 500 && o.health[8] == 80,
              "sector: decodes as encoded");
        b[2] = 8;
        Check(!JR::DecodeCell(b, sizeof(b), &o), "sector: an owner past 7 refused");
        JR::EncodeCell(k, b);
        b[8] = 9;
        Check(!JR::DecodeCell(b, sizeof(b), &o), "sector: an unknown purpose refused");
        JR::EncodeCell(k, b);
        b[30] = 1;
        Check(!JR::DecodeCell(b, sizeof(b), &o), "sector: a reserved byte refused");
    }
    // power stations and technology
    {
        JR::Power pw, po;
        pw.x = 4; pw.y = 9; pw.power = 2000; pw.effective = 1500;
        uint8_t b[JR::kPowerBytes];
        JR::EncodePower(pw, b);
        Check(JR::DecodePower(b, sizeof(b), &po) && po.x == 4 && po.y == 9 && po.power == 2000 && po.effective == 1500, "power: as encoded");
        pw.power = -1;
        JR::EncodePower(pw, b);
        Check(!JR::DecodePower(b, sizeof(b), &po), "power: negative refused");
        JR::Tech t, to;
        t.x = 3; t.y = 5; t.upgrade = 2; t.owner = 1;
        uint8_t tb[JR::kTechBytes];
        JR::EncodeTech(t, tb);
        Check(JR::DecodeTech(tb, sizeof(tb), &to) && to.x == 3 && to.y == 5 && to.upgrade == 2 && to.owner == 1, "technology: as encoded");
        tb[7] = 1;
        Check(!JR::DecodeTech(tb, sizeof(tb), &to), "technology: a reserved byte refused");
    }
    // actors: targets, route and progress, phase ages
    {
        JR::Actor a, o;
        a.id = 0x01000042u;
        a.aggr = 75;
        a.primType = 2;
        a.primUnit = 0x01000099u;
        a.secType = 1;
        a.secCell = 517;
        a.primPos[0] = 1200.f; a.primPos[2] = -3400.f;
        a.curWp = 2;
        a.wpCount = 4;
        for ( int w = 0; w < 4; w++ )
            for ( int i = 0; i < 3; i++ )
                a.wp[w][i] = (float)(100 * w + i);
        a.status = 3;
        a.flags = 0x1000;
        a.deadAge = 750;
        a.beamAge = -1;
        a.energyMax = 40000;
        a.scaleDelay = 1400;
        a.primCmd = 0x40001234;
        a.secCmd = 77;
        std::vector<uint8_t> b;
        Check(JR::EncodeActor(a, &b) == JR::kActorHead + 48 && JR::DecodeActor(b.data(), b.size(), &o) && o.scaleDelay == 1400 && o.id == a.id &&
              o.primCmd == 0x40001234 && o.secCmd == 77 &&
              o.aggr == 75 && o.primType == 2 && o.primUnit == a.primUnit && o.secCell == 517 && o.curWp == 2 && o.wpCount == 4 &&
              o.wp[3][2] == 302.f && o.deadAge == 750 && o.beamAge == -1 && o.energyMax == 40000 && o.primPos[2] == -3400.f,
              "actor: targets, route, progress and ages as encoded");
        // the remembered target squads: kept with no target or a unit target, never with a sector, formation or direction
        Check(JR::RememberedCmdsOk(0, 77) && JR::RememberedCmdsOk(2, 77) && JR::RememberedCmdsOk(1, 0) && JR::RememberedCmdsOk(4, 0),
              "remembered squads: allowed states");
        Check(!JR::RememberedCmdsOk(1, 77) && !JR::RememberedCmdsOk(3, 77) && !JR::RememberedCmdsOk(4, 77),
              "remembered squads: a sector, formation or direction target with one is refused");
        std::vector<uint8_t> x = b;
        x.pop_back();
        Check(!JR::DecodeActor(x.data(), x.size(), &o), "actor: a length its waypoints do not fill refused");
        x = b;
        x[7] = 33;
        Check(!JR::DecodeActor(x.data(), x.size(), &o), "actor: more than 32 waypoints refused");
        x = b;
        x[4] = 101;
        Check(!JR::DecodeActor(x.data(), x.size(), &o), "actor: aggression past 100 refused");
        x = b;
        JR::PutF32(&x[24], 0.f / 0.f);
        Check(!JR::DecodeActor(x.data(), x.size(), &o), "actor: a place that is not a number refused");
        x = b;
        JR::PutU16(&x[48], 40);
        Check(!JR::DecodeActor(x.data(), x.size(), &o), "actor: a waypoint index past the route refused");
        x = b;
        JR::PutU32(&x[72], (uint32_t)-5);
        Check(!JR::DecodeActor(x.data(), x.size(), &o), "actor: a negative age refused");
    }
    // loose actors, beams, super items, build numbers
    {
        JR::Loose l, lo;
        l.id = 77; l.owner = 2; l.proto = 15; l.status = 1; l.energy = 900; l.pos[1] = -50.f; l.rot[2] = -3;
        uint8_t b[JR::kLooseBytes];
        JR::EncodeLoose(l, b);
        Check(JR::DecodeLoose(b, sizeof(b), &lo) && lo.id == 77 && lo.owner == 2 && lo.proto == 15 && lo.energy == 900 &&
              lo.pos[1] == -50.f && lo.rot[2] == -3, "loose actor: as encoded");
        b[4] = 9;
        Check(!JR::DecodeLoose(b, sizeof(b), &lo), "loose actor: an owner past 7 refused");
        JR::Beam m, mo;
        m.station = 0x01001234u; m.left = 900; m.fx = 300; m.pos[0] = 6000.f;
        uint8_t bb[JR::kBeamBytes];
        JR::EncodeBeam(m, bb);
        Check(JR::DecodeBeam(bb, sizeof(bb), &mo) && mo.station == m.station && mo.left == 900 && mo.fx == 300 && mo.pos[0] == 6000.f,
              "beam: as encoded");
        m.slotFrom = 3; m.slotTo = 1;
        JR::EncodeBeam(m, bb);
        Check(JR::DecodeBeam(bb, sizeof(bb), &mo) && mo.slotFrom == 3 && mo.slotTo == 1, "beam: its two effect slots as encoded");
        bb[25] = 4;
        Check(!JR::DecodeBeam(bb, sizeof(bb), &mo), "beam: an effect slot flag past the two it has refused");
        m.slotFrom = m.slotTo = 0;
        m.left = 1501;
        JR::EncodeBeam(m, bb);
        Check(!JR::DecodeBeam(bb, sizeof(bb), &mo), "beam: more time left than a beam lasts refused");
        // a projectile in flight: carrier, emitter, timers, target
        JR::Missile ms, mso;
        ms.id = 0x02000510u; ms.carrier = 0x02000101u; ms.launcher = 0x02000101u; ms.proto = 17; ms.owner = 2; ms.status = 1;
        ms.pos[0] = 4100.f; ms.dir[2] = 1.f; ms.speed = 380.f; ms.energy = 2500; ms.life = 2300; ms.drive = 900; ms.type = 3;
        ms.tgtType = 2; ms.tgtUnit = 0x01000042u; ms.tgtPos[2] = -3400.f;
        uint8_t mb[JR::kMissileBytes];
        JR::EncodeMissile(ms, mb);
        Check(JR::DecodeMissile(mb, sizeof(mb), &mso) && mso.id == ms.id && mso.carrier == ms.carrier && mso.launcher == ms.launcher &&
              mso.proto == 17 && mso.owner == 2 && mso.life == 2300 && mso.drive == 900 && mso.type == 3 && mso.tgtType == 2 &&
              mso.tgtUnit == ms.tgtUnit && mso.tgtPos[2] == -3400.f && mso.speed == 380.f && mso.rot[4] == 1.f,
              "projectile: as encoded");
        Check(JR::RecordSizeOk(JR::REC_MISSILE, JR::kMissileBytes) && !JR::RecordSizeOk(JR::REC_MISSILE, JR::kMissileBytes - 1),
              "projectile: its size rule");
        uint8_t mx[JR::kMissileBytes];
        memcpy(mx, mb, sizeof(mx));
        mx[116] = 1;   // a sector target naming a unit
        Check(!JR::DecodeMissile(mx, sizeof(mx), &mso), "projectile: a unit named with another target type refused");
        memcpy(mx, mb, sizeof(mx));
        mx[116] = 3;
        Check(!JR::DecodeMissile(mx, sizeof(mx), &mso), "projectile: a formation target refused");
        memcpy(mx, mb, sizeof(mx));
        JR::PutU32(mx + 4, 0);
        Check(!JR::DecodeMissile(mx, sizeof(mx), &mso), "projectile: no carrier refused");
        memcpy(mx, mb, sizeof(mx));
        JR::PutF32(mx + 16, 0.f / 0.f);
        Check(!JR::DecodeMissile(mx, sizeof(mx), &mso), "projectile: a place that is not a number refused");
        memcpy(mx, mb, sizeof(mx));
        mx[118] = 1;
        Check(!JR::DecodeMissile(mx, sizeof(mx), &mso), "projectile: a reserved byte set refused");
        // a super item's transition as the host sends it
        JR::SuperState ss, sso;
        ss.index = 2; ss.state = 3; ss.owner = 1; ss.countDown = -16; ss.hostTime = 512340; ss.serial = 7;
        uint8_t sx[JR::kSuperStateBytes];
        JR::EncodeSuperState(ss, sx);
        Check(JR::DecodeSuperState(sx, sizeof(sx), &sso) && sso.index == 2 && sso.state == 3 && sso.owner == 1 && sso.countDown == -16 &&
              sso.hostTime == 512340 && sso.serial == 7, "super item transition: as encoded");
        sx[2] = 4;
        Check(!JR::DecodeSuperState(sx, sizeof(sx), &sso), "super item transition: an unknown state refused");
        JR::EncodeSuperState(ss, sx);
        JR::PutU32(sx + 12, 0);
        Check(!JR::DecodeSuperState(sx, sizeof(sx), &sso), "super item transition: serial 0 refused");
        JR::Super su, so;
        su.index = 1; su.state = 1; su.owner = 1; su.countDown = 9000; su.activeAge = 3000;
        uint8_t sb[JR::kSuperBytes];
        JR::EncodeSuper(su, sb);
        Check(JR::DecodeSuper(sb, sizeof(sb), &so) && so.index == 1 && so.state == 1 && so.owner == 1 && so.countDown == 9000 &&
              so.activeAge == 3000 && so.triggerAge == -1, "super item: as encoded");
        sb[2] = 4;
        Check(!JR::DecodeSuper(sb, sizeof(sb), &so), "super item: an unknown state refused");
        JR::Watermark wm;
        uint8_t w1[16] = {9, 0, 0, 0, 2, 0, 0, 0, 3, 0, 1, 0, 8, 0, 4, 0};
        Check(JR::DecodeWatermark(w1, sizeof(w1), &wm) && wm.reorderRev == 9 && wm.seqs.size() == 2 && wm.seqs[1].first == 8 &&
              wm.seqs[1].second == 4, "build numbers: as encoded");
        uint8_t w2[16] = {9, 0, 0, 0, 2, 0, 0, 0, 8, 0, 1, 0, 3, 0, 4, 0};
        Check(!JR::DecodeWatermark(w2, sizeof(w2), &wm), "build numbers: sectors out of order refused");
        uint8_t w3[12] = {9, 0, 0, 0, 2, 0, 0, 0, 3, 0, 1, 0};
        Check(!JR::DecodeWatermark(w3, sizeof(w3), &wm), "build numbers: a count the length does not hold refused");
    }
}

static void Admission()
{
    Check(JR::AdmitDecide(false, false, true, 2) == JR::ADMIT_LOBBY, "no mission: the lobby");
    Check(JR::AdmitDecide(true, false, true, 2) == JR::ADMIT_LATE, "a running mission, the switch on: a late join");
    Check(JR::AdmitDecide(true, false, false, 2) == JR::REFUSE_CLOSED, "the switch off: refused (already started)");
    Check(JR::AdmitDecide(true, false, true, 4) == JR::REFUSE_FULL, "four players: refused (full)");
    Check(JR::AdmitDecide(false, false, true, 4) == JR::REFUSE_FULL, "four players in the lobby: refused (full)");
    Check(JR::AdmitDecide(true, true, true, 2) == JR::REFUSE_ENDING, "the mission ending: refused");
    Check(JR::LockFor(true, true, 3) == 0 && JR::LockFor(true, false, 3) == 1 && JR::LockFor(true, true, 4) == 2 &&
          JR::LockFor(false, false, 1) == 0, "the transport's admission follows the switch and the seats");
    // what a provisional joiner may send: its receipts, chat, leaving, a ping answer, the control channel; never an
    // order (46), a lease (48), a lease state (49), a summary (45), an update request (24) or a world message
    Check(JR::ProvisionalMayOriginate(15) && JR::ProvisionalMayOriginate(37) && JR::ProvisionalMayOriginate(53) &&
          JR::ProvisionalMayOriginate(18) && JR::ProvisionalMayOriginate(35) && JR::ProvisionalMayOriginate(39),
          "provisional: receipts, chat, leaving, ping, control");
    Check(!JR::ProvisionalMayOriginate(46) && !JR::ProvisionalMayOriginate(48) && !JR::ProvisionalMayOriginate(49) &&
          !JR::ProvisionalMayOriginate(45) && !JR::ProvisionalMayOriginate(24) && !JR::ProvisionalMayOriginate(1),
          "provisional: no order, lease, state, summary, update request or world message");
}

static void Returns()
{
    NetSeats::Binding first, second;
    first.conn = 10;
    first.generation = 3;
    second.conn = 11;
    second.generation = 4;
    JR::ReturnsT<NetSeats::Binding> r;
    r.Note("ALPHA", 5, 2);
    r.Note("", 6, 1);
    r.Note("BRAVO", 0, 1);
    uint32_t participant = 0;
    int seat = -1;
    Check(!r.Reserve("BRAVO", first, &participant, &seat) && r.list.size() == 1, "returns: no name or no number is not remembered");
    Check(!r.Reserve("alpha", first, &participant, &seat), "returns: the exact name only");
    Check(r.Reserve("ALPHA", first, &participant, &seat) && participant == 5 && seat == 2, "returns: reserved with its number and seat");
    Check(!r.Reserve("ALPHA", second, &participant, &seat), "returns: one binding holds the reservation (a namesake gets nothing)");
    // the join failed: the row is free again, a later join takes it
    r.Release(first);
    Check(r.Has("ALPHA") && r.Reserve("ALPHA", second, &participant, &seat) && participant == 5,
          "returns: a failed join hands the row back; the next join reserves it");
    Check(!r.Consume(first), "returns: an old binding uses up nothing");
    Check(r.Consume(second) && !r.Has("ALPHA"), "returns: the commit uses the row up (one row per player)");
    Check(!r.Consume(second), "returns: used up once");
    r.Note("ALPHA", 5, 2);
    r.Note("ALPHA", 5, 3);
    Check(r.list.size() == 1 && r.Reserve("ALPHA", first, &participant, &seat) && seat == 3, "returns: one record per name, the last seat");
    r.Note("ALPHA", 6, 1);   // left again while reserved (that binding is gone): the record is the new one, free
    Check(r.Reserve("ALPHA", second, &participant, &seat) && participant == 6, "returns: a new departure replaces a stale reservation");
    for ( int i = 0; i < 40; i++ )
        r.Note("P" + std::to_string(i), (uint32_t)(10 + i), 1);
    Check(r.list.size() == JR::ReturnsT<NetSeats::Binding>::kMax, "returns: bounded");
    r.Clear();
    Check(r.list.empty(), "returns: cleared with the mission");
    Check(JR::TransportBase("REJOIN.3460") == "REJOIN" && JR::TransportBase("REJOIN") == "REJOIN" &&
          JR::TransportBase("A.12X4") == "A.12X4" && JR::TransportBase(".1234") == ".1234" && JR::TransportBase("V2.0") == "V2.0",
          "returns: a reconnect's told-apart name gives its first name back");
}

static void Budget()
{
    using JR::HoldBudget;
    HoldBudget b;
    const uint32_t t0 = 1000000;
    Check(b.WaitFor(t0, JR::kHoldLimitMs) == 0, "budget: the first hold may start at once");
    b.Begin(t0);
    Check(b.WaitFor(t0 + 100, JR::kHoldLimitMs) == JR::kHoldLimitMs, "budget: no second hold while one runs");
    b.End(t0 + 3000);
    Check(b.UsedIn(t0 + 3000) == 3000, "budget: the hold counted");
    const uint32_t w = b.WaitFor(t0 + 3000, JR::kHoldLimitMs);
    Check(w == JR::kPlayBetweenMs, "budget: 20 s of play before the next hold");
    Check(b.WaitFor(t0 + 3000 + JR::kPlayBetweenMs, JR::kHoldLimitMs) == JR::kPlayBetweenMs,
          "budget: 20 s of wall clock without play (a pause, a load, the lobby) is no play");
    b.Played(12000);
    Check(b.WaitFor(t0 + 3000 + JR::kPlayBetweenMs, JR::kHoldLimitMs) == JR::kPlayBetweenMs - 12000, "budget: play counts as it advances");
    b.Played(JR::kPlayBetweenMs);
    Check(b.played == JR::kPlayBetweenMs, "budget: play is counted up to the spacing, never past it");
    Check(b.WaitFor(t0 + 3000 + JR::kPlayBetweenMs, JR::kHoldLimitMs) == 0, "budget: then the next may start");
    {
        HoldBudget f;
        f.Played(JR::kPlayBetweenMs);
        Check(f.played == 0 && f.WaitFor(t0, JR::kHoldLimitMs) == 0, "budget: play before any hold changes nothing");
        f.Begin(t0);
        f.Played(5000);
        Check(f.played == 0, "budget: a hold is no play");
        f.End(t0 + 18000);
        f.Played(JR::kPlayBetweenMs);
        // one budget for the host's session: a restart keeps it, so a second slow join right after still fits only
        // once the 18 s held ages enough for a full hold (30 s in five minutes)
        const uint32_t again = f.WaitFor(t0 + 18000 + JR::kPlayBetweenMs, JR::kHoldLimitMs);
        Check(again > 200000 && again <= JR::kWindowMs, "budget: the window still counts the earlier hold");
    }
    // friends one after another, each hold as long as it may be: the 30 s in five minutes holds, whatever they do
    HoldBudget c;
    uint32_t now = t0, held = 0, starts = 0;
    while ( now < t0 + JR::kWindowMs )
    {
        const uint32_t wait = c.WaitFor(now, JR::kHoldLimitMs);
        if ( wait )
        {
            now += wait;
            c.Played(wait);
            continue;
        }
        c.Begin(now);
        now += JR::kHoldLimitMs;
        c.End(now);
        held += JR::kHoldLimitMs;
        starts++;
        Check(c.UsedIn(now) <= JR::kBudgetMs, "budget: never more than 30 s held within five minutes");
    }
    Check(starts >= 1 && held <= 2 * JR::kBudgetMs, "budget: holds at the limit are spaced out");
    // short holds back to back: each separated by at least the play time
    HoldBudget d;
    now = t0;
    uint32_t lastEnd = 0, n = 0;
    bool spaced = true;
    for ( int i = 0; i < 20; i++ )
    {
        const uint32_t wait = d.WaitFor(now, JR::kHoldLimitMs);
        now += wait;
        d.Played(wait);
        if ( lastEnd && now - lastEnd < JR::kPlayBetweenMs )
            spaced = false;
        d.Begin(now);
        now += 1500;
        d.End(now);
        lastEnd = now;
        n++;
        Check(d.UsedIn(now) <= JR::kBudgetMs, "budget: short holds stay within 30 s in five minutes");
    }
    Check(spaced && n == 20, "budget: at least 20 s of play between holds");
    d.Trim(now + JR::kWindowMs);
    Check(d.spans.empty() && d.UsedIn(now + JR::kWindowMs) == 0, "budget: old holds age out");
    // the wait is bounded (never past the window)
    Check(d.WaitFor(now, JR::kHoldLimitMs) <= JR::kWindowMs, "budget: a wait is never longer than the window");
    // the retry cooldown and the queue limit are what the engine uses
    Check(JR::kRetryCooldownMs == 30000 && JR::kQueueLimitMs >= JR::kWindowMs, "budget: retry cooldown 30 s; the queue outlasts a window");
}

static void Queue()
{
    JR::Queue<NetSeats::Binding> q;
    NetSeats::Binding a, b;
    a.conn = 1;
    a.generation = 5;
    b.conn = 2;
    b.generation = 6;
    Check(q.Add(a) && q.Add(b) && !q.Add(a), "queue: each binding once");
    Check(q.Front() == a, "queue: in the order they reported loaded");
    q.Remove(a);
    Check(q.Front() == b && q.items.size() == 1, "queue: the next one");
    NetSeats::Binding a2 = a;
    a2.generation = 7;
    Check(q.Add(a2), "queue: a new binding of the same connection is another joiner");
    q.Clear();
    Check(q.Empty(), "queue: cleared");
}

// the late-join requirement travels in the start itself, so it cannot be lost apart from it
static void LateStart()
{
    const uint32_t w = JR::LoadLevelWord(21, true);
    Check(JR::LoadLate(w) && JR::LoadLevel(w) == 21, "late start: the LOAD's level word carries the level and the late bit");
    Check(!JR::LoadLate(JR::LoadLevelWord(21, false)) && JR::LoadLevelWord(21, false) == 21,
          "late start: an ordinary start's level word is exactly its level");
    Check(JR::LoadLevel(21) == 21 && !JR::LoadLate(255), "late start: a level word without the bit reads as before");
    // a late joiner waits for its BEGIN through the whole queue and a full hold: the longest stated wait the host can
    // tell it (a full window) plus a hold still fits
    Check(JR::LateBeginWaitMs() > JR::kQueueLimitMs + JR::kHoldLimitMs && JR::LateBeginWaitMs() > JR::kWindowMs + JR::kHoldLimitMs,
          "late start: the joiner's wait for BEGIN outlasts the host's queue and hold limits");
}

int main()
{
    Frames();
    Records();
    Admission();
    Returns();
    Budget();
    Queue();
    LateStart();
    printf("join_run_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
