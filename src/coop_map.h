#ifndef UA_COOP_MAP_H
#define UA_COOP_MAP_H

// 2026-12-04: contains code adapted in part from UA-Coop-Edition by Lukimator (commit 98e9c9e), GPL-2: the host's
// campaign map shown on every player's screen while the host chooses the mission (the host's won, open and locked
// regions, the region the host points at with the normal hover sound, only the host's click choosing), and the
// briefing opened on every computer with the host's briefing video started on the guests too. What is done
// differently, and why:
//   - the map a guest sees is a view model of its own (this file's View); the guest's campaign regions and profile
//     are never written (theirs saved the guest's region states and overwrote the live campaign table, then put them
//     back when the map closed: a crash or a missed close left the guest's campaign changed);
//   - the map is current state, not an event: every snapshot carries a map revision, the lobby selection's revision,
//     the campaign's identity and the map picture's region layout; the host sends the current one again until that
//     binding confirms it; a stale, repeated or foreign snapshot changes nothing, each status is checked against the
//     region enum and the selection must be a region the host could have chosen (theirs applied the selection and the
//     256 states as they came, and a lost "open" left a guest behind);
//   - every player's pointer is shown to the others, in its seat colour with its name, in coordinates normalised to
//     the map picture, with a sample number so a late packet never moves it back (theirs showed only the host's region);
//     a pointer is never a selection;
//   - the briefing is current state too: the host's open number, selection, page and video, sent again until the guest
//     shows that briefing; the video is named by a number from a fixed list (the level's own video, or one of the
//     campaign's first-contact videos) that each computer resolves to its own file; no file name crosses the network
//     (theirs sent the host's file name); a guest without the file shows the text briefing at once.
//
// The campaign map, the players' pointers on it and the briefing's state, as data. No engine types:
// tests/coop_map_test.cpp. The engine side is src/coop_map.cpp (screens, drawing, input, messages), the lifecycle stays
// with the co-op page (src/coop_page.cpp: lobby, READY, briefing, GO).
//
// Control kinds (src/coop_control.h numbering 32..39; each registered with its size, direction and phases):
//   CK_MAP_STATE     32  host -> guest  284..1084  MapState: the host's map (open or closed), its region states, the
//                                                  lobby's mission and the picture's layout, with revisions (reliable;
//                                                  sent again until CK_MAP_ACK)
//   CK_POINTER_SEND  33  guest -> host  12 bytes   PointerSend: this player's pointer on the map (unreliable)
//   CK_POINTER_STATE 34  host -> guest  12..60     PointerState: the host's hover and every player's pointer (unreliable)
//   CK_BRIEF_STATE   35  host -> guest  28 bytes   BriefState: the host's briefing as it is now (sent on change and
//                                                  again every half second while it is open)
//   CK_MAP_ACK       38  guest -> host  8 bytes    u32 map revision this guest holds, u32 0
// (36, 37 and 39: the chat, src/coop_chat.h)

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace CoopMap
{

enum Kind : uint8_t
{
    CK_MAP_STATE = 32,
    CK_POINTER_SEND = 33,
    CK_POINTER_STATE = 34,
    CK_BRIEF_STATE = 35,
    CK_MAP_ACK = 38
};

constexpr int kSeats = 4;
constexpr int kRegions = 256;                 // the campaign table's size (region 0 is no region)
constexpr size_t kMapStateHead = 20 + kRegions + 4;       // header, states, layout count and 3 zero bytes
constexpr int kLayoutMax = 200;                           // regions in a layout at most
constexpr size_t kMapStateMax = kMapStateHead + 4 * kLayoutMax;
constexpr size_t kMapAckBytes = 8;
constexpr size_t kPointerSendBytes = 12;
constexpr size_t kPointerHead = 12;
constexpr size_t kPointerEntry = 12;
constexpr size_t kPointerMax = kPointerHead + kSeats * kPointerEntry;
constexpr size_t kBriefStateBytes = 28;
constexpr uint32_t kMapResendMs = 600;        // the host's map again to a binding that has not confirmed it
constexpr uint32_t kBriefResendMs = 500;      // the host's briefing state again while it is open
constexpr int kLayoutSlack = 8;               // a region's centre may differ this much (of 256) between picture sizes

constexpr uint32_t kPointerExpireMs = 1000;   // a pointer not heard of this long is not drawn
constexpr uint32_t kPointerGapMs = 80;        // one pointer sample per sender this often at most (about 10 a second,
                                              // with room for the network's jitter)
constexpr uint32_t kPointerSendMs = 100;      // a player's own pointer goes out this often at most ...
constexpr uint32_t kPointerKeepMs = 400;      // ... and at least this often while it is on the map (so it stays shown)

// the region states of the campaign table (TMapRegionInfo::STATUS_*)
enum Status : uint8_t
{
    ST_NONE = 0,
    ST_DISABLED = 1,
    ST_ENABLED = 2,
    ST_COMPLETED = 3,
    ST_NETWORK = 4
};
inline bool StatusValid(uint8_t s) { return s <= ST_NETWORK; }
// a region the mission list offers (src/coop_campaign.h OpenMissions): open or won
inline bool Playable(uint8_t s) { return s == ST_ENABLED || s == ST_COMPLETED; }

inline void Put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
inline uint32_t Get32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
inline void Put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
inline uint16_t Get16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
// wrapping revisions: a is newer than b when ahead by less than half the space; 0 = none yet
inline bool Newer(uint32_t a, uint32_t b) { return b == 0 ? a != 0 : (int32_t)(a - b) > 0; }
inline uint32_t Next(uint32_t r) { return r + 1 ? r + 1 : 1; }

// ---- the campaign's identity ------------------------------------------------------------------------------------
// FNV-1a over every region that has a mission folder: its number and its folder name. The same campaign data gives
// the same number on every computer; a guest with another campaign set does not show the host's map.
struct CampaignId
{
    uint32_t h = 2166136261u;
    void Add(int region, const char *folder, size_t n)
    {
        if ( n == 0 )
            return;
        const uint8_t r[2] = {(uint8_t)region, (uint8_t)(region >> 8)};
        for ( uint8_t b : r )
            h = (h ^ b) * 16777619u;
        for ( size_t i = 0; i < n; i++ )
            h = (h ^ (uint8_t)folder[i]) * 16777619u;
        h = (h ^ 0xffu) * 16777619u;
    }
    uint32_t Value() const { return h ? h : 1; }
};

// ---- CK_MAP_STATE -----------------------------------------------------------------------------------------------
// payload, little-endian: 0 u32 map revision (nonzero, new on every change of anything below)  4 u32 lobby selection
// revision (src/net_shared.h selectionRev)  8 u32 campaign identity  12 u8 action (0 the lobby: the host's map is
// closed, 1 the map is open)  13 u8 0  14 u16 the chosen mission (0 none, else a region of this campaign the host
// could choose: open or won)  16 u32 the mission end the host's lobby came back from (0: none yet)  20 u8 status[256]
// (region 0's is 0).
enum Action : uint8_t { ACT_LOBBY = 0, ACT_MAP = 1 };

// The map picture's layout: every region the picture shows, with its centre in 256ths of the picture, regions in
// rising order. The same campaign at another picture size gives the same regions with centres a few 256ths apart.
struct Layout
{
    int count = 0;
    uint8_t region[kLayoutMax];
    uint8_t cx[kLayoutMax], cy[kLayoutMax];
    void Clear() { count = 0; }
    bool Add(int r, int x256, int y256)
    {
        if ( count >= kLayoutMax || r <= 0 || r >= kRegions || (count && region[count - 1] >= r) )
            return false;
        region[count] = (uint8_t)r;
        cx[count] = (uint8_t)(x256 < 0 ? 0 : x256 > 255 ? 255 : x256);
        cy[count] = (uint8_t)(y256 < 0 ? 0 : y256 > 255 ? 255 : y256);
        count++;
        return true;
    }
};
// the same regions, each centre within kLayoutSlack (an empty layout from the host: not known yet, not compared)
inline bool LayoutMatches(const Layout &host, const Layout &own)
{
    if ( host.count == 0 )
        return true;
    if ( host.count != own.count )
        return false;
    for ( int i = 0; i < host.count; i++ )
    {
        if ( host.region[i] != own.region[i] )
            return false;
        const int dx = (int)host.cx[i] - own.cx[i], dy = (int)host.cy[i] - own.cy[i];
        if ( dx > kLayoutSlack || dx < -kLayoutSlack || dy > kLayoutSlack || dy < -kLayoutSlack )
            return false;
    }
    return true;
}

struct MapState
{
    uint32_t mapRev = 0;
    uint32_t selectionRev = 0;
    uint32_t campaign = 0;
    uint8_t action = ACT_LOBBY;
    uint16_t selected = 0;
    uint32_t endSerial = 0;       // the mission end the host was back in its lobby from when it made this map
    uint8_t status[kRegions];
    Layout layout;
    MapState() { memset(status, 0, sizeof(status)); }
    // the same map shown (the revision aside)
    bool SameAs(const MapState &o) const
    {
        if ( selectionRev != o.selectionRev || campaign != o.campaign || action != o.action || selected != o.selected ||
             endSerial != o.endSerial || memcmp(status, o.status, sizeof(status)) != 0 || layout.count != o.layout.count )
            return false;
        for ( int i = 0; i < layout.count; i++ )
            if ( layout.region[i] != o.layout.region[i] || layout.cx[i] != o.layout.cx[i] || layout.cy[i] != o.layout.cy[i] )
                return false;
        return true;
    }
};

inline size_t MapStateSize(const MapState &m) { return kMapStateHead + 4 * (size_t)m.layout.count; }

// payload, little-endian: 0 u32 map revision (nonzero)  4 u32 lobby selection revision  8 u32 campaign identity
// 12 u8 action (0 the lobby: the host's map is closed, 1 the map is open)  13 u8 0  14 u16 the chosen mission (0 none,
// else an open or won region)  16 u32 the mission end the host's lobby came back from (0 none)  20 u8 status[256] (region 0's is 0)  276 u8 layout count (0..200)
// 277 u8[3] 0, then count x {u8 region (rising), u8 centre x, u8 centre y, u8 0}
inline size_t EncodeMapState(const MapState &m, uint8_t *out)
{
    const size_t n = MapStateSize(m);
    memset(out, 0, n);
    Put32(out, m.mapRev);
    Put32(out + 4, m.selectionRev);
    Put32(out + 8, m.campaign);
    out[12] = m.action;
    Put16(out + 14, m.selected);
    Put32(out + 16, m.endSerial);
    for ( int i = 1; i < kRegions; i++ )
        out[20 + i] = m.status[i];
    out[20 + kRegions] = (uint8_t)m.layout.count;
    for ( int i = 0; i < m.layout.count; i++ )
    {
        uint8_t *q = out + kMapStateHead + 4 * i;
        q[0] = m.layout.region[i];
        q[1] = m.layout.cx[i];
        q[2] = m.layout.cy[i];
    }
    return n;
}

enum MapRefuse
{
    MAP_OK = 0,
    MAP_SIZE,        // not exactly the layout's size
    MAP_RESERVED,    // a reserved byte is not 0
    MAP_REVISION,    // map revision 0
    MAP_ACTION,      // an unknown action
    MAP_STATUS,      // a region state outside the enum
    MAP_SELECTION,   // the chosen mission is not a region the host could choose
    MAP_LAYOUT       // the layout's count, order or padding is wrong
};

inline MapRefuse DecodeMapState(const uint8_t *p, size_t n, MapState *m)
{
    if ( !p || n < kMapStateHead || n > kMapStateMax || n != kMapStateHead + 4 * (size_t)p[20 + kRegions] )
        return MAP_SIZE;
    if ( p[13] || p[20] || p[21 + kRegions] || p[22 + kRegions] || p[23 + kRegions] )
        return MAP_RESERVED;
    MapState x;
    x.mapRev = Get32(p);
    x.selectionRev = Get32(p + 4);
    x.campaign = Get32(p + 8);
    x.action = p[12];
    x.selected = Get16(p + 14);
    x.endSerial = Get32(p + 16);
    if ( x.mapRev == 0 )
        return MAP_REVISION;
    if ( x.action > ACT_MAP )
        return MAP_ACTION;
    for ( int i = 1; i < kRegions; i++ )
    {
        if ( !StatusValid(p[20 + i]) )
            return MAP_STATUS;
        x.status[i] = p[20 + i];
    }
    if ( x.selected != 0 && (x.selected >= kRegions || !Playable(x.status[x.selected])) )
        return MAP_SELECTION;
    const int count = p[20 + kRegions];
    if ( count > kLayoutMax )
        return MAP_LAYOUT;
    for ( int i = 0; i < count; i++ )
    {
        const uint8_t *q = p + kMapStateHead + 4 * i;
        if ( q[3] || !x.layout.Add(q[0], q[1], q[2]) )
            return MAP_LAYOUT;
    }
    *m = x;
    return MAP_OK;
}

// What a guest makes of a decoded snapshot against the one it holds and its own campaign.
enum Take
{
    TAKE_YES = 0,
    TAKE_STALE,      // not newer than the snapshot held (a late copy or a repeat)
    TAKE_CAMPAIGN,   // another campaign than this computer's: not shown (the guest is told)
    TAKE_SELECTION   // for an older lobby selection than the one this computer took
};
inline Take TakeRule(const MapState &in, uint32_t heldMapRev, uint32_t ownCampaign, uint32_t heldSelectionRev)
{
    if ( !Newer(in.mapRev, heldMapRev) )
        return TAKE_STALE;
    if ( in.campaign != ownCampaign )
        return TAKE_CAMPAIGN;
    if ( in.selectionRev && heldSelectionRev && Newer(heldSelectionRev, in.selectionRev) )
        return TAKE_SELECTION;
    return TAKE_YES;
}

// ---- the map a player sees in a shared session ----------------------------------------------------------------
// On the host it is filled from the host's own campaign table every frame; on a guest from the host's snapshots. It
// is never the guest's campaign table: drawing and hit tests of the shared map read only this.
struct View
{
    bool valid = false;           // a snapshot (or the host's own table) is held
    MapState state;
    uint16_t hover = 0;           // the region the host points at (0 none): highlighted, with the hover sound
    // a guest back in its lobby from a mission end (awaitEnd) while the map it holds was made before that end
    // (staleEnd): that map is the one from before the mission, so no progress is shown and READY waits until the host
    // has published its map from after that end (the host may still be in its own debriefing)
    uint32_t awaitEnd = 0;
    uint32_t staleEnd = 0;

    // a guest is back from mission end `end`: the map held now is from before it unless it already names that end
    void BackFromEnd(uint32_t end)
    {
        awaitEnd = end;
        staleEnd = valid ? state.endSerial : 0;
    }
    bool AwaitsEnd() const
    {
        return awaitEnd != 0 && awaitEnd != staleEnd && (!valid || state.endSerial == staleEnd);
    }
    // a guest: the snapshot's mission is the lobby selection this computer has checked (its revision and its mission),
    // in a map from after the last mission end; until then the map shows a waiting line and READY waits (a snapshot
    // can arrive before its selection: after a mission, while this computer was still in its debriefing)
    bool Agreed(uint32_t checkedSelectionRev, int checkedMission) const
    {
        return valid && !AwaitsEnd() && state.selected != 0 && state.selectionRev == checkedSelectionRev &&
               state.selected == checkedMission;
    }

    // a region the host may point at (its name shown, the rollover picture when open)
    bool Hoverable(int r) const { return r > 0 && r < kRegions && Playable(state.status[r]); }
    // a region the host's click chooses: open or won, with a mission folder on this computer
    bool Choosable(int r, bool hasMission) const { return hasMission && Hoverable(r); }
};

// The host's click on the shared map: only the host chooses, only a region the mission list offers. A guest's click
// chooses nothing (it is not even sent: only its pointer goes to the host).
enum Click { CLICK_NONE = 0, CLICK_CHOOSE, CLICK_BRIEFING };
inline Click ClickRule(bool host, int region, bool offered, int currentMission)
{
    if ( !host || region <= 0 || region >= kRegions || !offered )
        return CLICK_NONE;
    return region == currentMission ? CLICK_BRIEFING : CLICK_CHOOSE;
}

// ---- pointers ---------------------------------------------------------------------------------------------------
// A pointer is a point of the map picture, normalised: 0..65535 across the picture's width and height (the campaign
// picture fills the menu's logical screen, whatever the window's shape or the interface size), so it lands on the same
// spot of the map on every computer.
inline uint16_t ToNorm(int px, int size)
{
    if ( size <= 0 || px <= 0 )
        return 0;
    if ( px >= size - 1 )
        return 65535;
    const uint32_t v = (uint32_t)(((uint64_t)px * 65535u + (uint32_t)(size - 1) / 2) / (uint32_t)(size - 1));
    return (uint16_t)(v > 65535u ? 65535u : v);
}
inline int FromNorm(uint16_t n, int size)
{
    if ( size <= 1 )
        return 0;
    return (int)(((uint64_t)n * (uint32_t)(size - 1) + 32767u) / 65535u);
}

// A screen point of this computer's map picture (its rectangle on screen: x0, y0, w, h, as CampaignUI::Picture gives
// it; the Reforged look's picture sits beside the co-op controls, the 1998 look's fills the screen) normalised; false
// off the picture or while the system pointer is outside the window (both then 0)
inline bool PointerToNorm(int sx, int sy, int x0, int y0, int w, int h, bool pointerInside, uint16_t *nx, uint16_t *ny)
{
    const int px = sx - x0, py = sy - y0;
    const bool in = pointerInside && px >= 0 && py >= 0 && px < w && py < h;
    *nx = in ? ToNorm(px, w) : 0;
    *ny = in ? ToNorm(py, h) : 0;
    return in;
}
// ... and where another player's normalised pointer goes on this computer's picture
inline void NormToScreen(uint16_t nx, uint16_t ny, int x0, int y0, int w, int h, int *sx, int *sy)
{
    *sx = x0 + FromNorm(nx, w);
    *sy = y0 + FromNorm(ny, h);
}

// CK_POINTER_SEND payload: 0 u32 map revision the player sees  4 u16 x  6 u16 y  8 u8 inside (1 on the map picture,
// 0 off it: x and y are then 0)  9 u8 0  10 u16 sample number (nonzero, rising per sender: an older one is dropped)
struct PointerSend
{
    uint32_t mapRev = 0;
    uint16_t x = 0, y = 0;
    uint8_t inside = 0;
    uint16_t seq = 0;
};
inline bool Newer16(uint16_t a, uint16_t b) { return b == 0 ? a != 0 : (int16_t)(a - b) > 0; }
inline size_t EncodePointerSend(const PointerSend &s, uint8_t *out)
{
    memset(out, 0, kPointerSendBytes);
    Put32(out, s.mapRev);
    Put16(out + 4, s.inside ? s.x : 0);
    Put16(out + 6, s.inside ? s.y : 0);
    out[8] = s.inside ? 1 : 0;
    Put16(out + 10, s.seq);
    return kPointerSendBytes;
}
inline bool DecodePointerSend(const uint8_t *p, size_t n, PointerSend *s)
{
    if ( !p || n != kPointerSendBytes || p[9] || p[8] > 1 )
        return false;
    PointerSend x;
    x.mapRev = Get32(p);
    x.x = Get16(p + 4);
    x.y = Get16(p + 6);
    x.inside = p[8];
    x.seq = Get16(p + 10);
    if ( x.mapRev == 0 || x.seq == 0 || (!x.inside && (x.x || x.y)) )
        return false;
    *s = x;
    return true;
}

// CK_POINTER_STATE payload: 0 u32 map revision  4 u16 the host's hover (0 none)  6 u8 count (0..4)  7 u8 0
// 8 u32 sample number (nonzero, rising: an older one is dropped), then count entries of 12 bytes: u8 seat (0..3, each at most once), u8 inside (0/1), u16 x, u16 y, u16 0, u32 the seat's binding
// generation (nonzero; a pointer is drawn only while that seat still holds that generation).
struct PointerEntry
{
    uint8_t seat = 0;
    uint8_t inside = 0;
    uint16_t x = 0, y = 0;
    uint32_t generation = 0;
};
struct PointerState
{
    uint32_t mapRev = 0;
    uint16_t hover = 0;
    uint8_t count = 0;
    uint32_t seq = 0;
    PointerEntry e[kSeats];
};
inline size_t EncodePointerState(const PointerState &s, uint8_t *out)
{
    const int n = s.count > kSeats ? kSeats : s.count;
    memset(out, 0, kPointerHead + n * kPointerEntry);
    Put32(out, s.mapRev);
    Put16(out + 4, s.hover);
    out[6] = (uint8_t)n;
    Put32(out + 8, s.seq);
    for ( int i = 0; i < n; i++ )
    {
        uint8_t *q = out + kPointerHead + i * kPointerEntry;
        q[0] = s.e[i].seat;
        q[1] = s.e[i].inside ? 1 : 0;
        Put16(q + 2, s.e[i].inside ? s.e[i].x : 0);
        Put16(q + 4, s.e[i].inside ? s.e[i].y : 0);
        Put32(q + 8, s.e[i].generation);
    }
    return kPointerHead + n * kPointerEntry;
}
inline bool DecodePointerState(const uint8_t *p, size_t n, PointerState *s)
{
    if ( !p || n < kPointerHead || n > kPointerMax || p[7] )
        return false;
    PointerState x;
    x.mapRev = Get32(p);
    x.hover = Get16(p + 4);
    x.count = p[6];
    x.seq = Get32(p + 8);
    if ( x.mapRev == 0 || x.seq == 0 || x.count > kSeats || n != kPointerHead + x.count * kPointerEntry || x.hover >= kRegions )
        return false;
    unsigned seen = 0;
    for ( int i = 0; i < x.count; i++ )
    {
        const uint8_t *q = p + kPointerHead + i * kPointerEntry;
        PointerEntry &e = x.e[i];
        e.seat = q[0];
        e.inside = q[1];
        e.x = Get16(q + 2);
        e.y = Get16(q + 4);
        e.generation = Get32(q + 8);
        if ( e.seat >= kSeats || (seen & (1u << e.seat)) || e.inside > 1 || Get16(q + 6) || e.generation == 0 ||
             (!e.inside && (e.x || e.y)) )
            return false;
        seen |= 1u << e.seat;
    }
    *s = x;
    return true;
}

// Every player's pointer as this computer knows it. The host fills it from the samples (one per sender at most every
// kPointerGapMs, for the map revision it shows) and from its own mouse; a guest from the host's POINTER_STATE. A
// pointer is drawn while heard of within kPointerExpireMs and while its seat still holds the generation it came with;
// a seat that leaves loses its pointer at once.
struct PointerTable
{
    struct Slot
    {
        bool on = false;
        uint8_t inside = 0;
        uint16_t x = 0, y = 0;
        uint32_t generation = 0;
        uint32_t heard = 0;       // wall ms of the last sample taken
        uint16_t seq = 0;         // the host: the sender's last sample number taken
    };
    Slot s[kSeats];

    void Clear()
    {
        for ( Slot &x : s )
            x = Slot();
    }
    // the host: one guest's sample. False: dropped (no seat, too soon after the last one, another generation's slot
    // still young is replaced only by a newer binding)
    bool Sample(int seat, uint32_t generation, const PointerSend &p, uint32_t now, bool rateLimit = true)
    {
        if ( seat < 0 || seat >= kSeats || generation == 0 )
            return false;
        Slot &x = s[seat];
        if ( x.on && x.generation == generation && p.seq && x.seq && !Newer16(p.seq, x.seq) )
            return false;   // an older sample (late on the network) never moves the pointer back
        if ( rateLimit && x.on && x.generation == generation && (uint32_t)(now - x.heard) < kPointerGapMs )
            return false;
        x.seq = p.seq;
        x.on = true;
        x.generation = generation;
        x.inside = p.inside;
        x.x = p.inside ? p.x : 0;
        x.y = p.inside ? p.y : 0;
        x.heard = now;
        return true;
    }
    // a guest: the host's whole picture of the pointers (seats not in it are not shown)
    void Take(const PointerState &ps, uint32_t now)
    {
        bool in[kSeats] = {false, false, false, false};
        for ( int i = 0; i < ps.count && i < kSeats; i++ )
        {
            const PointerEntry &e = ps.e[i];
            Slot &x = s[e.seat];
            in[e.seat] = true;
            x.on = true;
            x.generation = e.generation;
            x.inside = e.inside;
            x.x = e.x;
            x.y = e.y;
            x.heard = now;
        }
        for ( int i = 0; i < kSeats; i++ )
            if ( !in[i] )
                s[i] = Slot();
    }
    // pointers not heard of within the limit go (true: something went)
    bool Expire(uint32_t now, uint32_t limit = kPointerExpireMs)
    {
        bool any = false;
        for ( Slot &x : s )
            if ( x.on && (uint32_t)(now - x.heard) >= limit )
            {
                x = Slot();
                any = true;
            }
        return any;
    }
    // a seat that left, or holds another generation now, loses its pointer
    void Seat(int seat, uint32_t generationNow)
    {
        if ( seat < 0 || seat >= kSeats )
            return;
        if ( s[seat].on && s[seat].generation != generationNow )
            s[seat] = Slot();
    }
    // a pointer to draw for that seat (on the picture, fresh, current binding)
    bool Shown(int seat, uint32_t generationNow, uint32_t now) const
    {
        if ( seat < 0 || seat >= kSeats )
            return false;
        const Slot &x = s[seat];
        return x.on && x.inside && x.generation == generationNow && generationNow != 0 && (uint32_t)(now - x.heard) < kPointerExpireMs;
    }
    // the host: the state to send (every fresh pointer, the host's own included)
    PointerState State(uint32_t mapRev, uint16_t hover, uint32_t now) const
    {
        PointerState ps;
        ps.mapRev = mapRev;
        ps.hover = hover;
        for ( int i = 0; i < kSeats; i++ )
        {
            const Slot &x = s[i];
            if ( !x.on || (uint32_t)(now - x.heard) >= kPointerExpireMs )
                continue;
            PointerEntry &e = ps.e[ps.count++];
            e.seat = (uint8_t)i;
            e.inside = x.inside;
            e.x = x.inside ? x.x : 0;
            e.y = x.inside ? x.y : 0;
            e.generation = x.generation;
        }
        return ps;
    }
};

// ---- CK_BRIEF_STATE ---------------------------------------------------------------------------------------------
// The host's briefing as it is now, sent when it changes and again every kBriefResendMs while it is open; a guest keeps
// the newest one for the briefing open it shows (the open's own serial and the lobby selection) and moves its briefing
// to it. Payload: 0 u32 open serial (the KIND_BRIEF open that opened it, nonzero)  4 u32 lobby selection revision
// 8 u32 state revision (nonzero, rising)  12 u8 briefing id  13 u8 video state (0 none, 1 playing, 2 ended)
// 14 u16 video (0 none, 1 the level's own video, 2 + n the campaign's first-contact video n)  16 u32 the mission
// 20 u16 the host's page (PageCounter)  22 u16 how often the host went back to the start  24 u8 the host's briefing
// part (its stage, 0 before the first part)  25 u8 the host's element in it + 1 (0: none)  26 u16 0
enum VideoState : uint8_t { VS_NONE = 0, VS_PLAYING = 1, VS_ENDED = 2 };
constexpr uint16_t kMovieLevel = 1;           // the level's own briefing video
constexpr uint16_t kMovieFirst = 2;           // + n: first-contact video n of the campaign's list
constexpr uint16_t kMovieListMax = 32;        // the campaign's list of videos (World::MOVIE_MAX_NUMBER fits under it)
inline bool MovieIdValid(uint16_t m) { return m == 0 || m == kMovieLevel || (m >= kMovieFirst && m < kMovieFirst + kMovieListMax); }

struct BriefState
{
    uint32_t openSerial = 0;
    uint32_t selectionRev = 0;
    uint32_t stateRev = 0;
    uint8_t briefId = 0;
    uint8_t video = VS_NONE;
    uint16_t movie = 0;
    uint32_t level = 0;
    uint16_t page = 0;
    uint16_t restarts = 0;
    uint8_t stage = 0;            // the host's briefing part (TBriefengScreen Stage; 0: before the first part)
    int16_t element = -1;         // the host's element in that part (-1: none)
};
inline size_t EncodeBriefState(const BriefState &b, uint8_t *out)
{
    memset(out, 0, kBriefStateBytes);
    Put32(out, b.openSerial);
    Put32(out + 4, b.selectionRev);
    Put32(out + 8, b.stateRev);
    out[12] = b.briefId;
    out[13] = b.video;
    Put16(out + 14, b.movie);
    Put32(out + 16, b.level);
    Put16(out + 20, b.page);
    Put16(out + 22, b.restarts);
    out[24] = b.stage;
    out[25] = (uint8_t)(b.element < 0 ? 0 : b.element > 254 ? 255 : b.element + 1);
    return kBriefStateBytes;
}
inline bool DecodeBriefState(const uint8_t *p, size_t n, BriefState *b)
{
    if ( !p || n != kBriefStateBytes || Get16(p + 26) )
        return false;
    BriefState x;
    x.openSerial = Get32(p);
    x.selectionRev = Get32(p + 4);
    x.stateRev = Get32(p + 8);
    x.briefId = p[12];
    x.video = p[13];
    x.movie = Get16(p + 14);
    x.level = Get32(p + 16);
    x.page = Get16(p + 20);
    x.restarts = Get16(p + 22);
    x.stage = p[24];
    x.element = (int16_t)p[25] - 1;
    if ( x.openSerial == 0 || x.stateRev == 0 || x.briefId == 0 || x.video > VS_ENDED || x.level == 0 || x.level >= kRegions ||
         !MovieIdValid(x.movie) || ((x.video != VS_NONE) != (x.movie != 0)) )
        return false;
    *b = x;
    return true;
}

// The briefing's page as one number: how many times its part or element has changed since it opened (or since its
// last return to the start). The briefing's parts run in a loop (players, gate, key sectors, technology, enemies,
// buddies, players again ...), so a stage number cannot order them; both computers run the same briefing of the same
// mission, so they count the same changes. Stages before the first part (loading, the zoom, the video) count nothing.
struct PageCounter
{
    int stage = -1, element = -2;
    uint16_t count = 0;
    void Reset()
    {
        stage = -1;
        element = -2;
        count = 0;
    }
    // this frame's stage and element (TBriefengScreen Stage / ActiveElementID); returns the count
    uint16_t Observe(int st, int el)
    {
        if ( st < 7 || st > 27 )
            return count;
        if ( stage != -1 && (st != stage || el != element) && count < 0xffff )
            count++;
        stage = st;
        element = el;
        return count;
    }
};

// A guest's record of the host's briefing for the open it shows. Taken: only for that open (serial) and selection, and
// only a newer state revision; kept from before the briefing shows (a state can arrive before its open is ready).
struct BriefFollow
{
    uint32_t openSerial = 0;
    uint32_t selectionRev = 0;
    bool have = false;
    BriefState now;               // the newest state taken
    uint16_t restartsApplied = 0; // the host's returns to the start this guest's briefing has made too
    uint32_t behindSince = 0;     // wall ms the guest has been behind the host's page (0: not behind)

    void Begin(uint32_t serial, uint32_t selRev)
    {
        if ( serial == openSerial && selRev == selectionRev )
            return;
        BriefState keep = now;
        const bool keepIt = have && keep.openSerial == serial && keep.selectionRev == selRev;
        *this = BriefFollow();
        openSerial = serial;
        selectionRev = selRev;
        if ( keepIt )
        {
            now = keep;
            have = true;
        }
    }
    // false: for another open or selection, or not newer than the state held. A state for an open this computer has
    // not begun yet is held (the open is on its way) unless an older one is shown.
    bool Take(const BriefState &b)
    {
        if ( openSerial && (b.openSerial != openSerial || b.selectionRev != selectionRev) )
        {
            if ( !Newer(b.openSerial, openSerial) )
                return false;
            // a newer open's state before its open: held for it
            *this = BriefFollow();
            openSerial = b.openSerial;
            selectionRev = b.selectionRev;
        }
        else if ( !openSerial )
        {
            openSerial = b.openSerial;
            selectionRev = b.selectionRev;
        }
        if ( have && !Newer(b.stateRev, now.stateRev) )
            return false;
        now = b;
        have = true;
        return true;
    }
    bool VideoPlaying() const { return have && now.video == VS_PLAYING; }
    bool VideoEnded() const { return have && now.video == VS_ENDED; }
};

// What a guest's briefing does this frame to stay on the host's page: from the start once for every return to the start
// the host made (whatever order the states came in, the newest counts); a step forward when it has been behind for a
// moment; else it holds where it is (on the host's part and element, or ahead of a host whose briefing has not reached
// it yet, e.g. while the host's video plays): a guest's own timer never takes it past the host's page, and a step back
// is only ever the host's return to the start.
enum BriefMove { BM_NONE = 0, BM_RESTART, BM_NEXT, BM_HOLD };
inline BriefMove BriefDecide(BriefFollow *f, uint16_t guestPos, int guestStage, int guestElement, uint32_t now,
                             uint32_t settleMs = 300)
{
    if ( !f->have )
        return BM_NONE;
    if ( f->now.restarts != f->restartsApplied )
    {
        f->restartsApplied = f->now.restarts;
        f->behindSince = 0;
        return BM_RESTART;
    }
    // behind: fewer pages, or the same count in the same part with an earlier element (a long frame of the host's)
    const bool behind = guestPos < f->now.page ||
                        (guestPos == f->now.page && f->now.stage && guestStage == f->now.stage && guestElement < f->now.element);
    if ( !behind )
    {
        f->behindSince = 0;
        return BM_HOLD;
    }
    if ( !f->behindSince )
    {
        f->behindSince = now ? now : 1;
        return BM_NONE;
    }
    if ( (uint32_t)(now - f->behindSince) < settleMs )
        return BM_NONE;
    f->behindSince = now ? now : 1;
    return BM_NEXT;
}

// The briefing parts whose elements follow the clock (one each kBriefElementMs): a guest holding on its page keeps its
// clock short of the next element; the other stages move on by themselves within a frame.
constexpr int32_t kBriefElementMs = 2500;
inline bool ClockedStage(int stage) { return stage >= 8 && stage <= 26 && (stage - 8) % 3 == 0; }
inline int32_t HoldClock(int stage, int element, int32_t start, int32_t clock)
{
    if ( !ClockedStage(stage) || element < 0 )
        return clock;
    const int32_t limit = start + kBriefElementMs * (element + 1) - 1;
    return clock > limit ? limit : clock;
}
// Back to the briefing's first part (REWIND): only from inside its parts (the loading, the zoom and the video come
// first anyway); the stage the briefing goes to, or -1 to leave it where it is.
inline int RewindStage(int stage) { return stage >= 7 && stage <= 27 ? 7 : -1; }

} // namespace CoopMap

// ---- the engine side (src/coop_map.cpp) ---------------------------------------------------------------------------
// Everything below acts only in a shared co-op session; outside one the campaign map, the briefing and their saves are
// the single-player ones, untouched (each hook is one test of a flag).
class NC_STACK_ypaworld;
#include <string>
namespace CoopMap
{
void RegisterKinds();                     // the map, briefing and chat control kinds (once)
// the lobby: the host's OPEN CAMPAIGN MAP (for everyone); a guest's (back to the host's open map)
void HostOpen(NC_STACK_ypaworld *yw);
void GuestShow(NC_STACK_ypaworld *yw);
bool HostMapOpen();                       // the host has its map open (on a guest: as the host's last snapshot says)
bool WantsScreen();                       // the lobby is shown as the shared map here
bool Shown();                             // the shared map screen is up on this computer
void ShowLobby(NC_STACK_ypaworld *yw);    // the lobby again (after a briefing, a mission): the map or the lobby page
void Back(NC_STACK_ypaworld *yw);         // Esc / back on the shared map (the page decides first: a waiting start is
                                          // cancelled; else the host closes the map for all, a guest goes to its page)
void LeftScreen();                        // the page left the map's screen itself (a mission starts)
void HostFrame(NC_STACK_ypaworld *yw);    // the host, every menu frame from the lobby to GO: the map to every guest
                                          // binding until it confirms it
void LobbyFrame(NC_STACK_ypaworld *yw);   // every menu frame in the lobby: follow the host (guest)
void MapFrame(NC_STACK_ypaworld *yw);     // the shared map's frame, instead of the campaign map's own
bool ReadyAllowed();                      // a guest: the mission on its map is the checked lobby selection
void WonReturn();                         // a guest: back after a won mission: the host's map is shown again even if
                                          // this player had gone to its lobby page before
void BackFromEnd(unsigned endSerial);     // back in the kept lobby after that mission end: the host's map names it, a
                                          // guest waits for a map that names it before it shows progress or READY
void CampaignChanged();                   // this computer plays another campaign now: its map, layout and identity anew
void NewTransport();                      // a fresh transport session (an automatic rejoin): the map's and the chat's
                                          // numbers start again
// the briefing: opened on a guest (its id, mission, open serial and selection); shown on this computer (InitBriefing
// done); every frame while it shows; a STEP FORWARD / REWIND press (false: not applied here, a guest follows the host);
// the video's start and end (the end: after the movie player has returned)
void BriefingOpened(int briefId, int level, uint32_t openSerial, uint32_t selectionRev);
void BriefingShown(NC_STACK_ypaworld *yw, int briefId, int level, uint32_t openSerial);
void BriefFrame(NC_STACK_ypaworld *yw);
bool BriefStep(NC_STACK_ypaworld *yw, bool restart);
// the briefing's own frame (src/yw_brif.cpp), co-op only: a guest's clock held on the host's page; REWIND to the first
// part (false: not a co-op briefing, the single-player way is taken)
void BriefClock(NC_STACK_ypaworld *yw);
bool BriefRewind(NC_STACK_ypaworld *yw);
void MovieStarts(NC_STACK_ypaworld *yw);
void MovieEnds(NC_STACK_ypaworld *yw);
bool InMovie();                           // a briefing video is playing (messages that change screens wait for its end)
bool GuestOverlay(std::string *line);     // a guest's briefing line about the host's video (false: none)
void SessionEnd();
#ifdef UA_TEST_HOOKS
void LogView(NC_STACK_ypaworld *yw, const char *why);
bool TestRegionPoint(NC_STACK_ypaworld *yw, int region, int *fx, int *fy);
int TestSelected();
int TestPage();                           // this computer's briefing page count (the host's or the guest's own)
#endif
}

#endif
