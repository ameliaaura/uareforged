// The CO-OP CAMPAIGN MANIFEST (src/coop_manifest.h): the codec, the check of a whole manifest, the campaign identity, a
// lost, late or repeated manifest on a guest, what the host counts, and the campaigns' chain. No SDL.
//   c++ -std=c++14 -Wall -Isrc tests/coop_manifest_test.cpp -o coop_manifest_test
#include "coop_manifest.h"

#include <cstdio>
#include <limits>
#include <string>

namespace CM = CoopManifest;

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

// a progressed host: levels won and open, upgraded vehicles, carried units, a bigger station
static CM::Manifest Sample(uint32_t id = 7)
{
    CM::Manifest m;
    m.campaign = CM::CAMP_GHORKOV;
    m.unlocked = 3;
    m.id = id;
    m.content = 0x1234abcd;
    m.rules = 0x5eed1234;
    m.maxRoboEnergy = 600000;
    m.maxReloadConst = 12000;
    m.beamEnergy = 2400;
    m.contact[1] = m.contact[6] = 1;
    m.levels.assign(80, 1);
    m.levels[0] = 0;
    m.levels[71] = 3;
    m.levels[72] = 2;
    m.levels[50] = 4;
    for ( int i = 1; i < 250; i += 3 )
    {
        CM::Vehicle v;
        v.id = (uint16_t)i;
        v.mask = (uint8_t)(i % 2 ? 0x02 : 0x42);
        v.shield = 10 * i;
        v.energy = 1000 * i;
        v.numWeapons = 1;
        v.weapon = (int8_t)(i % 20);
        v.radar = 3;
        v.fx = 0.25f * i;
        v.fy = -12.5f;
        v.fz = 3.0f;
        v.hidden = i == 4;
        v.unhideRadar = i == 4 ? 2 : 0;
        m.vehicles.push_back(v);
    }
    for ( int i = 0; i < 30; i += 2 )
    {
        CM::Weapon w;
        w.id = (uint16_t)i;
        w.mask = 0x02;
        w.shotTime = 500 + i;
        w.shotTimeUser = 300 + i;
        w.energy = 4000 + i;
        m.weapons.push_back(w);
    }
    for ( int i = 1; i < 60; i += 5 )
    {
        CM::Building d;
        d.id = (uint16_t)i;
        d.mask = (uint8_t)(i % 3 ? 0x02 : 0x00);
        m.buildings.push_back(d);
    }
    for ( int i = 0; i < 6; i++ )
    {
        CM::Buddy d;
        d.commandId = 100 + i / 2;
        d.type = (int16_t)(1 + 3 * i);
        d.energy = 5000 + i;
        m.buddies.push_back(d);
    }
    return m;
}

static std::vector<uint8_t> Bytes(const CM::Manifest &m)
{
    std::vector<uint8_t> b;
    CM::Encode(m, &b);
    return b;
}

static int DecodeBytes(const std::vector<uint8_t> &b, CM::Manifest *m = nullptr)
{
    CM::Manifest tmp;
    return CM::Decode(b.data(), b.size(), m ? m : &tmp);
}

static void Codec()
{
    const CM::Manifest m = Sample();
    std::vector<uint8_t> b;
    Check(CM::Encode(m, &b), "a progressed host's manifest encodes");
    Check(b.size() == CM::SizeFor(80, m.vehicles.size(), m.weapons.size(), m.buildings.size(), 6), "its size is what the counts give");
    CM::Manifest back;
    Check(CM::Decode(b.data(), b.size(), &back) == CM::MR_OK && back == m, "and decodes to exactly the same state");
    Check(b[7] == CoopDifficulty::NORMAL && b[46] == CoopDifficulty::kFlagScaling, "the default options: Normal, scaling on");
    // every difficulty and both scaling settings travel exactly; a manifest that differs only in them is another state
    for ( int d = 0; d < 3; d++ )
        for ( int f = 0; f < 2; f++ )
        {
            CM::Manifest o = Sample();
            o.options.level = (uint8_t)d;
            o.options.flags = (uint8_t)f;
            CM::Manifest got;
            Check(DecodeBytes(Bytes(o), &got) == CM::MR_OK && got.options.level == d && got.options.flags == f && got == o,
                  "difficulty " + std::to_string(d) + " flags " + std::to_string(f) + " round-trip");
            Check((o == m) == (d == 1 && f == 1), "options are part of the state");
        }
    // the station's movement travels exactly in byte 47 (Teleports by default); it is part of the state too
    Check(b[47] == StationFlight::TELEPORTS, "the default station movement: Teleports");
    {
        CM::Manifest o = Sample();
        o.station = StationFlight::FLIES;
        const std::vector<uint8_t> fb = Bytes(o);
        CM::Manifest got;
        Check(fb.size() == b.size() && fb[47] == StationFlight::FLIES, "Flies is byte 47, the size unchanged");
        Check(DecodeBytes(fb, &got) == CM::MR_OK && got.station == StationFlight::FLIES && got == o, "Flies round-trips");
        Check(!(o == m), "a manifest that differs only in the station's movement is another state");
    }
    // the station's turning travels exactly in byte 62 (Off by default); it is part of the state too
    Check(b[62] == StationTurn::OFF && b[63] == 0, "the default station turning: Off");
    {
        CM::Manifest o = Sample();
        o.turning = StationTurn::ON;
        const std::vector<uint8_t> tb = Bytes(o);
        CM::Manifest got;
        Check(tb.size() == b.size() && tb[62] == StationTurn::ON, "turning On is byte 62, the size unchanged");
        Check(DecodeBytes(tb, &got) == CM::MR_OK && got.turning == StationTurn::ON && got == o, "turning On round-trips");
        Check(!(o == m), "a manifest that differs only in the station's turning is another state");
    }
    // the saved game offered for a resume travels exactly in bytes 52..61 (none by default); it is part of the state too
    Check(CM::GetU32(&b[52]) == 0 && CM::GetU32(&b[56]) == 0 && CM::GetU16(&b[60]) == 0, "no saved game offered by default");
    {
        CM::Manifest o = Sample();
        o.resume.id = 0xfeedbeef;
        o.resume.date = 1796600000u;
        o.resume.level = 21;
        const std::vector<uint8_t> rb = Bytes(o);
        CM::Manifest got;
        Check(rb.size() == b.size() && CM::GetU32(&rb[52]) == 0xfeedbeef && CM::GetU32(&rb[56]) == 1796600000u && CM::GetU16(&rb[60]) == 21,
              "the offer is bytes 52..61, the size unchanged");
        Check(DecodeBytes(rb, &got) == CM::MR_OK && got.resume == o.resume && got == o, "the offer reads back the same");
        Check(!(o == m), "a manifest that differs only in the offer is another state (a READY for it names it)");
    }
    // an empty campaign state (a fresh commander) is a manifest too
    CM::Manifest e;
    e.id = 1;
    e.content = 9;
    e.rules = 3;
    Check(DecodeBytes(Bytes(e), &back) == CM::MR_OK && back == e && back.levels.empty(), "an empty state round-trips");
    // float bits are kept exactly
    CM::Manifest f = Sample();
    f.vehicles[0].fx = 0.1f;
    Check(DecodeBytes(Bytes(f), &back) == CM::MR_OK && back.vehicles[0].fx == 0.1f, "a gun position is kept bit for bit");
    // too many records: nothing is encoded
    CM::Manifest big = Sample();
    big.levels.assign(CM::kMaxLevels + 1, 1);
    std::vector<uint8_t> nb;
    Check(!CM::Encode(big, &nb), "more levels than the limit: not encoded");
    Check(CM::kMaxBytes < 32 * CM::kPiece, "the largest manifest fits the pieces an acknowledgement can name");
}

static void Whole()
{
    const std::vector<uint8_t> good = Bytes(Sample());
    CM::Manifest keep = Sample(99), out = keep;
    // every refusal leaves the receiver's state as it was
    auto refused = [&](std::vector<uint8_t> b, int want, const char *what) {
        out = keep;
        const int r = CM::Decode(b.data(), b.size(), &out);
        Check(r == want, std::string(what) + ": " + CM::RefusalName(r));
        Check(out == keep, std::string(what) + ": nothing taken");
    };
    refused(std::vector<uint8_t>(good.begin(), good.begin() + 20), CM::MR_SIZE, "shorter than a header");
    refused(std::vector<uint8_t>(good.begin(), good.end() - 1), CM::MR_SIZE, "one byte short");
    { std::vector<uint8_t> b = good; b.push_back(0); refused(b, CM::MR_SIZE, "a byte after the last record"); }
    { std::vector<uint8_t> b = good; b[0] ^= 1; refused(b, CM::MR_HEADER, "wrong magic"); }
    { std::vector<uint8_t> b = good; b[4] = 7; refused(b, CM::MR_HEADER, "another version"); }
    { std::vector<uint8_t> b = good; b[4] = 5; refused(b, CM::MR_HEADER, "a version 5 manifest (no station turning)"); }
    { std::vector<uint8_t> b = good; b[4] = 4; refused(b, CM::MR_HEADER, "a version 4 manifest (no saved game offer)"); }
    { std::vector<uint8_t> b = good; b[4] = 3; refused(b, CM::MR_HEADER, "a version 3 manifest (no station movement)"); }
    { std::vector<uint8_t> b = good; CM::PutU32(&b[52], 77); refused(b, CM::MR_HEADER, "an offer without its mission"); }
    { std::vector<uint8_t> b = good; CM::PutU16(&b[60], 21); refused(b, CM::MR_HEADER, "a mission without an offer"); }
    { std::vector<uint8_t> b = good; CM::PutU32(&b[56], 5); refused(b, CM::MR_HEADER, "a date without an offer"); }
    { std::vector<uint8_t> b = good; b[62] = 2; refused(b, CM::MR_HEADER, "an unknown station turning"); }
    { std::vector<uint8_t> b = good; b[62] = 0xFF; refused(b, CM::MR_HEADER, "a high station turning byte"); }
    { std::vector<uint8_t> b = good; b[63] = 1; refused(b, CM::MR_HEADER, "the reserved byte after the turning"); }
    { std::vector<uint8_t> b = good; b[4] = 2; refused(b, CM::MR_HEADER, "a version 2 manifest (no difficulty)"); }
    { std::vector<uint8_t> b = good; b[47] = 2; refused(b, CM::MR_HEADER, "an unknown station movement"); }
    { std::vector<uint8_t> b = good; b[47] = 0xFF; refused(b, CM::MR_HEADER, "a high station movement byte"); }
    { std::vector<uint8_t> b = good; b[7] = 3; refused(b, CM::MR_HEADER, "difficulty 3 (unknown)"); }
    { std::vector<uint8_t> b = good; b[7] = 0xff; refused(b, CM::MR_HEADER, "difficulty 255"); }
    { std::vector<uint8_t> b = good; b[46] = 2; refused(b, CM::MR_HEADER, "an unknown session flag"); }
    { std::vector<uint8_t> b = good; b[46] = 0x81; refused(b, CM::MR_HEADER, "a high session flag"); }
    { std::vector<uint8_t> b = good; CM::PutU32(&b[8], 0); refused(b, CM::MR_HEADER, "manifest id 0"); }
    { std::vector<uint8_t> b = good; CM::PutU32(&b[12], 0); refused(b, CM::MR_HEADER, "no content identity"); }
    { std::vector<uint8_t> b = good; CM::PutU32(&b[48], 0); refused(b, CM::MR_HEADER, "no rules digest"); }
    { std::vector<uint8_t> b = good; b[4] = 1; refused(b, CM::MR_HEADER, "a version 1 manifest (no rules digest)"); }
    { std::vector<uint8_t> b = good; b[5] = 3; refused(b, CM::MR_CAMPAIGN, "campaign 3 (unknown)"); }
    { std::vector<uint8_t> b = good; b[5] = 0xff; refused(b, CM::MR_CAMPAIGN, "campaign 255"); }
    { std::vector<uint8_t> b = good; b[6] = 1; refused(b, CM::MR_CAMPAIGN, "a campaign that its own unlocked set does not open"); }
    { std::vector<uint8_t> b = good; b[6] = 0x0b; refused(b, CM::MR_CAMPAIGN, "an unlocked bit past the three campaigns"); }
    { std::vector<uint8_t> b = good; CM::PutU32(&b[16], (uint32_t)-5); refused(b, CM::MR_RANGE, "negative station energy"); }
    { std::vector<uint8_t> b = good; b[30] = 2; refused(b, CM::MR_RANGE, "a contact flag other than 0/1"); }
    { std::vector<uint8_t> b = good; CM::PutU16(&b[36], 300); refused(b, CM::MR_COUNT, "300 levels"); }
    { std::vector<uint8_t> b = good; CM::PutU16(&b[38], 257); refused(b, CM::MR_COUNT, "257 vehicles"); }
    { std::vector<uint8_t> b = good; CM::PutU16(&b[44], 513); refused(b, CM::MR_COUNT, "513 carried units"); }
    { std::vector<uint8_t> b = good; CM::PutU16(&b[36], 81); refused(b, CM::MR_SIZE, "a count that does not match the bytes"); }
    const size_t lv = CM::kHeadBytes, vh = lv + 80, wp = vh + Sample().vehicles.size() * CM::kVehicleBytes;
    const size_t bd = wp + Sample().weapons.size() * CM::kWeaponBytes, bu = bd + Sample().buildings.size() * CM::kBuildingBytes;
    { std::vector<uint8_t> b = good; b[lv + 3] = 5; refused(b, CM::MR_RANGE, "level status 5"); }
    { std::vector<uint8_t> b = good; CM::PutU16(&b[vh + CM::kVehicleBytes], 1); refused(b, CM::MR_ORDER, "a vehicle id repeated"); }
    { std::vector<uint8_t> b = good; CM::PutU16(&b[vh], 256); refused(b, CM::MR_ORDER, "vehicle id 256 (outside the table)"); }
    { std::vector<uint8_t> b = good; b[vh + 2] |= 1; refused(b, CM::MR_RANGE, "an enable mask naming owner 0"); }
    { std::vector<uint8_t> b = good; b[vh + 3] = 2; refused(b, CM::MR_RANGE, "an unknown vehicle flag"); }
    { std::vector<uint8_t> b = good; b[vh + 30] = 1; refused(b, CM::MR_RANGE, "a reserved vehicle byte"); }
    {
        std::vector<uint8_t> b = good;
        CM::PutU32(&b[vh + 16], CM::FloatBits(std::numeric_limits<float>::quiet_NaN()));
        refused(b, CM::MR_RANGE, "a gun position that is not a number");
    }
    { std::vector<uint8_t> b = good; CM::PutU32(&b[vh + 20], CM::FloatBits(1e9f)); refused(b, CM::MR_RANGE, "a gun position far away"); }
    { std::vector<uint8_t> b = good; CM::PutU32(&b[vh + 4], (uint32_t)-1); refused(b, CM::MR_RANGE, "a negative shield"); }
    { std::vector<uint8_t> b = good; CM::PutU16(&b[vh + 12], 100); refused(b, CM::MR_RANGE, "100 weapons on a vehicle"); }
    { std::vector<uint8_t> b = good; CM::PutU16(&b[wp], 128); refused(b, CM::MR_ORDER, "weapon id 128"); }
    { std::vector<uint8_t> b = good; CM::PutU32(&b[wp + 12], (uint32_t)-1); refused(b, CM::MR_RANGE, "negative weapon energy"); }
    { std::vector<uint8_t> b = good; CM::PutU16(&b[bd + CM::kBuildingBytes], 0); refused(b, CM::MR_ORDER, "building ids going back"); }
    { std::vector<uint8_t> b = good; b[bd + 3] = 1; refused(b, CM::MR_RANGE, "a reserved building byte"); }
    { std::vector<uint8_t> b = good; CM::PutU16(&b[bu + 4], 2); refused(b, CM::MR_BUDDY, "a carried unit of a vehicle the manifest lacks"); }
    { std::vector<uint8_t> b = good; CM::PutU32(&b[bu + 8], 0); refused(b, CM::MR_BUDDY, "a carried unit without energy"); }
    { std::vector<uint8_t> b = good; CM::PutU32(&b[bu], (uint32_t)-1); refused(b, CM::MR_BUDDY, "a negative command id"); }
    // every single-byte change of the header is either refused or decodes to a different, still valid state
    int caught = 0;
    for ( size_t i = 0; i < CM::kHeadBytes; i++ )
    {
        std::vector<uint8_t> b = good;
        b[i] ^= 0x80;
        CM::Manifest m;
        if ( CM::Decode(b.data(), b.size(), &m) != CM::MR_OK || !(m == Sample()) )
            caught++;
    }
    Check(caught == (int)CM::kHeadBytes, "no header byte is ignored");
}

static void Identity()
{
    const bool all[CM::CAMP_COUNT] = {true, true, true};
    const bool noGhor[CM::CAMP_COUNT] = {true, false, true};
    const uint32_t same[CM::CAMP_COUNT] = {11, 0x1234abcd, 33};
    const uint32_t other[CM::CAMP_COUNT] = {11, 0x1234abce, 33};
    const CM::Manifest m = Sample();
    Check(CM::CheckLocal(m, all, same) == CM::MR_OK, "the same campaign data: playable");
    Check(CM::CheckLocal(m, all, other) == CM::MR_IDENTITY, "the campaign installed with other data: refused (identity)");
    Check(CM::CheckLocal(m, noGhor, same) == CM::MR_CAMPAIGN, "the campaign not installed: refused (missing)");
    // mirrored level numbers: Resistance level 15 and Ghorkov level 15 are told apart by the campaign and its identity
    CM::Manifest r = m;
    r.campaign = CM::CAMP_RESISTANCE;
    r.content = 11;
    Check(CM::CheckLocal(r, all, same) == CM::MR_OK && CM::CheckLocal(m, all, same) == CM::MR_OK && r.content != m.content,
          "the same level number in two campaigns: two identities");
    Check(CM::CampaignOfEnv("env") == CM::CAMP_RESISTANCE && CM::CampaignOfEnv("GHOR_ENV") == CM::CAMP_GHORKOV &&
          CM::CampaignOfEnv("taer_env") == CM::CAMP_TAERKASTEN, "the three settings folders, any case");
    Check(CM::CampaignOfEnv("mymod_env") == CM::CAMP_UNKNOWN && CM::CampaignOfEnv("") == CM::CAMP_UNKNOWN &&
          CM::CampaignOfEnv("../env") == CM::CAMP_UNKNOWN, "any other folder is no campaign");
    Check(CM::Info(CM::CAMP_GHORKOV).owner == 6 && CM::Info(CM::CAMP_TAERKASTEN).owner == 4 && CM::Info(CM::CAMP_RESISTANCE).owner == 1,
          "station owners");
    Check(CM::Info(7).env == CM::Info(0).env, "an id out of range maps to the Resistance's entry (never past the table)");
}

static void Chain()
{
    Check(CM::NextAfterWin(CM::CAMP_RESISTANCE, 15) == CM::CAMP_GHORKOV, "Parasite City won: Ghorkov next");
    Check(CM::NextAfterWin(CM::CAMP_GHORKOV, 79) == CM::CAMP_TAERKASTEN, "Parasite Dome won: Taerkasten next");
    Check(CM::NextAfterWin(CM::CAMP_TAERKASTEN, 78) == -1, "The Fight for Liberation won: the end");
    Check(CM::NextAfterWin(CM::CAMP_RESISTANCE, 79) == -1 && CM::NextAfterWin(CM::CAMP_GHORKOV, 15) == -1,
          "another campaign's finale number: nothing (mirrored numbers)");
    Check(CM::NextAfterWin(CM::CAMP_UNKNOWN, 15) == -1, "an unknown campaign: no chain");
    const bool all[3] = {true, true, true}, none[3] = {false, false, false}, r[3] = {true, false, false}, rg[3] = {true, true, false};
    const bool noGhor[3] = {true, false, true};
    Check(CM::Unlocked(all, none) == 1, "a fresh commander: the Resistance only");
    Check(CM::Unlocked(all, r) == 3, "Parasite City won: Ghorkov opens");
    Check(CM::Unlocked(all, rg) == 7, "and Parasite Dome: Taerkasten opens");
    Check(CM::Unlocked(noGhor, rg) == 1, "Ghorkov not installed: neither it nor Taerkasten opens");
    Check(CM::Unlocked(r, rg) == 1, "Metropolis Dawn not installed: only the Resistance");
    const bool gOnly[3] = {false, true, false};
    Check(CM::Unlocked(all, gOnly) == 1, "Parasite Dome won without Parasite City: Taerkasten stays closed (in order)");
    Check(CM::CycleCampaign(0, 7) == 1 && CM::CycleCampaign(1, 7) == 2 && CM::CycleCampaign(2, 7) == 0, "the map key cycles");
    Check(CM::CycleCampaign(0, 1) == 0 && CM::CycleCampaign(1, 3) == 0, "only open campaigns");
}

static void Feed(CM::Stage &s, const std::vector<uint8_t> &b, uint32_t id, int *last, bool skipLast = false)
{
    const uint8_t pieces = (uint8_t)((b.size() + CM::kPiece - 1) / CM::kPiece);
    for ( uint8_t i = 0; i < pieces; i++ )
    {
        if ( skipLast && i + 1 == pieces )
            break;
        const size_t at = (size_t)i * CM::kPiece, n = std::min<size_t>(CM::kPiece, b.size() - at);
        *last = s.OnPart(id, i, b.data() + at, n);
    }
}

static CM::Open OpenFor(const std::vector<uint8_t> &b, uint32_t id, uint8_t camp = CM::CAMP_GHORKOV)
{
    CM::Open o;
    o.id = id;
    o.total = (uint32_t)b.size();
    o.sum = CM::Sum(b.data(), b.size());
    o.campaign = camp;
    o.pieces = (uint8_t)((b.size() + CM::kPiece - 1) / CM::kPiece);
    o.selRev = 4;
    return o;
}

static void Transfer()
{
    // the OPEN and ACK codecs
    const std::vector<uint8_t> b7 = Bytes(Sample(7));
    CM::Open o = OpenFor(b7, 7), o2;
    uint8_t ob[CM::kOpenBytes];
    CM::EncodeOpen(o, ob);
    Check(CM::DecodeOpen(ob, sizeof(ob), &o2) && o2.id == 7 && o2.total == b7.size() && o2.pieces == o.pieces, "OPEN round-trips");
    { uint8_t x[CM::kOpenBytes]; memcpy(x, ob, sizeof(x)); x[12] = 5; Check(!CM::DecodeOpen(x, sizeof(x), &o2), "OPEN of campaign 5: refused"); }
    { uint8_t x[CM::kOpenBytes]; memcpy(x, ob, sizeof(x)); x[13]++; Check(!CM::DecodeOpen(x, sizeof(x), &o2), "OPEN whose piece count does not match"); }
    { uint8_t x[CM::kOpenBytes]; memcpy(x, ob, sizeof(x)); CM::PutU32(x + 4, (uint32_t)CM::kMaxBytes + 1); Check(!CM::DecodeOpen(x, sizeof(x), &o2), "OPEN over the limit"); }
    Check(!CM::DecodeOpen(ob, sizeof(ob) - 1, &o2), "OPEN one byte short");
    CM::Ack a, a2;
    a.id = 7; a.status = CM::ST_HELD; a.held = 0x3f; a.level = 7; a.check = 0xabcdef01;
    uint8_t ab[CM::kAckBytes];
    CM::EncodeAck(a, ab);
    Check(CM::DecodeAck(ab, sizeof(ab), &a2) && a2.id == 7 && a2.status == CM::ST_HELD && a2.held == 0x3f && a2.level == 7 &&
          a2.check == 0xabcdef01, "ACK round-trips with the data check it carries");
    Check(!CM::DecodeAck(ab, 12, &a2), "a 12-byte ACK of the older layout: refused");
    // a HELD counts only for the manifest sent, every piece of it, without a reason
    Check(CM::HeldValid(a2, 7, 6), "HELD of the sent manifest, all six pieces");
    Check(!CM::HeldValid(a2, 8, 6), "HELD of another manifest than the one sent: not counted");
    Check(!CM::HeldValid(a2, 7, 7), "HELD naming 6 of 7 pieces: not counted");
    CM::Ack odd = a2;
    odd.reason = CM::MR_RANGE;
    Check(!CM::HeldValid(odd, 7, 6), "HELD with a refusal reason: not counted");
    // a late data check from the last campaign after the HELD carried the matching one: not judged
    Check(CM::CheckNotJudged(false, 0, 0, 7, 0x77), "a seat without the current manifest: its differing check is not judged");
    Check(CM::CheckNotJudged(true, 7, 0x77, 7, 0x77), "HELD carried the matching check of this mission: a differing late one is not judged");
    Check(!CM::CheckNotJudged(true, 7, 0x76, 7, 0x77), "HELD carried another check: the differing one is judged (other data)");
    Check(!CM::CheckNotJudged(true, 6, 0x77, 7, 0x77), "HELD carried the check of another mission: judged");
    Check(!CM::CheckNotJudged(true, 0, 0, 7, 0x77), "HELD without a check: judged as before");
    Check(CM::FullMask(17) == 0x1ffffu && CM::FullMask(32) == 0xffffffffu, "piece masks");
    { uint8_t x[CM::kAckBytes]; memcpy(x, ab, sizeof(x)); x[4] = 9; Check(!CM::DecodeAck(x, sizeof(x), &a2), "ACK with an unknown status"); }

    // whole, in order
    CM::Stage s;
    int last = 0;
    Check(s.OnOpen(o) == CM::STEP_OPENED && !s.Current(), "opened: not held yet, no READY");
    Feed(s, b7, 7, &last);
    Check(last == CM::STEP_COMPLETE && s.Current() && s.have == Sample(7), "every piece: held, exactly the host's state");
    // a repeated OPEN and repeated pieces of the held one change nothing
    Check(s.OnOpen(o) == CM::STEP_REPEAT && s.Current(), "the same OPEN again: nothing changes");
    Feed(s, b7, 7, &last);
    Check(last == CM::STEP_REPEAT && s.Current() && s.have == Sample(7), "the same pieces again: nothing changes");

    // a newer manifest is opened: the guest may not say READY on the older one any more; a piece lost holds it there
    CM::Manifest m8 = Sample(8);
    m8.levels[72] = 3;   // the next mission was won meanwhile
    const std::vector<uint8_t> b8 = Bytes(m8);
    Check(s.OnOpen(OpenFor(b8, 8)) == CM::STEP_OPENED && !s.Current(), "a newer manifest is told of: READY waits for it");
    Feed(s, b8, 8, &last, true);
    Check(last == CM::STEP_PIECE && !s.Current() && s.have.id == 7, "its last piece lost: the older one is kept but not current");
    Feed(s, b8, 8, &last);   // the host sends what is not acknowledged again
    Check(s.Current() && s.have.id == 8 && s.have.levels[72] == 3, "sent again: the newer state is held");

    // a late OPEN of the older one (it arrives after the newer): nothing changes
    Check(s.OnOpen(OpenFor(b7, 7)) == CM::STEP_STALE && s.Current() && s.have.id == 8, "a late older manifest: refused, the newer kept");
    // pieces of a manifest that is not the one being received are dropped
    Feed(s, b7, 7, &last);
    Check(last == CM::STEP_STALE && s.have.id == 8, "late pieces of the older manifest: dropped");

    // a manifest that arrives out of order: the newest OPEN wins, the older one's pieces are dropped
    CM::Stage t;
    t.OnOpen(OpenFor(Bytes(Sample(20)), 20));
    Check(t.OnOpen(OpenFor(Bytes(Sample(19)), 19)) == CM::STEP_STALE, "an OPEN older than the one being received: refused");

    // a repeat that differs fails the manifest (never a mixture of two)
    CM::Stage u;
    const std::vector<uint8_t> b9 = Bytes(Sample(9));
    u.OnOpen(OpenFor(b9, 9));
    u.OnPart(9, 0, b9.data(), CM::kPiece);
    std::vector<uint8_t> bad(b9.begin(), b9.begin() + CM::kPiece);
    bad[100] ^= 1;
    Check(u.OnPart(9, 0, bad.data(), bad.size()) == CM::STEP_FAILED && !u.Current(), "a differing repeat: the manifest fails");

    // a checksum that does not match, or content that does not decode: refused whole, the older state kept
    CM::Stage v;
    Feed(v, b7, 7, &last);   // nothing open: dropped
    Check(last == CM::STEP_STALE && v.have.id == 0, "pieces before their OPEN: dropped (sent again later)");
    v.OnOpen(OpenFor(b7, 7));
    Feed(v, b7, 7, &last);
    CM::Open wrongSum = OpenFor(b8, 8);
    wrongSum.sum ^= 1;
    v.OnOpen(wrongSum);
    Feed(v, b8, 8, &last);
    Check(last == CM::STEP_FAILED && v.reason == CM::MR_SIZE && v.have.id == 7 && !v.Current(), "a wrong checksum: refused, never held");
    std::vector<uint8_t> b10 = Bytes(Sample(10));
    b10[CM::kHeadBytes + 3] = 9;   // a level status 9
    v.OnOpen(OpenFor(b10, 10));
    Feed(v, b10, 10, &last);
    Check(last == CM::STEP_FAILED && v.reason == CM::MR_RANGE && v.have.id == 7, "content that fails the check: refused whole");
    // an OPEN naming another campaign than its bytes: refused
    const std::vector<uint8_t> b11 = Bytes(Sample(11));
    v.OnOpen(OpenFor(b11, 11, CM::CAMP_TAERKASTEN));
    Feed(v, b11, 11, &last);
    Check(last == CM::STEP_FAILED && v.have.id == 7, "an OPEN that names another campaign than the manifest: refused");
    // the next good one is held again
    const std::vector<uint8_t> b12 = Bytes(Sample(12));
    v.OnOpen(OpenFor(b12, 12));
    Feed(v, b12, 12, &last);
    Check(last == CM::STEP_COMPLETE && v.Current() && v.have.id == 12, "after a refused one the next good manifest is held");
    // a piece index past the manifest, or a short piece: dropped
    CM::Stage w;
    w.OnOpen(OpenFor(b7, 7));
    Check(w.OnPart(7, 40, b7.data(), CM::kPiece) == CM::STEP_STALE && w.OnPart(7, 0, b7.data(), 10) == CM::STEP_STALE,
          "a piece past the end or of the wrong length: dropped");
    // wrapping ids
    Check(CM::IdNewer(1, 0xfffffffe) && !CM::IdNewer(0xfffffffe, 1) && CM::IdNewer(5, 0) && !CM::IdNewer(0, 5), "ids wrap");
}

static void Host()
{
    CM::SeatView s;
    CM::Ack a;
    a.id = 5; a.status = CM::ST_HELD;
    CM::NoteAck(&s, a);
    Check(CM::SeatHolds(s, 5) && !CM::SeatHolds(s, 6), "held 5: counts for 5 only");
    a.id = 4;
    CM::NoteAck(&s, a);
    Check(s.heldId == 5, "a late acknowledgement of 4: nothing changes");
    a.id = 5;
    CM::NoteAck(&s, a);
    Check(s.heldId == 5, "a repeated acknowledgement: nothing changes");
    Check(!CM::SeatHolds(s, 0), "no manifest yet: nobody holds it");
    CM::Ack m;
    m.id = 6; m.status = CM::ST_MISSING; m.reason = CM::MR_CAMPAIGN;
    CM::NoteAck(&s, m);
    Check(CM::SeatSitsOut(s, 6) && !CM::SeatHolds(s, 6) && s.reason == CM::MR_CAMPAIGN, "a guest without the campaign sits out manifest 6");
    a.id = 7;
    CM::NoteAck(&s, a);
    Check(CM::SeatHolds(s, 7) && !CM::SeatSitsOut(s, 7), "back on a campaign it has (7): it plays again");
}

// the settings a campaign is identified by, read as the engine reads them; the Resistance without an assign.txt
static void Settings()
{
    Check(CM::Normalized("  Data = DataXP   ; read only\r\n\r\nsave=Ghorsave\n") == "data=dataxp\nsave=ghorsave\n",
          "comments, spaces around '=', case and empty lines do not count");
    Check(CM::Normalized("x = 1 ;#!routequeue = yes\n") != CM::Normalized("x = 1\n"), "the engine's own ;#! keys count");
    Check(CM::Normalized("a  b = c\n") == "a b=c\n", "inner spaces collapse");
    Check(CM::AssignOf("begin_assign\n    data   = dataxp               ; read only\n    save   = Ghorsave\nend\n", "data", "data") == "dataxp",
          "the data folder of an expansion's assign.txt");
    Check(CM::AssignOf("", "data", "data") == "data" && CM::AssignOf("", "save", "save") == "save",
          "no assign.txt (a Resistance install without one): the built-in folders");
    Check(CM::AssignOf("data = ../../etc\n", "data", "data") == "data", "a path out of the game is never a data folder");
    Check(CM::AssignOf("database = x\ndata = y\n", "data", "data") == "y", "a longer key is not the key");
    const std::string resAssign = "begin_assign\n    data   = data\n    save   = save\n    help = help\n    mov = data:mov\n    levels = levels\n    mbpix = levels:mbpix\nend\n";
    Check(CM::EffectiveAssigns("") == CM::EffectiveAssigns(resAssign), "a Resistance install without assign.txt = one whose file names the built-in folders");
    Check(CM::EffectiveAssigns("") != CM::EffectiveAssigns("data = dataxp\nsave = Ghorsave\n"), "an expansion's assigns differ");
    Check(CM::EffectiveAssigns("DATA = Data ; c\n") == CM::EffectiveAssigns(""), "case and comments do not count");
    Check(CM::StartScript("") == "data:scripts/startup.scr" && CM::StartScript("script:startup.scr ; x\n") == "script:startup.scr",
          "the start script: startup.def's first line, else the default");
    Check(CM::ScriptFile("script:startup.scr", "dataxp") == "dataxp/scripts/startup.scr" &&
          CM::ScriptFile("data:scripts/startup.scr", "data") == "data/scripts/startup.scr" && CM::ScriptFile("c:/x.scr", "data").empty(),
          "the start script as a file of the campaign's data folder");
}

// the campaigns open for the session, the next campaign after a win, the host's view of acknowledgements
static void Session()
{
    // started in Ghorkov without the Resistance's finale: Ghorkov stays open after a switch to the Resistance
    Check(CM::SessionOpen(0, 1, CM::CAMP_GHORKOV, CM::CAMP_GHORKOV, true) == 3, "started in Ghorkov: Ghorkov and the Resistance");
    Check(CM::SessionOpen(3, 1, CM::CAMP_RESISTANCE, CM::CAMP_GHORKOV, true) == 3, "after the switch to the Resistance: Ghorkov still open");
    Check(CM::SessionOpen(1, 1, CM::CAMP_RESISTANCE, CM::CAMP_TAERKASTEN, true) == 5, "started in Taerkasten: it stays open");
    Check(CM::SessionOpen(0, 1, CM::CAMP_RESISTANCE, CM::CAMP_GHORKOV, false) == 1, "a start campaign no longer installed: not offered");
    Check(CM::SessionOpen(3, 1, CM::CAMP_RESISTANCE, CM::CAMP_RESISTANCE, true) == 3, "what was open stays open");
    const bool all[3] = {true, true, true}, noGhor[3] = {true, false, true};
    Check(CM::ChainAfterWin(CM::CAMP_RESISTANCE, 15, false, true, all) == CM::CAMP_GHORKOV, "the finale won and saved: Ghorkov opens");
    Check(CM::ChainAfterWin(CM::CAMP_RESISTANCE, 15, false, false, all) == -1, "the finale won but not on disk: nothing opens");
    Check(CM::ChainAfterWin(CM::CAMP_RESISTANCE, 15, true, true, all) == -1, "a practice replay of the won finale: nothing opens");
    Check(CM::ChainAfterWin(CM::CAMP_RESISTANCE, 15, false, true, noGhor) == -1, "Ghorkov not installed: nothing opens");
    Check(CM::ChainAfterWin(CM::CAMP_GHORKOV, 79, false, true, all) == CM::CAMP_TAERKASTEN, "Parasite Dome won and saved: Taerkasten opens");
    // a seat that played a campaign again after one it could not play: it counts as playing
    CM::SeatView v;
    CM::Ack m;
    m.id = 4; m.status = CM::ST_MISSING; m.reason = CM::MR_CAMPAIGN;
    CM::NoteAck(&v, m);
    CM::Ack h;
    h.id = 5; h.status = CM::ST_HELD;
    CM::NoteAck(&v, h);
    Check(CM::SeatHolds(v, 5) && v.missingId == 0, "held after missing: no longer sitting out");
    m.id = 6;
    CM::NoteAck(&v, m);
    Check(CM::SeatSitsOut(v, 6) && !CM::SeatHolds(v, 6), "then missing again for the next one: sits out that one");
    // a manifest broken in the transfer is received again; one whose content is refused stays refused
    CM::Stage s;
    const std::vector<uint8_t> b = Bytes(Sample(30));
    std::vector<uint8_t> broken = b;
    broken[2000] ^= 0x40;   // one piece damaged on the way
    const CM::Open o = OpenFor(b, 30);
    s.OnOpen(o);
    int last = 0;
    Feed(s, broken, 30, &last);
    Check(last == CM::STEP_FAILED && s.transfer && !s.Current(), "a piece damaged on the way: a transfer failure, nothing held");
    Check(s.OnOpen(o) == CM::STEP_OPENED, "the host sends the same manifest again: received from the start");
    Feed(s, b, 30, &last);
    Check(last == CM::STEP_COMPLETE && s.Current() && s.have == Sample(30), "and held whole the second time");
    CM::Stage r;
    std::vector<uint8_t> bad = Bytes(Sample(31));
    bad[CM::kHeadBytes] = 7;   // level status 7
    r.OnOpen(OpenFor(bad, 31));
    Feed(r, bad, 31, &last);
    Check(last == CM::STEP_FAILED && !r.transfer && r.reason == CM::MR_RANGE, "refused content is no transfer failure (said to the host)");
}

static void ContentReads()
{
    CM::ContentCache cache;
    int reads = 0;
    auto read = [&]() { return (uint32_t)reads++; };
    const uint32_t start = UINT32_MAX - 2000;
    for ( uint32_t frame = 0; frame < 300; ++frame )
        cache.Get(start + frame * 16, "mod", read);
    Check(reads == 1 && cache.id == 0, "300 lobby frames across tick wrap: one read, even for missing files");
    Check(cache.Get(start + 5000, "mod", read) == 1, "refresh after five seconds");
    Check(cache.Get(start + 5001, "other", read) == 2, "another settings folder reads immediately");
    cache.valid = false;
    Check(cache.Get(start + 5002, "other", read) == 3, "reload reads immediately");
}

int main()
{
    ContentReads();
    Codec();
    Whole();
    Identity();
    Chain();
    Transfer();
    Host();
    Settings();
    Session();
    printf("coop_manifest_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
