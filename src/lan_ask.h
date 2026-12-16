#ifndef UA_LAN_ASK_H
#define UA_LAN_ASK_H

#include <cstdint>
#include <deque>
#include <string>
#include <vector>

// A co-op host's requests from joiners without the invite's key (src/netlib/zndNet.h SetHomeAsk). The rule: a joiner
// WITHOUT the key who comes from the home network is never seated unless the host's player chose LET IN for that very
// request, whatever "Friends outside need the invite code" says (that row is about outside addresses only). The table
// is what the host's network thread and its lobby share; the caller holds one lock around every call and reads the
// clock inside it (`now`, milliseconds, may wrap).
//  - Open(open, session): the lobby says each frame whether its player can be asked now (shown on the network, in the
//    lobby's page, not in VR, no mission starting) and which hosted session it is. Closed, or another session: every
//    request is dropped, waiting ones and granted ones alike, and Ask refuses (REFUSE: "private").
//  - Ask(endpoint, source, name): a keyless joiner. The same endpoint with the same name gets the same request's state
//    (its joins repeat once a second: harmless); the same endpoint with another name never gets that request's answer.
//    A new request needs a valid name that no other live request shows (the caller judges validity; equal names
//    compare without case), no request of the same source (address without port) alive, the source not refused in the
//    last kQuietMs nor asked in the last kSourceEveryMs, fewer than kPendingMax waiting and the overall budget
//    (kBudget new requests in kBudgetMs). Otherwise DENIED (or REFUSE for a bad or ambiguous name).
//  - Show(id): the lobby shows request `id` (the oldest waiting one). Its kWaitMs start then, so a request waiting
//    behind another one never runs out unseen; a request never shown is refused after kQueueMs.
//  - Decide(id, letIn): the player's answer, only for a request that is shown and still waiting (expiry first).
//  - Admit(endpoint, name): the transport is about to give the seat: the grant is checked against the session, the
//    endpoint and the name and used up (one seat per LET IN). A grant unused for kKeepMs is dropped.
// The answers are the transport's HOME_* values. No dependencies (tests/lan_find_test.cpp, tests/znd_transport_test.cpp).
namespace LanAsk
{

enum Said { LET_IN = 0, REFUSE = 1, ASKING = 2, DENIED = 3 };

const uint32_t kWaitMs = 30000;          // a shown request's time to be answered
const size_t kPendingMax = 3;            // waiting at once
const uint32_t kQueueMs = (uint32_t)kPendingMax * kWaitMs;   // the longest a request waits unseen behind others
const uint32_t kKeepMs = 15000;          // a LET IN's grant, and a refusal's answer to the joiner's repeats
const uint32_t kQuietMs = 20000;         // after a refusal (or no answer) the source gets no new request (longer
                                         // than kKeepMs: the quiet outlasts the kept answer)
static_assert(kQuietMs > kKeepMs, "a refused source stays quiet after its answer is forgotten");
const uint32_t kSourceEveryMs = 5000;    // one new request per source at most this often
const size_t kBudget = 6;                // new requests overall ...
const uint32_t kBudgetMs = 60000;        // ... in this time
const size_t kNameMax = 20;              // the transport's names (src/netlib/zndNet.cpp CorrectName)

struct Request
{
    uint32_t id = 0;          // never 0; never reused while the table lives
    std::string endpoint;     // the joiner's address, port (and IPv6 link-local scope): the caller's key
    std::string source;       // the joiner's address without the port (one computer)
    std::string name;         // the name the player sees and the seat gets
    uint32_t session = 0;
    uint32_t since = 0;       // asked at
    uint32_t shownAt = 0;     // shown to the player at (kWaitMs count from here)
    bool shown = false;
    int state = ASKING;       // ASKING, then LET_IN or DENIED
    uint32_t decidedAt = 0;
    bool timedOut = false;
};

// names as the player tells them apart: ASCII letters without case (the transport's names are 7-bit)
inline bool SameName(const std::string &a, const std::string &b)
{
    if ( a.size() != b.size() )
        return false;
    for ( size_t i = 0; i < a.size(); i++ )
    {
        char x = a[i], y = b[i];
        if ( x >= 'a' && x <= 'z' )
            x = (char)(x - 32);
        if ( y >= 'a' && y <= 'z' )
            y = (char)(y - 32);
        if ( x != y )
            return false;
    }
    return true;
}

// the keys of a joiner (the transport's NetAddr fields: family 4 or 6, the address's bytes, the port as it keeps it, an
// IPv6 link-local address's interface): its endpoint (address, port and scope: one request), and its source (the
// address and scope without the port: one computer), which the per-source limits count (the overall budget bounds a
// sender that changes its address)
inline std::string Hex(const uint8_t *b, int n)
{
    static const char d[] = "0123456789abcdef";
    std::string t;
    for ( int i = 0; i < n; i++ )
    {
        t += d[b[i] >> 4];
        t += d[b[i] & 15];
    }
    return t;
}
inline std::string Source(int family, const uint8_t *ip, uint32_t scope)
{
    const uint8_t sc[4] = {(uint8_t)(scope >> 24), (uint8_t)(scope >> 16), (uint8_t)(scope >> 8), (uint8_t)scope};
    return family == 6 ? "6:" + Hex(ip, 16) + "%" + Hex(sc, 4) : "4:" + Hex(ip, 4);
}
inline std::string Endpoint(int family, const uint8_t *ip, uint16_t port, uint32_t scope)
{
    const uint8_t p[2] = {(uint8_t)(port >> 8), (uint8_t)port};
    return Source(family, ip, scope) + ":" + Hex(p, 2);
}

// at least `ms` passed from `then` to `now` (a `then` a little after `now` is no time at all, never a wrapped age)
inline bool Passed(uint32_t now, uint32_t then, uint32_t ms)
{
    const int32_t d = (int32_t)(now - then);
    return d >= 0 && (uint32_t)d >= ms;
}

class Table
{
public:
    struct Counts
    {
        uint32_t asked = 0, letIn = 0, refused = 0, timedOut = 0, admitted = 0, closed = 0;   // requests
        uint32_t privateRefused = 0, badName = 0, ambiguous = 0, perSource = 0, quiet = 0, full = 0, budget = 0, otherName = 0;
    };

    // the lobby, each frame
    void Open(bool open, uint32_t session, uint32_t now)
    {
        if ( (!open || session != _session) && !_r.empty() )
        {
            for ( const Request &r : _r )
                _c.closed += r.state == ASKING || r.state == LET_IN;
            _r.clear();
            _changes++;
        }
        if ( session != _session )
        {
            _sources.clear();
            _arrivals.clear();
        }
        _open = open;
        _session = session;
        Expire(now);
    }

    // the network thread: a keyless joiner (nameOk: the caller's judgement of the name, e.g. a valid callsign)
    int Ask(const std::string &endpoint, const std::string &source, const std::string &name, bool nameOk, uint32_t now)
    {
        Expire(now);
        if ( !_open )
        {
            _c.privateRefused++;
            return REFUSE;
        }
        if ( Request *r = Find(endpoint) )
        {
            if ( r->name == name )
                return r->state;   // the same request again (its joins repeat once a second)
            _c.otherName++;
            return DENIED;         // another name from that endpoint: never the first one's answer
        }
        if ( !nameOk || name.empty() || name.size() > kNameMax )
        {
            _c.badName++;
            return REFUSE;
        }
        for ( const Request &r : _r )
            if ( SameName(r.name, name) && (r.state == ASKING || r.state == LET_IN) )
            {
                _c.ambiguous++;
                return REFUSE;     // two live requests the player could not tell apart
            }
        Source &s = SourceOf(source);
        if ( s.quietSet && !Passed(now, s.quietUntil, 0) )
        {
            _c.quiet++;
            return DENIED;
        }
        for ( const Request &r : _r )
            if ( r.source == source )
            {
                _c.perSource++;
                return DENIED;     // that computer has a request already (from another port, or another name)
            }
        if ( s.askedSet && !Passed(now, s.askedAt, kSourceEveryMs) )
        {
            _c.quiet++;
            return DENIED;
        }
        if ( Pending() >= kPendingMax )
        {
            _c.full++;
            return DENIED;
        }
        while ( !_arrivals.empty() && Passed(now, _arrivals.front(), kBudgetMs) )
            _arrivals.pop_front();
        if ( _arrivals.size() >= kBudget )
        {
            _c.budget++;
            return DENIED;
        }
        Request r;
        r.id = ++_next ? _next : ++_next;
        r.endpoint = endpoint;
        r.source = source;
        r.name = name;
        r.session = _session;
        r.since = now;
        _r.push_back(r);
        s.askedAt = now;
        s.askedSet = true;
        _arrivals.push_back(now);
        _c.asked++;
        _changes++;
        return ASKING;
    }

    // the lobby shows request `id` now: its time to be answered starts (once)
    void Show(uint32_t id, uint32_t now)
    {
        for ( Request &r : _r )
            if ( r.id == id && r.state == ASKING && !r.shown )
            {
                r.shown = true;
                r.shownAt = now;
            }
    }

    // waiting requests past their time are refused; decided ones past kKeepMs are forgotten
    void Expire(uint32_t now)
    {
        for ( size_t i = 0; i < _r.size(); )
        {
            Request &r = _r[i];
            if ( r.state == ASKING && ((r.shown && Passed(now, r.shownAt, kWaitMs)) || (!r.shown && Passed(now, r.since, kQueueMs))) )
            {
                r.state = DENIED;
                r.decidedAt = now;
                r.timedOut = true;
                _c.timedOut++;
                Quiet(r.source, now);
                _changes++;
            }
            if ( r.state != ASKING && Passed(now, r.decidedAt, kKeepMs) )
            {
                _r.erase(_r.begin() + i);
                _changes++;
                continue;
            }
            i++;
        }
    }

    // the player answered request `id` (false: no such shown, waiting request: it timed out, was answered already, or
    // the lobby closed)
    bool Decide(uint32_t id, bool letIn, uint32_t now)
    {
        Expire(now);
        if ( !_open )
            return false;
        for ( Request &r : _r )
            if ( r.id == id && r.state == ASKING && r.shown && r.session == _session )
            {
                r.state = letIn ? LET_IN : DENIED;
                r.decidedAt = now;
                if ( letIn )
                    _c.letIn++;
                else
                {
                    _c.refused++;
                    Quiet(r.source, now);
                }
                _changes++;
                return true;
            }
        return false;
    }

    // the transport gives the seat now: LET_IN once for a granted request of this session, endpoint and name
    int Admit(const std::string &endpoint, const std::string &name, uint32_t now)
    {
        Expire(now);
        if ( !_open )
        {
            _c.privateRefused++;
            return REFUSE;
        }
        for ( size_t i = 0; i < _r.size(); i++ )
        {
            const Request &r = _r[i];
            if ( r.endpoint != endpoint )
                continue;
            if ( r.state == LET_IN && r.name == name && r.session == _session )
            {
                _r.erase(_r.begin() + i);   // used up: a second seat needs a second LET IN
                _c.admitted++;
                _changes++;
                return LET_IN;
            }
            return r.state == ASKING ? ASKING : DENIED;
        }
        return DENIED;
    }

    void Clear()
    {
        if ( !_r.empty() )
            _changes++;
        _r.clear();
        _sources.clear();
        _arrivals.clear();
    }

    // the oldest waiting request (false: none)
    bool First(Request *out) const
    {
        for ( const Request &r : _r )
            if ( r.state == ASKING )
            {
                *out = r;
                return true;
            }
        return false;
    }

    // the names waiting behind the first one, oldest first
    std::vector<std::string> Behind() const
    {
        std::vector<std::string> v;
        bool first = true;
        for ( const Request &r : _r )
            if ( r.state == ASKING )
            {
                if ( !first )
                    v.push_back(r.name);
                first = false;
            }
        return v;
    }

    size_t Pending() const
    {
        size_t n = 0;
        for ( const Request &r : _r )
            n += r.state == ASKING;
        return n;
    }

    size_t Granted() const
    {
        size_t n = 0;
        for ( const Request &r : _r )
            n += r.state == LET_IN;
        return n;
    }

    bool IsOpen() const { return _open; }
    uint32_t Changes() const { return _changes; }
    const Counts &Count() const { return _c; }

private:
    struct Source
    {
        std::string key;
        uint32_t askedAt = 0, quietUntil = 0;
        bool askedSet = false, quietSet = false;
    };

    Request *Find(const std::string &endpoint)
    {
        for ( Request &r : _r )
            if ( r.endpoint == endpoint )
                return &r;
        return nullptr;
    }

    Source &SourceOf(const std::string &key)
    {
        for ( Source &s : _sources )
            if ( s.key == key )
                return s;
        if ( _sources.size() >= 64 )
            _sources.erase(_sources.begin());   // (the oldest: a source refused long ago is no longer quiet anyway)
        Source s;
        s.key = key;
        _sources.push_back(s);
        return _sources.back();
    }

    void Quiet(const std::string &source, uint32_t now)
    {
        Source &s = SourceOf(source);
        s.quietUntil = now + kQuietMs;
        s.quietSet = true;
    }

    std::vector<Request> _r;
    std::vector<Source> _sources;
    std::deque<uint32_t> _arrivals;
    Counts _c;
    bool _open = false;
    uint32_t _session = 0;
    uint32_t _next = 0, _changes = 0;
};

// The lobby's choice of rows around a request (src/coop_page_lanfind.h): pure, so the rules are tested without the page.
// After every build of the rows (Rebuild or a direct BuildRows after a router or diagnostics result):
//  - a request shown that was not shown at the last build commits at once: REFUSE is chosen, the page's fresh-press
//    barrier is set (a key pressed before it showed does nothing) and no LET IN is armed; this comes before any other
//    choosing of rows (the typed row, an old index, the step strip), which the page then skips;
//  - LET IN acts by a key only when the player chose that row after the request showed (keys, the pointer); a LET IN
//    row chosen any other way (an old index, the rows moving under it) is replaced by REFUSE.
struct Focus
{
    uint32_t committed = 0;   // the request whose REFUSE default and barrier are in place (0: none shown)
    uint32_t armed = 0;       // the request whose LET IN the player chose after it showed

    // shown: the request the rows show now (0: none); refuseRow / letInRow: its rows; selected: the row chosen now.
    // Returns the row to choose instead (-1: keep it); *commit: a new request (or none any more): the page sets its barrier
    int AfterBuild(uint32_t shown, int refuseRow, int letInRow, int selected, bool *commit)
    {
        *commit = shown != committed;
        if ( *commit )
        {
            committed = shown;
            armed = 0;
            return shown ? refuseRow : -1;
        }
        if ( shown && selected == letInRow && armed != shown )
            return refuseRow;
        return -1;
    }

    // the player moved the choice (a key, the pointer) to `row`
    void PlayerChose(int row, int letInRow)
    {
        if ( committed && row == letInRow )
            armed = committed;
    }

    // a key on LET IN of request `id` may let it in
    bool KeyMayLetIn(uint32_t id) const { return id && committed == id && armed == id; }
};

// The lobby keeps its last row (Leave / Back) among the rows it draws: blank rows are taken out from the end backwards
// (never before `from`) until at most `room` rows are left. false: still too many (no blank row left to take)
template <class Row, class Blank>
bool FitRows(std::vector<Row> &rows, size_t room, size_t from, Blank isBlank)
{
    for ( size_t i = rows.size(); rows.size() > room && i-- > from; )
        if ( isBlank(rows[i]) )
            rows.erase(rows.begin() + (long)i);
    return rows.size() <= room;
}

// Where the page's key-cap (Enter / A) goes. Without a request's question: beside the row the step strip acts on
// (stripRow). While a question shows: beside the chosen answer (REFUSE or LET IN: what the key does now), and nowhere
// while another row is chosen; never beside another row (a "Copy the invite again" the strip names, say). -1: none
inline int CueRow(bool questionShown, bool answerChosen, int chosen, int stripRow)
{
    if ( !questionShown )
        return stripRow;
    return answerChosen ? chosen : -1;
}

}

#endif
