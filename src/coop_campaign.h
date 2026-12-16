#ifndef COOP_CAMPAIGN_H_INCLUDED
#define COOP_CAMPAIGN_H_INCLUDED

// CO-OP CAMPAIGN (src/coop_page.h): the rules of a campaign mission played by two to four players on one shared station
// (src/net_shared.h), as data. No engine types: tests/coop_campaign_test.cpp.
//   - The host offers only the missions its own campaign has open (enabled or completed single-player missions).
//   - Only the host's campaign counts: a won mission saves the host's progress as a single-player win does and marks
//     the mission "played together" in the host's profile; the guest's own campaign is never changed. A lost or left
//     mission saves nothing for anybody.
//   - After a win the next mission offered is the first one the win opened (still open, not yet completed).

#include <algorithm>
#include <cstdint>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace CoopCampaign
{

enum Role { ROLE_NONE = 0, ROLE_HOST = 1, ROLE_GUEST = 2 };

// how a mission ended for this machine
// (restart and return: the host's in-mission menu; the session is kept and the same seats are back in the lobby,
// src/coop_flow.h)
enum Outcome { OUT_NONE = 0, OUT_WON = 1, OUT_LOST = 2, OUT_LEFT = 3, OUT_HOST_LEFT = 4, OUT_HOST_ENDED = 5, OUT_RESTART = 6,
               OUT_RETURNED = 7 };

// After the mission, does a guest stay with the host's session (it is kept between missions; when the connection was
// really lost the guest joins the host again by itself)? After a win, a loss, the host ending the mission from its
// menu, a restart or a return to the lobby. Not when the host left the game or this player left the mission.
inline bool GuestRejoins(Outcome out)
{
    return out == OUT_WON || out == OUT_LOST || out == OUT_HOST_ENDED || out == OUT_RESTART || out == OUT_RETURNED;
}

struct EndRule
{
    bool saveProgress = false;      // the campaign progress of this machine's profile is kept (a single-player win)
    bool markTogether = false;      // the mission gets the "played together" mark in this profile
    bool countScore = false;        // the mission's score and play time are added to this profile
    bool restorePreMission = true;  // the profile goes back to the state taken before the mission
};

// What the end of a co-op mission does to this machine's profile.
inline EndRule EndFor(Role role, Outcome out)
{
    EndRule r;
    if ( role == ROLE_HOST && out == OUT_WON )
    {
        r.saveProgress = true;
        r.markTogether = true;
        r.countScore = true;
        r.restorePreMission = false;
    }
    return r;
}

// A guest never completes a campaign mission of its own: a completion there is turned into "left".
inline bool GuestMayComplete()
{
    return false;
}

// Missions a host may offer: the open single-player missions of its campaign (status 2 = open, 3 = completed, as
// TMapRegionInfo has them), by id. `status[i]` is mission i's status, `hasMap[i]` whether its files are there.
inline std::vector<int> OpenMissions(const std::vector<int> &status, const std::vector<bool> &hasMap)
{
    std::vector<int> out;
    for ( size_t i = 1; i < status.size() && i < hasMap.size(); i++ )
        if ( hasMap[i] && (status[i] == 2 || status[i] == 3) )
            out.push_back((int)i);
    return out;
}

// After a win: the first mission the win opened that is in `open` and not completed; else `current` if it is still
// offered; else the first offered mission; else 0.
inline int NextMission(const std::vector<int> &open, const std::vector<int> &passTo, const std::vector<int> &status, int current)
{
    for ( int id : passTo )
        if ( std::find(open.begin(), open.end(), id) != open.end() && id >= 0 && (size_t)id < status.size() && status[id] == 2 )
            return id;
    if ( std::find(open.begin(), open.end(), current) != open.end() )
        return current;
    return open.empty() ? 0 : open.front();
}

// ---- the "played together" marks: one profile file, a line "together <mission id>" per mission ----
inline std::set<int> ParseTogether(const std::string &text)
{
    std::set<int> out;
    std::istringstream in(text);
    std::string line;
    while ( std::getline(in, line) )
    {
        std::istringstream ls(line);
        std::string key;
        long id = 0;
        if ( (ls >> key >> id) && key == "together" && id > 0 && id < 256 )
            out.insert((int)id);
    }
    return out;
}

inline std::string FormatTogether(const std::set<int> &ids)
{
    std::string out = "; missions of this campaign won in co-op\n";
    for ( int id : ids )
        if ( id > 0 && id < 256 )
            out += "together " + std::to_string(id) + "\n";
    return out;
}

// The played-together file may be replaced only when the old one was read to its clean end (or there is none): a file
// that could not be opened or was cut short by a read error keeps its older marks.
inline bool TogetherReplaceAllowed(bool exists, bool opened, bool readToEnd)
{
    return !exists || (opened && readToEnd);
}

// ---- the host's GO in a co-op briefing ----
// Every SHOW BRIEFING has its own id (1..255, never 0); each guest's acknowledgement echoes the id and the mission.
// One to three guests: the set of guest connections the briefing was shown to is frozen when it opens; GO needs that
// very set, every one of them READY and showing this briefing of this mission, and every one's data checked.
enum GoVerdict { GO_OK = 0, GO_BLOCKED, GO_NO_GUEST, GO_NOT_READY, GO_NOT_SHOWN, GO_DATA };
struct GoGuest
{
    bool ready = false;          // it says READY
    bool acked = false;          // an acknowledgement came from its connection
    int ackBriefing = 0;         // the briefing id it acknowledged
    int ackMission = 0;          // ... and that briefing's mission (low byte)
};
struct GoState
{
    bool blocked = false;        // this computer's campaign state could not be put back
    int others = 0;              // guests in the session now
    bool sameConnection = false; // they are exactly the connections the briefing was shown to
    std::vector<GoGuest> guests; // one per guest (in seat order)
    int briefing = 0;            // the current briefing id
    int mission = 0;             // the current mission
    bool dataConfirmed = false;
    // the first guest that holds GO up (its index in guests), -1 none
    mutable int holder = -1;
};

inline GoVerdict GoCheck(const GoState &s)
{
    s.holder = -1;
    if ( s.blocked )
        return GO_BLOCKED;
    if ( s.others < 1 || s.others > 3 || !s.sameConnection || (int)s.guests.size() != s.others )
        return GO_NO_GUEST;
    for ( size_t i = 0; i < s.guests.size(); i++ )
        if ( !s.guests[i].ready )
        {
            s.holder = (int)i;
            return GO_NOT_READY;
        }
    for ( size_t i = 0; i < s.guests.size(); i++ )
    {
        const GoGuest &g = s.guests[i];
        if ( !g.acked || s.briefing == 0 || g.ackBriefing != s.briefing || g.ackMission != (s.mission & 0xff) )
        {
            s.holder = (int)i;
            return GO_NOT_SHOWN;
        }
    }
    if ( !s.dataConfirmed )
        return GO_DATA;
    return GO_OK;
}

// GO against the transport itself: the set of guest connections the briefing was checked for, and the session's
// members this moment (admission closed first; a join whose event is still queued is a member already). Extra
// members are refused and disconnected before the start goes out; a checked guest that is missing holds GO.
struct GoMembers
{
    std::vector<uint64_t> extra;     // in the session, not in the checked set: refused before any gameplay traffic
    std::vector<uint64_t> missing;   // checked, but no longer in the session: GO goes back to the lobby
    bool Startable() const { return missing.empty(); }
};

inline GoMembers CompareMembers(const std::set<uint64_t> &checked, const std::vector<uint64_t> &fresh, uint64_t me)
{
    GoMembers g;
    std::set<uint64_t> now;
    for ( uint64_t id : fresh )
        if ( id != 0 && id != me )
            now.insert(id);
    for ( uint64_t id : now )
        if ( !checked.count(id) )
            g.extra.push_back(id);
    for ( uint64_t id : checked )
        if ( !now.count(id) )
            g.missing.push_back(id);
    return g;
}

// ---- revisions (lobby messages that may arrive late or twice) ----
// Wrapping 32-bit revisions: a is newer than b when ahead by less than half the space; 0 = none yet.
inline bool RevNewer(uint32_t a, uint32_t b) { return b == 0 ? a != 0 : (int32_t)(a - b) > 0; }

// A guest takes a mission selection only when its revision is newer than the last one it took: an older selection
// arriving late (or a repeat) changes nothing.
inline bool TakeSelection(uint32_t rev, uint32_t lastTaken) { return RevNewer(rev, lastTaken); }

// A selection that reaches a guest outside its lobby (a briefing the host then cancelled, a start under way) is kept,
// the newest only, and taken once the guest is in its lobby again if it is still newer than the one it took there: a
// late close of the briefing never leaves the guest on the mission before.
struct StagedSelection
{
    uint32_t level = 0;
    uint32_t rev = 0;
    void Offer(uint32_t lvl, uint32_t r)
    {
        if ( lvl && r && RevNewer(r, rev) )
        {
            level = lvl;
            rev = r;
        }
    }
    // the kept selection when it is newer than the last one taken (it is given out once either way)
    bool Take(uint32_t lastTaken, uint32_t *lvl, uint32_t *r)
    {
        const bool use = level && rev && TakeSelection(rev, lastTaken);
        if ( use )
        {
            *lvl = level;
            *r = rev;
        }
        level = rev = 0;
        return use;
    }
    bool Held() const { return level != 0; }
};

// The host's reading of one guest READY (with its briefing acknowledgement). apply = false: an older or repeated READY
// (its READY revision is not newer than the seat's last): nothing changes. A READY for an older selection counts as
// not ready for the current one. A briefing acknowledgement counts only for the current selection, briefing id and
// mission.
struct ReadyNote
{
    bool apply = false;
    bool ready = false;
    bool ack = false;
};
inline ReadyNote ReadRule(uint32_t selRev, uint32_t curSel, uint32_t readyRev, uint32_t lastReadyRev, bool rdy, int briefId,
                          int curBrief, int briefLevel, int curLevel)
{
    ReadyNote n;
    if ( !RevNewer(readyRev, lastReadyRev) )
        return n;
    n.apply = true;
    if ( selRev != curSel )
        return n;   // ready for another selection: not ready for this one
    n.ready = rdy;
    n.ack = rdy && briefId != 0 && briefId == curBrief && briefLevel == curLevel;
    return n;
}

inline int NextBriefingId(int id)
{
    return id >= 255 ? 1 : id + 1;
}

// ---- typed fields ----
// a host address as typed: letters, digits, '.', '-', ':' and IPv6 brackets, 1..63 characters
inline bool AddressOk(const std::string &a)
{
    if ( a.empty() || a.size() > 63 )
        return false;
    for ( char c : a )
        if ( !((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '.' || c == '-' || c == ':' || c == '[' || c == ']') )
            return false;
    return true;
}

// "host" or "host:port" as typed: the host part, when no port is given or it is the one the game uses (`port`: network
// games have no other); false for any other port or an empty host
inline bool AddressHost(const std::string &typed, int port, std::string *host)
{
    const size_t colon = typed.find(':');
    if ( colon == std::string::npos )
    {
        *host = typed;
        return !typed.empty();
    }
    const std::string p = typed.substr(colon + 1);
    if ( colon == 0 || p.empty() || p.size() > 5 || p.find_first_not_of("0123456789") != std::string::npos || std::stoi(p) != port )
        return false;
    *host = typed.substr(0, colon);
    return true;
}

// a callsign as typed: printable ASCII but '|' (the session name's separator), no leading space, 1..20 characters
inline bool CallsignOk(const std::string &n)
{
    if ( n.empty() || n.size() > 20 || n[0] == ' ' )
        return false;
    for ( char c : n )
        if ( c < 32 || c > 126 || c == '|' )
            return false;
    return true;
}

// one typed character into a field of at most `maxLen` characters (backspace = '\b'); returns the new text
inline std::string TypeInto(const std::string &field, char c, size_t maxLen)
{
    std::string s = field;
    if ( c == '\b' )
    {
        if ( !s.empty() )
            s.pop_back();
    }
    else if ( c >= 32 && c <= 126 && s.size() < maxLen )
        s += c;
    return s;
}

// a run of typed characters (one frame's worth on a slow computer) into a field, each one kept only when the field
// still takes the text it makes (`ok`; an empty field always); the order is the typing order
template <class Ok> std::string TypeRun(const std::string &field, const std::string &chars, size_t maxLen, Ok ok)
{
    std::string s = field;
    for ( char c : chars )
    {
        const std::string next = TypeInto(s, c, maxLen);
        if ( next != s && (next.empty() || ok(next)) )
            s = next;
    }
    return s;
}

// The network name is independent of the campaign profile and of the ordinary multiplayer name.
// Only one valid name is ever read from the local file. A partial edit never reaches a peer.
inline std::string SavedName(std::string text)
{
    if ( !text.empty() && text.back() == '\n' ) text.pop_back();
    if ( !text.empty() && text.back() == '\r' ) text.pop_back();
    return CallsignOk(text) ? text : std::string();
}

struct NameEditor
{
    bool active = false, selected = false;
    std::string text;

    void Begin(const std::string &current)
    {
        active = selected = true;
        text = current;
    }

    void Type(const std::string &run)
    {
        // The first printable character replaces the highlighted name. An unsupported key leaves it intact.
        for ( char c : run )
        {
            std::string next = TypeInto(selected ? std::string() : text, c, 20);
            if ( (!next.empty() && CallsignOk(next)) || (next.empty() && c == '\b') )
            {
                text = next;
                selected = false;
            }
        }
    }
};

// ---- a won mission saved into an existing profile of another campaign ----
// The profile's own settings (its controls, video, sound and window layout: the blocks new_input, new_video, new_sound,
// new_shell) stay as that profile has them; everything else comes from `campaignText` (the campaign state). A block is
// a line starting with its keyword at the left margin, up to and including its "end" line.
inline bool OwnSettingsBlock(const std::string &keyword)
{
    return keyword == "new_input" || keyword == "new_video" || keyword == "new_sound" || keyword == "new_shell";
}

inline std::string KeepOwnSettings(const std::string &campaignText, const std::string &existing)
{
    std::string kept, block;
    bool in = false, keep = false;
    size_t at = 0;
    while ( at < existing.size() )
    {
        size_t end = existing.find('\n', at);
        const std::string line = existing.substr(at, end == std::string::npos ? std::string::npos : end + 1 - at);
        at = end == std::string::npos ? existing.size() : end + 1;
        std::string trimmed = line;
        while ( !trimmed.empty() && (trimmed.back() == '\n' || trimmed.back() == '\r' || trimmed.back() == ' ' || trimmed.back() == '\t') )
            trimmed.pop_back();
        if ( !in )
        {
            if ( trimmed.empty() || trimmed[0] == ' ' || trimmed[0] == '\t' || trimmed[0] == ';' )
                continue;
            const std::string word = trimmed.substr(0, trimmed.find_first_of(" \t"));
            in = true;
            keep = OwnSettingsBlock(word);
            block.clear();
        }
        block += line;
        const size_t f = trimmed.find_first_not_of(" \t");
        if ( f != std::string::npos && trimmed.compare(f, std::string::npos, "end") == 0 )
        {
            if ( keep )
                kept += block + (block.empty() || block.back() == '\n' ? "" : "\n") + "\n";
            in = false;
        }
    }
    return campaignText + kept;
}

} // namespace CoopCampaign

#endif
