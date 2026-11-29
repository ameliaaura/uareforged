#include "report_list.h"
#include "report_logic.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace ReportList
{

namespace
{
bool Digits(const std::string &s, size_t maxLen)
{
    return !s.empty() && s.size() <= maxLen && s.find_first_not_of("0123456789") == std::string::npos;
}

bool KnownTicketStatus(const std::string &s)
{
    return s == "new" || s == "looking" || s == "planned" || s == "fixed" || s == "not_planned";
}

std::string Trim(const std::string &s)
{
    size_t a = 0, b = s.size();
    while ( a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r') ) a++;
    while ( b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r') ) b--;
    return s.substr(a, b - a);
}

// "key = value" (the value as it is, trimmed); false for anything else
bool KeyValue(const std::string &line, std::string *k, std::string *v)
{
    const size_t eq = line.find('=');
    if ( eq == std::string::npos )
        return false;
    *k = Trim(line.substr(0, eq));
    *v = Trim(line.substr(eq + 1));
    return !k->empty();
}

// one line of text: newlines, tabs and '|' become spaces (the file's separator), then cleaned
std::string OneLine(const std::string &s)
{
    std::string o = s;
    for (char &c : o)
        if ( c == '\n' || c == '\r' || c == '\t' || c == '|' )
            c = ' ';
    return ReportLogic::Clean(o);
}

bool ParseEntry(const std::string &v, Entry *e)
{
    // ref|sent|type|state|ticket|ticketStatus|fixedIn|checked|wasPublic|words (words last: may hold anything but '|')
    std::vector<std::string> p;
    size_t at = 0;
    for (int i = 0; i < 9; i++)
    {
        const size_t bar = v.find('|', at);
        if ( bar == std::string::npos )
            return false;
        p.push_back(v.substr(at, bar - at));
        at = bar + 1;
    }
    p.push_back(v.substr(at));
    Entry x;
    x.ref = p[0];
    if ( !ReportLogic::ValidRef(x.ref) )
        return false;
    if ( !Digits(p[1], 12) || !Digits(p[2], 1) || !Digits(p[3], 1) || !Digits(p[4], 7) || !Digits(p[7], 12) ||
         (p[8] != "0" && p[8] != "1") )
        return false;
    x.sent = atoll(p[1].c_str());
    x.type = atoi(p[2].c_str());
    x.state = atoi(p[3].c_str());
    x.ticket = atoi(p[4].c_str());
    x.ticketStatus = p[5] == "-" ? std::string() : p[5];
    x.fixedIn = p[6] == "-" ? std::string() : p[6];
    x.checked = atoll(p[7].c_str());
    x.wasPublic = p[8] == "1";
    x.words = OneLine(p[9]);
    if ( x.type < 0 || x.type >= ReportLogic::TYPE_COUNT || x.state < ST_RECEIVED || x.state > ST_PUBLIC )
        return false;
    if ( x.state == ST_PUBLIC && (x.ticket < 1 || !KnownTicketStatus(x.ticketStatus)) )
        return false;
    if ( !x.fixedIn.empty() && !ReportLogic::ValidVersion(x.fixedIn) )
        return false;
    if ( x.state != ST_PUBLIC )
    {
        x.ticket = 0;
        x.ticketStatus.clear();
        x.fixedIn.clear();
    }
    if ( ReportLogic::Utf16Length(x.words) > kWordsMax + 3 )
        x.words = FirstWords(x.words);
    *e = x;
    return true;
}
} // namespace

List Parse(const std::string &textIn, bool *damaged)
{
    List l;
    bool bad = false;
    if ( textIn.size() > kFileMax )
    {
        if ( damaged )
            *damaged = true; // over the cap: nothing from it is used (a cut prefix could look whole)
        return l;
    }
    const std::string &text = textIn;
    size_t at = 0;
    while ( at < text.size() )
    {
        const size_t nl = text.find('\n', at);
        const std::string line = Trim(text.substr(at, nl == std::string::npos ? std::string::npos : nl - at));
        at = nl == std::string::npos ? text.size() : nl + 1;
        if ( line.empty() || line[0] == ';' )
            continue;
        std::string k, v;
        if ( !KeyValue(line, &k, &v) )
        {
            bad = true;
            continue;
        }
        if ( k == "v" )
            continue;
        if ( k == "wait" )
        {
            if ( Digits(v, 12) )
                l.waitUntil = atoll(v.c_str());
            else
                bad = true;
            continue;
        }
        if ( k != "report" )
            continue; // a later version's line: kept out, not damage
        Entry e;
        if ( !ParseEntry(v, &e) )
        {
            bad = true;
            continue;
        }
        bool dup = false;
        for (const Entry &x : l.entries)
            dup = dup || x.ref == e.ref;
        if ( dup || l.entries.size() >= kMax )
        {
            bad = true;
            continue;
        }
        l.entries.push_back(e);
    }
    if ( damaged )
        *damaged = bad;
    return l;
}

std::string Serialize(const List &l)
{
    std::string s = "; Send Feedback: the reports this profile sent and their last known status (newest first).\n"
                    "; The references are the only key to each report's status on the board: keep this file to yourself.\n"
                    "v = 1\n";
    if ( l.waitUntil > 0 )
        s += "wait = " + std::to_string(l.waitUntil) + "\n";
    size_t n = 0;
    for (const Entry &e : l.entries)
    {
        if ( n++ >= kMax )
            break;
        const bool pub = e.state == ST_PUBLIC;
        s += "report = " + e.ref + "|" + std::to_string(std::max<int64_t>(0, e.sent)) + "|" + std::to_string(e.type) + "|" +
             std::to_string(e.state) + "|" + std::to_string(pub ? e.ticket : 0) + "|" +
             (pub && !e.ticketStatus.empty() ? e.ticketStatus : "-") + "|" + (pub && !e.fixedIn.empty() ? e.fixedIn : "-") +
             "|" + std::to_string(std::max<int64_t>(0, e.checked)) + "|" + (e.wasPublic ? "1" : "0") + "|" +
             OneLine(e.words) + "\n";
    }
    return s;
}

std::string FirstWords(const std::string &text)
{
    const std::string one = OneLine(text);
    // runs of spaces: one
    std::string s;
    for (char c : one)
        if ( !(c == ' ' && !s.empty() && s.back() == ' ') )
            s += c;
    if ( ReportLogic::Utf16Length(s) <= kWordsMax )
        return s;
    std::string cut;
    ReportLogic::Append(&cut, s, kWordsMax);
    const size_t sp = cut.rfind(' ');
    if ( sp != std::string::npos && sp >= cut.size() / 2 )
        cut.erase(sp);
    while ( !cut.empty() && (cut.back() == ' ' || cut.back() == ',' || cut.back() == '.') )
        cut.pop_back();
    return cut + "...";
}

void Add(List *l, const Entry &e)
{
    std::vector<Entry> out;
    out.push_back(e);
    for (const Entry &x : l->entries)
        if ( x.ref != e.ref && out.size() < kMax )
            out.push_back(x);
    l->entries.swap(out);
}

List Load(const Io &io, bool *damaged)
{
    std::string text;
    if ( damaged )
        *damaged = false;
    if ( !io.read || !io.read(&text) )
        return List();
    return Parse(text, damaged);
}

bool Save(const Io &io, const List &l)
{
    return io.write && io.write(Serialize(l));
}

bool Record(const Io &io, const Entry &e)
{
    List l = Load(io);
    Add(&l, e);
    return Save(io, l);
}

bool Forget(const Io &io)
{
    return io.remove && io.remove();
}

int ClearName(const Io &io)
{
    if ( io.remove && io.remove() )
        return CLEAR_REMOVED;
    if ( io.write && io.write(SerializeName(std::string())) )
        return CLEAR_EMPTIED;
    return CLEAR_FAILED;
}

int64_t WaitLeftS(WaitState *w, uint64_t nowMs)
{
    if ( !w->set )
        return 0;
    if ( nowMs >= w->untilMs )
    {
        w->set = false; // over: a wait read later is honoured again
        return 0;
    }
    return (int64_t)((w->untilMs - nowMs + 999) / 1000);
}

void NoteWait(WaitState *w, int64_t seconds, uint64_t nowMs, const std::string &profile)
{
    if ( seconds <= 0 )
        return;
    const uint64_t until = nowMs + (uint64_t)std::min<int64_t>(seconds, kMaxWaitS) * 1000u;
    if ( !w->set || w->profile != profile || until > w->untilMs )
    {
        w->set = true;
        w->untilMs = until;
        w->profile = profile;
    }
}

void Reconcile(WaitState *w, List *l, int64_t nowWall, uint64_t nowMs, const std::string &profile, bool *rewrite)
{
    if ( rewrite )
        *rewrite = false;
    if ( w->set && w->profile != profile )
        w->set = false; // another profile's wait
    const int64_t before = l->waitUntil;
    ClampWait(l, nowWall);
    if ( rewrite && l->waitUntil != before )
        *rewrite = true;
    WaitLeftS(w, nowMs); // clears an expired one
    if ( !w->set && l->waitUntil > nowWall )
        NoteWait(w, l->waitUntil - nowWall, nowMs, profile);
}

std::string ParseName(const std::string &text)
{
    if ( text.size() > kFileMax )
        return std::string(); // over the cap: no name from it
    std::string name;
    size_t at = 0;
    while ( at < text.size() && at < 4096 )
    {
        const size_t nl = text.find('\n', at);
        const std::string line = text.substr(at, nl == std::string::npos ? std::string::npos : nl - at);
        at = nl == std::string::npos ? text.size() : nl + 1;
        std::string k, v;
        if ( !line.empty() && line[0] != ';' && KeyValue(line, &k, &v) && k == "name" )
            name = ReportLogic::CleanCredit(v);
    }
    return name;
}

std::string SerializeName(const std::string &name)
{
    return "; Send Feedback: the last name to credit (empty = none). Shown on the board only if it is kept there.\n"
           "name = " + ReportLogic::CleanCredit(name) + "\n";
}

std::vector<std::string> Plan(const List &l, int64_t now, const std::vector<std::string> &askedNow)
{
    std::vector<std::string> out;
    if ( now < l.waitUntil )
        return out;
    for (const Entry &e : l.entries)
    {
        if ( std::find(askedNow.begin(), askedNow.end(), e.ref) != askedNow.end() )
            continue;
        if ( e.checked && now >= e.checked && now - e.checked < kRecheckS )
            continue;
        if ( e.state == ST_PUBLIC && (e.ticketStatus == "fixed" || e.ticketStatus == "not_planned") && e.checked &&
             now >= e.checked && now - e.checked < kFinalRecheckS )
            continue;
        out.push_back(e.ref);
    }
    return out;
}

std::string ReadBounded(const std::function<size_t(char *, size_t)> &read, bool *cut)
{
    std::string out;
    char buf[4096];
    bool more = false;
    for (;;)
    {
        const size_t room = kFileMax + 1 - out.size(); // one byte past the cap tells that there is more
        const size_t n = read(buf, std::min(room, sizeof(buf)));
        if ( n == 0 )
            break;
        out.append(buf, std::min(n, room));
        if ( out.size() > kFileMax )
        {
            more = true; // kFileMax + 1 bytes kept: the callers see that the file is over the cap
            break;
        }
    }
    if ( cut )
        *cut = more;
    return out;
}

void ClampWait(List *l, int64_t now)
{
    if ( l->waitUntil > now + kMaxWaitS )
        l->waitUntil = now + kMaxWaitS;
}

int64_t WaitFor(long header, long body, int64_t fallback)
{
    const long w = std::max(header, body);
    if ( w < 0 )
        return fallback;
    return std::min<int64_t>(w, kMaxWaitS);
}

Answer ParseStatus(int http, const std::string &body, const std::string &ref, long retryAfterHeader)
{
    Answer a;
    a.http = http;
    if ( http == -3 )
    {
        a.check = CK_CANCELLED;
        return a;
    }
    if ( http < 0 || (http >= 300 && http < 400) )
    {
        a.check = CK_FAILED; // no answer, timed out, or a redirect (never followed)
        a.wait = kNoAnswerWaitS;
        return a;
    }
    size_t b = 0;
    while ( b < body.size() && (body[b] == ' ' || body[b] == '\n' || body[b] == '\r' || body[b] == '\t') ) b++;
    const bool json = b < body.size() && body[b] == '{';
    if ( http == 400 && json && ReportLogic::JsonValue(body, "ok") == "false" )
    {
        a.check = CK_BAD_REF;
        return a;
    }
    if ( http == 429 || http >= 500 )
    {
        a.check = CK_WAIT;
        long ra = -1;
        if ( json )
        {
            const std::string r = ReportLogic::JsonValue(body, "retry_after");
            if ( Digits(r, 9) )
                ra = atol(r.c_str());
        }
        a.wait = WaitFor(retryAfterHeader, ra, http == 429 ? 600 : kMinWaitS);
        return a;
    }
    if ( http == 200 && json && ReportLogic::JsonValue(body, "ok") == "true" && ReportLogic::JsonValue(body, "ref") == ref )
    {
        const std::string st = ReportLogic::JsonValue(body, "status");
        if ( st == "not_public" )
        {
            a.check = CK_OK;
            return a;
        }
        if ( st == "public" )
        {
            const std::string t = ReportLogic::JsonValue(body, "ticket");
            const std::string ts = ReportLogic::JsonValue(body, "ticket_status");
            const std::string fi = ReportLogic::JsonValue(body, "fixed_in");
            if ( Digits(t, 7) && atoi(t.c_str()) >= 1 )
            {
                a.check = CK_OK;
                a.isPublic = true;
                a.ticket = atoi(t.c_str());
                a.ticketStatus = KnownTicketStatus(ts) ? ts : "new"; // a status this version does not know: on the board
                a.fixedIn = a.ticketStatus == "fixed" && fi != "null" && ReportLogic::ValidVersion(fi) ? fi : std::string();
                return a;
            }
        }
    }
    a.check = CK_FAILED; // not the board's answer for this report
    a.wait = kNoAnswerWaitS;
    return a;
}

bool Apply(List *l, const std::string &ref, const Answer &a, int64_t now)
{
    if ( a.check == CK_WAIT || a.check == CK_FAILED )
    {
        const int64_t until = now + a.wait;
        if ( until > l->waitUntil )
        {
            l->waitUntil = until;
            return true;
        }
        return false;
    }
    if ( a.check != CK_OK )
        return false;
    for (Entry &e : l->entries)
        if ( e.ref == ref )
        {
            e.checked = now;
            if ( a.isPublic )
            {
                e.state = ST_PUBLIC;
                e.ticket = a.ticket;
                e.ticketStatus = a.ticketStatus;
                e.fixedIn = a.fixedIn;
                e.wasPublic = true;
            }
            else
            {
                e.state = ST_NOT_PUBLIC;
                e.ticket = 0;
                e.ticketStatus.clear();
                e.fixedIn.clear();
            }
            return true;
        }
    return false;
}

int Describe(const Entry &e, int64_t now)
{
    if ( e.state == ST_PUBLIC )
        return e.ticketStatus == "fixed" && !e.fixedIn.empty() ? SH_FIXED : SH_ON_BOARD;
    if ( e.state == ST_NOT_PUBLIC && (e.wasPublic || (e.sent > 0 && now - e.sent > kForgottenS)) )
        return SH_NOT_ON_BOARD; // taken off the board, or never put on it (the board keeps an unread report 30 days)
    return SH_RECEIVED;
}

std::string TicketUrl(const std::string &site, int ticket)
{
    if ( site.empty() || ticket < 1 || ticket > 9999999 )
        return std::string();
    return site + "/feedback/" + std::to_string(ticket) + "/";
}

std::string SiteOf(const std::string &reportUrl)
{
    static const char kPath[] = "/api/board/report";
    const size_t n = strlen(kPath);
    if ( reportUrl.size() <= n || reportUrl.compare(reportUrl.size() - n, n, kPath) != 0 )
        return std::string();
    return reportUrl.substr(0, reportUrl.size() - n);
}

std::string StatusUrl(const std::string &reportUrl, const std::string &ref)
{
    if ( SiteOf(reportUrl).empty() || !ReportLogic::ValidRef(ref) )
        return std::string();
    return reportUrl + "/" + ref;
}

std::string Date(int64_t unixTime, long utcOffset)
{
    // civil date from days since 1970-01-01 (proleptic Gregorian)
    int64_t t = unixTime + utcOffset;
    int64_t z = (t >= 0 ? t : t - 86399) / 86400 + 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = (unsigned)(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t y = (int64_t)yoe + era * 400;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    const unsigned d = doy - (153 * mp + 2) / 5 + 1;
    const unsigned m = mp < 10 ? mp + 3 : mp - 9;
    if ( m <= 2 )
        y++;
    char b[32];
    snprintf(b, sizeof(b), "%04lld-%02u-%02u", (long long)y, m, d);
    return b;
}

} // namespace ReportList
