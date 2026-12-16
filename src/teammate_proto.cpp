// The computer teammate's line protocol, game side (teammate_proto.h). No engine headers.
#include "teammate_proto.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace TeammateProto
{
// ---------------------------------------------------------------- JSON reader
const JVal *JVal::Get(const char *key) const
{
    if ( type != OBJ )
        return nullptr;
    for ( const auto &kv : o )
        if ( kv.first == key )
            return &kv.second;
    return nullptr;
}

namespace
{
struct Reader
{
    const std::string &s;
    size_t i = 0;
    std::string err;
    explicit Reader(const std::string &t) : s(t) {}

    void Ws()
    {
        while ( i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n') )
            i++;
    }
    bool Fail(const char *e)
    {
        if ( err.empty() )
            err = e;
        return false;
    }
    bool Lit(const char *w)
    {
        const size_t n = strlen(w);
        if ( s.compare(i, n, w) != 0 )
            return false;
        i += n;
        return true;
    }
    static void Utf8(unsigned cp, std::string *out)
    {
        if ( cp < 0x80 )
            *out += (char)cp;
        else if ( cp < 0x800 )
        {
            *out += (char)(0xC0 | (cp >> 6));
            *out += (char)(0x80 | (cp & 0x3F));
        }
        else
        {
            *out += (char)(0xE0 | (cp >> 12));
            *out += (char)(0x80 | ((cp >> 6) & 0x3F));
            *out += (char)(0x80 | (cp & 0x3F));
        }
    }
    bool Str(std::string *out)
    {
        if ( i >= s.size() || s[i] != '"' )
            return Fail("string expected");
        i++;
        while ( i < s.size() )
        {
            const char c = s[i++];
            if ( c == '"' )
                return true;
            if ( (unsigned char)c < 0x20 )
                return Fail("control character in a string");
            if ( c != '\\' )
            {
                *out += c;
                continue;
            }
            if ( i >= s.size() )
                break;
            const char e = s[i++];
            switch ( e )
            {
            case '"': *out += '"'; break;
            case '\\': *out += '\\'; break;
            case '/': *out += '/'; break;
            case 'b': *out += '\b'; break;
            case 'f': *out += '\f'; break;
            case 'n': *out += '\n'; break;
            case 'r': *out += '\r'; break;
            case 't': *out += '\t'; break;
            case 'u':
            {
                if ( i + 4 > s.size() )
                    return Fail("bad \\u escape");
                unsigned cp = 0;
                for ( int k = 0; k < 4; k++ )
                {
                    const char h = s[i++];
                    cp <<= 4;
                    if ( h >= '0' && h <= '9' ) cp |= h - '0';
                    else if ( h >= 'a' && h <= 'f' ) cp |= h - 'a' + 10;
                    else if ( h >= 'A' && h <= 'F' ) cp |= h - 'A' + 10;
                    else return Fail("bad \\u escape");
                }
                if ( cp >= 0xD800 && cp <= 0xDFFF )
                    cp = 0xFFFD; // surrogate halves: not shown as such
                Utf8(cp, out);
                break;
            }
            default:
                return Fail("bad escape");
            }
        }
        return Fail("unterminated string");
    }
    bool Value(JVal *v, int depth)
    {
        if ( depth > 6 )
            return Fail("too deep");
        Ws();
        if ( i >= s.size() )
            return Fail("value expected");
        const char c = s[i];
        if ( c == '{' )
        {
            v->type = JVal::OBJ;
            i++;
            Ws();
            if ( i < s.size() && s[i] == '}' )
                return i++, true;
            while ( true )
            {
                Ws();
                std::string k;
                if ( !Str(&k) )
                    return false;
                Ws();
                if ( i >= s.size() || s[i] != ':' )
                    return Fail("':' expected");
                i++;
                JVal m;
                if ( !Value(&m, depth + 1) )
                    return false;
                if ( v->o.size() >= 64 )
                    return Fail("too many members");
                v->o.emplace_back(k, m);
                Ws();
                if ( i < s.size() && s[i] == ',' )
                {
                    i++;
                    continue;
                }
                if ( i < s.size() && s[i] == '}' )
                    return i++, true;
                return Fail("',' or '}' expected");
            }
        }
        if ( c == '[' )
        {
            v->type = JVal::ARR;
            i++;
            Ws();
            if ( i < s.size() && s[i] == ']' )
                return i++, true;
            while ( true )
            {
                JVal m;
                if ( !Value(&m, depth + 1) )
                    return false;
                if ( v->a.size() >= 64 )
                    return Fail("too many items");
                v->a.push_back(m);
                Ws();
                if ( i < s.size() && s[i] == ',' )
                {
                    i++;
                    continue;
                }
                if ( i < s.size() && s[i] == ']' )
                    return i++, true;
                return Fail("',' or ']' expected");
            }
        }
        if ( c == '"' )
        {
            v->type = JVal::STR;
            return Str(&v->s);
        }
        if ( Lit("true") )
        {
            v->type = JVal::BOOL;
            v->b = true;
            return true;
        }
        if ( Lit("false") )
        {
            v->type = JVal::BOOL;
            return true;
        }
        if ( Lit("null") )
        {
            v->type = JVal::NUL;
            return true;
        }
        if ( c == '-' || (c >= '0' && c <= '9') )
        {
            size_t j = i;
            if ( s[j] == '-' )
                j++;
            size_t d0 = j;
            while ( j < s.size() && s[j] >= '0' && s[j] <= '9' )
                j++;
            if ( j == d0 || j - d0 > 12 )
                return Fail("bad number");
            if ( j < s.size() && (s[j] == '.' || s[j] == 'e' || s[j] == 'E') )
                return Fail("only whole numbers");
            v->type = JVal::INT;
            v->n = strtoll(s.substr(i, j - i).c_str(), nullptr, 10);
            i = j;
            return true;
        }
        return Fail("unexpected character");
    }
};

void Cut(std::string *s, size_t max)
{
    if ( s->size() <= max )
        return;
    size_t n = max;
    while ( n > 0 && ((unsigned char)(*s)[n] & 0xC0) == 0x80 ) // do not split a character
        n--;
    s->resize(n);
}

std::string Sec(int x, int y)
{
    char b[24];
    snprintf(b, sizeof(b), "\"%d-%d\"", x, y);
    return b;
}
std::string I(int v) { return std::to_string(v); }
std::string B(bool v) { return v ? "true" : "false"; }
}

bool ParseJson(const std::string &text, JVal *out, std::string *err)
{
    if ( text.size() > MAX_LINE )
    {
        if ( err )
            *err = "line too long";
        return false;
    }
    Reader r(text);
    JVal v;
    if ( !r.Value(&v, 0) )
    {
        if ( err )
            *err = r.err;
        return false;
    }
    r.Ws();
    if ( r.i != text.size() )
    {
        if ( err )
            *err = "text after the value";
        return false;
    }
    *out = v;
    return true;
}

std::string Quote(const std::string &s)
{
    std::string r = "\"";
    for ( char c : s )
    {
        const unsigned char u = (unsigned char)c;
        if ( c == '"' )
            r += "\\\"";
        else if ( c == '\\' )
            r += "\\\\";
        else if ( u < 0x20 || u == 0x7F )
        {
            char b[8];
            snprintf(b, sizeof(b), "\\u%04x", u);
            r += b;
        }
        else
            r += c;
    }
    return r + "\"";
}

// ---------------------------------------------------------------- snapshot
namespace
{
std::string EncodeSide(const Side &s, bool full)
{
    std::string r = "{\"owner\":" + I(s.owner) + ",\"faction\":" + Quote(s.faction);
    r += ",\"station\":" + (s.hasStation ? Sec(s.x, s.y) : std::string("null"));
    if ( full )
        r += ",\"energy\":" + I(s.energy) + ",\"reserve\":" + I(s.reserve) + ",\"sectors\":" + I(s.sectors);
    r += ",\"under_attack\":" + B(s.underAttack) + "}";
    return r;
}

std::string Encode(const Snapshot &s)
{
    std::string r = "{\"type\":\"snapshot\",\"v\":1,\"sid\":" + I(s.sid) + ",\"t\":" + I(s.t);
    r += ",\"me\":" + EncodeSide(s.me, true);
    r += ",\"player\":" + EncodeSide(s.player, false);
    r += ",\"commander\":" + Quote(s.commander);
    r += ",\"flags\":{\"station_attacked\":" + B(s.fStationAttacked) + ",\"power_low\":" + B(s.fPowerLow) +
         ",\"enemy_station_seen\":" + B(s.fEnemyStationSeen) + "}";
    if ( s.plan.set )
        r += ",\"plan\":{\"name\":" + Quote(s.plan.name) + ",\"since_ms\":" + I(s.plan.sinceMs) + ",\"target\":" +
             (s.plan.target ? "\"C" + I(s.plan.target) + "\"" : std::string("null")) + "}";
    else
        r += ",\"plan\":null";
    r += ",\"squads\":[";
    for ( size_t k = 0; k < s.squads.size(); k++ )
    {
        const Squad &q = s.squads[k];
        r += (k ? ",{" : "{");
        r += "\"id\":\"S" + I(q.id) + "\",\"type\":" + Quote(q.type) + ",\"n\":" + I(q.n) + ",\"at\":" + Sec(q.x, q.y) +
             ",\"health\":" + I(q.health) + ",\"task\":" + Quote(q.task) + ",\"target\":" +
             (q.hasTarget ? Sec(q.tx, q.ty) : std::string("null"));
        if ( q.byPlayer )
            r += ",\"by_player\":true";
        r += "}";
    }
    r += "],\"seen\":[";
    for ( size_t k = 0; k < s.seen.size(); k++ )
    {
        const Seen &q = s.seen[k];
        r += (k ? ",{" : "{");
        r += "\"id\":\"E" + I(q.id) + "\",\"faction\":" + Quote(q.faction) + ",\"kind\":" + Quote(q.kind) +
             ",\"sector\":" + Sec(q.x, q.y) + "}";
    }
    r += "],\"facts\":[";
    for ( size_t k = 0; k < s.facts.size(); k++ )
        r += std::string(k ? "," : "") + "{\"id\":\"F" + I(s.facts[k].id) + "\",\"text\":" + Quote(s.facts[k].text) + "}";
    r += "],\"cands\":[";
    for ( size_t k = 0; k < s.cands.size(); k++ )
    {
        const Cand &c = s.cands[k];
        r += (k ? ",{" : "{");
        r += "\"id\":\"C" + I(c.id) + "\",\"act\":" + Quote(c.act) + ",\"sector\":" + Sec(c.x, c.y) +
             ",\"label\":" + Quote(c.label) + ",\"facts\":[";
        for ( size_t f = 0; f < c.facts.size(); f++ )
            r += std::string(f ? "," : "") + "\"F" + I(c.facts[f]) + "\"";
        r += "]";
        if ( c.dist >= 0 )
            r += ",\"dist\":" + I(c.dist);
        if ( c.foes >= 0 )
            r += ",\"foes\":" + I(c.foes);
        if ( c.cost >= 0 )
            r += ",\"cost\":" + I(c.cost);
        if ( !c.kind.empty() )
            r += ",\"kind\":" + Quote(c.kind);
        r += "}";
    }
    r += "],\"units\":[";
    for ( size_t k = 0; k < s.units.size(); k++ )
        r += std::string(k ? "," : "") + "{\"id\":\"V" + I(s.units[k].id) + "\",\"name\":" + Quote(s.units[k].name) +
             ",\"cost\":" + I(s.units[k].cost) + "}";
    r += "],\"results\":[";
    for ( size_t k = 0; k < s.results.size(); k++ )
    {
        const ResultLine &q = s.results[k];
        r += std::string(k ? "," : "") + "{\"n\":" + I(q.n) + ",\"sid\":" + I(q.sid) + ",\"i\":" + I(q.i) +
             ",\"cmd\":" + Quote(q.cmd) + ",\"ok\":" + B(q.ok);
        if ( !q.ok )
            r += ",\"why\":" + Quote(q.why);
        r += "}";
    }
    r += "],\"cooldowns\":{\"build_ms\":" + I(s.buildMs) + ",\"beam_ms\":" + I(s.beamMs) + "}}";
    return r;
}

bool Cited(const Snapshot &s, int factId)
{
    for ( const Cand &c : s.cands )
        for ( int f : c.facts )
            if ( f == factId )
                return true;
    return false;
}
}

std::string EncodeSnapshot(Snapshot s, size_t maxBytes, int *dropped, Snapshot *sent)
{
    int drop = 0;
    if ( s.squads.size() > 12 ) drop += (int)(s.squads.size() - 12), s.squads.resize(12);
    if ( s.seen.size() > 12 ) drop += (int)(s.seen.size() - 12), s.seen.resize(12);
    if ( s.facts.size() > 24 ) drop += (int)(s.facts.size() - 24), s.facts.resize(24);
    if ( s.cands.size() > 10 ) drop += (int)(s.cands.size() - 10), s.cands.resize(10);
    if ( s.units.size() > 6 ) drop += (int)(s.units.size() - 6), s.units.resize(6);
    if ( s.results.size() > 5 ) s.results.erase(s.results.begin(), s.results.end() - 5);
    for ( Fact &f : s.facts )
        Cut(&f.text, 120);
    for ( Cand &c : s.cands )
        Cut(&c.label, 80);

    std::string r = Encode(s);
    while ( r.size() > maxBytes )
    {
        bool cut = false;
        if ( s.seen.size() > 6 )
            s.seen.pop_back(), cut = true;
        else if ( s.cands.size() > 2 )
            s.cands.pop_back(), cut = true;
        else
        {
            for ( size_t k = s.facts.size(); k-- > 0; )
                if ( !Cited(s, s.facts[k].id) && s.facts.size() > 2 )
                {
                    s.facts.erase(s.facts.begin() + k);
                    cut = true;
                    break;
                }
            if ( !cut && s.squads.size() > 6 )
                s.squads.pop_back(), cut = true;
            if ( !cut && !s.seen.empty() )
                s.seen.pop_back(), cut = true;
            if ( !cut && s.squads.size() > 1 )
                s.squads.pop_back(), cut = true;
            if ( !cut && s.cands.size() > 0 )
                s.cands.pop_back(), cut = true;
            if ( !cut && s.facts.size() > 0 )
                s.facts.pop_back(), cut = true;
        }
        if ( !cut )
            break;
        drop++;
        r = Encode(s);
    }
    if ( dropped )
        *dropped = drop;
    if ( sent )
        *sent = s;
    return r;
}

Table TableOf(const Snapshot &s)
{
    Table t;
    t.sid = s.sid;
    t.t = s.t;
    t.cands = s.cands;
    t.units = s.units;
    for ( const Squad &q : s.squads )
        if ( !q.byPlayer )
            t.squadIds.push_back(q.id);
    for ( const Fact &f : s.facts )
    {
        t.factIds.push_back(f.id);
        t.factsText += f.text;
        t.factsText += '\n';
    }
    return t;
}

std::string EncodeHello(const std::string &callsign, int owner, const std::string &faction, int playerOwner,
                        const std::string &playerFaction, const std::string &map, int decideMs)
{
    return "{\"type\":\"hello\",\"v\":1,\"callsign\":" + Quote(callsign) + ",\"side\":{\"owner\":" + I(owner) +
           ",\"faction\":" + Quote(faction) + "},\"player\":{\"owner\":" + I(playerOwner) + ",\"faction\":" +
           Quote(playerFaction) + "},\"map\":" + Quote(map) + ",\"decide_every_ms\":" + I(decideMs) + "}";
}

std::string EncodeChat(int cid, int t, const std::string &text)
{
    std::string x = text;
    Cut(&x, CHAT_MAX);
    return "{\"type\":\"chat\",\"cid\":" + I(cid) + ",\"t\":" + I(t) + ",\"text\":" + Quote(x) + "}";
}

// ---------------------------------------------------------------- answers
namespace
{
// ^[SCV][0-9]{1,3}$
bool Id(const JVal *v, char letter, int *out)
{
    if ( !v || !v->IsStr() || v->s.size() < 2 || v->s.size() > 4 || v->s[0] != letter )
        return false;
    int n = 0;
    for ( size_t k = 1; k < v->s.size(); k++ )
    {
        if ( v->s[k] < '0' || v->s[k] > '9' )
            return false;
        n = n * 10 + (v->s[k] - '0');
    }
    *out = n;
    return true;
}
bool IntIn(const JVal *v, int lo, int hi, int *out)
{
    if ( !v || !v->IsInt() || v->n < lo || v->n > hi )
        return false;
    *out = (int)v->n;
    return true;
}
bool ExactKeys(const JVal &v, std::initializer_list<const char *> keys)
{
    if ( v.o.size() != keys.size() )
        return false;
    for ( const char *k : keys )
        if ( !v.Get(k) )
            return false;
    return true;
}
}

bool ParseCommand(const JVal &v, Cmd *out, std::string *why)
{
    Cmd c;
    const JVal *name = v.Get("cmd");
    bool ok = false;
    if ( v.type == JVal::OBJ && name && name->IsStr() )
    {
        c.cmd = name->s;
        if ( c.cmd == "send_squad" )
            ok = ExactKeys(v, {"cmd", "squad", "target"}) && Id(v.Get("squad"), 'S', &c.squad) &&
                 Id(v.Get("target"), 'C', &c.target);
        else if ( c.cmd == "new_squad" )
            ok = ExactKeys(v, {"cmd", "unit", "count", "target"}) && Id(v.Get("unit"), 'V', &c.unit) &&
                 IntIn(v.Get("count"), 1, 8, &c.count) && Id(v.Get("target"), 'C', &c.target);
        else if ( c.cmd == "build" )
        {
            const JVal *k = v.Get("kind");
            ok = ExactKeys(v, {"cmd", "kind", "site"}) && k && k->IsStr() &&
                 (k->s == "power" || k->s == "flak" || k->s == "radar") && Id(v.Get("site"), 'C', &c.site);
            if ( ok )
                c.kind = k->s;
        }
        else if ( c.cmd == "beam_station" )
            ok = ExactKeys(v, {"cmd", "site"}) && Id(v.Get("site"), 'C', &c.site);
        else if ( c.cmd == "set_aggression" )
            ok = ExactKeys(v, {"cmd", "squad", "level"}) && Id(v.Get("squad"), 'S', &c.squad) &&
                 IntIn(v.Get("level"), 0, 4, &c.level);
    }
    if ( !ok )
    {
        if ( why )
            *why = "not_allowed";
        return false;
    }
    *out = c;
    return true;
}

bool KnownPlan(const std::string &p)
{
    return p == "attack" || p == "defend" || p == "expand" || p == "build_up" || p == "hold";
}

bool ParseDecision(const JVal &v, Decision *out, std::string *why)
{
    auto fail = [why](const char *w) { if ( why ) *why = w; return false; };
    if ( v.type != JVal::OBJ )
        return fail("not an object");
    const JVal *sid = v.Get("sid"), *t = v.Get("t"), *plan = v.Get("plan"), *cmds = v.Get("commands"),
               *bec = v.Get("because"), *rep = v.Get("reply_to");
    if ( !sid || !sid->IsInt() || sid->n < 0 || sid->n > 0x7fffffff )
        return fail("no sid");
    if ( !t || !t->IsInt() || t->n < 0 || t->n > 0x7fffffff )
        return fail("no t");
    if ( !plan || !plan->IsStr() || !KnownPlan(plan->s) )
        return fail("unknown plan");
    if ( !cmds || cmds->type != JVal::ARR || cmds->a.size() > QUEUE_MAX )
        return fail("commands missing or more than 3");
    static const char *const kKeys[] = {"type", "sid", "t", "plan", "commands", "because", "reply_to"};
    for ( size_t i = 0; i < v.o.size(); i++ )
    {
        bool known = false;
        for ( const char *k : kKeys )
            known = known || v.o[i].first == k;
        if ( !known )
            return fail("a key that is not in the decision's shape");
        for ( size_t j = 0; j < i; j++ )
            if ( v.o[j].first == v.o[i].first )
                return fail("a key given twice");
    }
    if ( !bec || bec->type != JVal::ARR || bec->a.empty() || bec->a.size() > 4 )
        return fail("because: 1 to 4 fact ids");
    Decision d;
    d.sid = (int)sid->n;
    d.t = (int)t->n;
    d.plan = plan->s;
    d.commands = cmds->a;
    for ( const JVal &b : bec->a )
    {
        int id = 0;
        if ( !Id(&b, 'F', &id) )
            return fail("because: not a fact id");
        for ( const std::string &x : d.because )
            if ( x == b.s )
                return fail("because: a fact id twice");
        d.because.push_back(b.s);
    }
    if ( rep && rep->IsInt() && rep->n >= 0 && rep->n < 0x7fffffff )
        d.replyTo = (int)rep->n;
    *out = d;
    return true;
}

bool IsStale(int nowT, int decidedT)
{
    return decidedT > nowT || nowT - decidedT > STALE_MS;
}

bool FitsPlan(const std::string &plan, const std::string &cmd, const std::string &act)
{
    if ( plan == "attack" )
        return ((cmd == "send_squad" || cmd == "new_squad") && act == "attack") || cmd == "set_aggression";
    if ( plan == "defend" )
        return ((cmd == "send_squad" || cmd == "new_squad") && act == "defend") || (cmd == "build" && act == "build") ||
               cmd == "set_aggression";
    if ( plan == "expand" )
        return ((cmd == "send_squad" || cmd == "new_squad") && act == "expand") || (cmd == "beam_station" && act == "beam");
    if ( plan == "build_up" )
        return (cmd == "build" && act == "build") || (cmd == "new_squad" && (act == "defend" || act == "expand")) ||
               cmd == "set_aggression";
    if ( plan == "hold" )
        return cmd == "set_aggression";
    return false;
}

bool DecodeUtf8(const std::string &s, std::vector<uint32_t> *cps)
{
    cps->clear();
    for ( size_t k = 0; k < s.size(); )
    {
        const unsigned char u = (unsigned char)s[k];
        uint32_t cp;
        int n;
        if ( u < 0x80 ) { cp = u; n = 0; }
        else if ( u >= 0xC2 && u <= 0xDF ) { cp = u & 0x1F; n = 1; }   // C0/C1 lead bytes are overlong
        else if ( u >= 0xE0 && u <= 0xEF ) { cp = u & 0x0F; n = 2; }
        else if ( u >= 0xF0 && u <= 0xF4 ) { cp = u & 0x07; n = 3; }
        else return false;
        if ( n && k + n >= s.size() )   // the sequence runs past the end
            return false;
        for ( int j = 1; j <= n; j++ )
        {
            const unsigned char c = (unsigned char)s[k + j];
            if ( (c & 0xC0) != 0x80 )
                return false;
            cp = (cp << 6) | (c & 0x3F);
        }
        if ( (n == 2 && cp < 0x800) || (n == 3 && cp < 0x10000) )   // overlong
            return false;
        if ( (cp >= 0xD800 && cp <= 0xDFFF) || cp > 0x10FFFF )      // surrogates, past the maximum
            return false;
        cps->push_back(cp);
        k += n + 1;
    }
    return true;
}

bool FontDraws(uint32_t cp)
{
    // digits only as ASCII 0-9 (the number check reads those): no superscripts, fractions or full-width digits
    if ( cp == 0xB2 || cp == 0xB3 || cp == 0xB9 || (cp >= 0xBC && cp <= 0xBE) )
        return false;
    return (cp >= 0x20 && cp <= 0x7E) || (cp >= 0xA0 && cp <= 0xFF && cp != 0xAD) ||  // ASCII, Latin-1 (no soft hyphen)
           (cp >= 0x400 && cp <= 0x45F) ||                                         // Cyrillic
           (cp >= 0x3000 && cp <= 0x303F && cp != 0x3000) ||                       // CJK punctuation (not the wide space)
           (cp >= 0x3041 && cp <= 0x30FF) ||                                       // kana
           (cp >= 0x4E00 && cp <= 0x9FFF) ||                                       // CJK ideographs
           (cp >= 0xFF01 && cp <= 0xFF5E && !(cp >= 0xFF10 && cp <= 0xFF19)) ||    // full-width forms (no full-width digits)
           cp == 0x2013 || cp == 0x2014 || cp == 0x2018 || cp == 0x2019 || cp == 0x201C || cp == 0x201D || cp == 0x2026;
}

namespace
{
bool Removable(uint32_t cp)
{
    return cp < 0x20 || (cp >= 0x7F && cp <= 0x9F) ||                  // C0, DEL, C1
           (cp >= 0x200B && cp <= 0x200F) || (cp >= 0x2028 && cp <= 0x202E) ||  // zero-width, LRM/RLM, separators, embeddings
           (cp >= 0x2060 && cp <= 0x2069) || cp == 0xFEFF || cp == 0xAD;
}

void PutUtf8(uint32_t cp, std::string *out)
{
    if ( cp < 0x80 )
        *out += (char)cp;
    else if ( cp < 0x800 )
    {
        *out += (char)(0xC0 | (cp >> 6));
        *out += (char)(0x80 | (cp & 0x3F));
    }
    else if ( cp < 0x10000 )
    {
        *out += (char)(0xE0 | (cp >> 12));
        *out += (char)(0x80 | ((cp >> 6) & 0x3F));
        *out += (char)(0x80 | (cp & 0x3F));
    }
}
}

std::string CleanSay(const std::string &text)
{
    std::vector<uint32_t> cps;
    if ( text.size() > 4 * SAY_MAX || !DecodeUtf8(text, &cps) )
        return "";
    std::string r;
    for ( uint32_t cp : cps )
    {
        if ( cp == '\n' || cp == '\r' || cp == '\t' )
            cp = ' ';                 // one line: breaks become spaces
        else if ( Removable(cp) )
            continue;
        if ( !FontDraws(cp) )
            return "";
        PutUtf8(cp, &r);
    }
    while ( !r.empty() && r.back() == ' ' )
        r.pop_back();
    while ( !r.empty() && r.front() == ' ' )
        r.erase(0, 1);
    if ( r.empty() || r.size() > SAY_MAX )
        return "";
    return r;
}

bool OnlyKnownNumbers(const std::string &line, const std::string &factsText)
{
    if ( factsText.empty() )
    {
        for ( char c : line )
            if ( c >= '0' && c <= '9' )
                return false;   // no snapshot yet: no number can be checked
        return true;
    }
    auto numbers = [](const std::string &t) {
        std::vector<std::string> v;
        std::string cur;
        for ( size_t k = 0; k <= t.size(); k++ )
        {
            const char c = k < t.size() ? t[k] : ' ';
            if ( c >= '0' && c <= '9' )
                cur += c;
            else if ( !cur.empty() )
                v.push_back(cur), cur.clear();
        }
        return v;
    };
    const std::vector<std::string> known = numbers(factsText);
    for ( const std::string &n : numbers(line) )
    {
        bool ok = false;
        for ( const std::string &k : known )
            ok = ok || k == n;
        if ( !ok )
            return false;
    }
    return true;
}

bool OutQueue::Push(const std::string &line, int tag)
{
    if ( line.size() > maxBytes )
    {
        dropped++;
        if ( tag )
            droppedTags.push_back(tag);
        return false;
    }
    // room: drop the oldest lines that have not started to go out
    while ( !lines.empty() && (lines.size() >= maxLines || Bytes() + line.size() > maxBytes) )
    {
        const size_t victim = sentOfFront ? 1 : 0;
        if ( victim >= lines.size() )
        {
            dropped++;
            if ( tag )
                droppedTags.push_back(tag);
            return false;   // only the line being written is left and the new one does not fit beside it
        }
        if ( tags[victim] )
            droppedTags.push_back(tags[victim]);
        lines.erase(lines.begin() + victim);
        tags.erase(tags.begin() + victim);
        dropped++;
    }
    lines.push_back(line);
    tags.push_back(tag);
    return true;
}

size_t OutQueue::Bytes() const
{
    size_t b = 0;
    for ( const std::string &l : lines )
        b += l.size();
    return b - sentOfFront;
}

void OutQueue::Wrote(size_t n)
{
    sentOfFront += n;
    while ( !lines.empty() && sentOfFront >= lines.front().size() )
    {
        sentOfFront -= lines.front().size();
        if ( tags.front() )
            sentTags.push_back(tags.front());
        lines.erase(lines.begin());
        tags.erase(tags.begin());
    }
}

// ---------------------------------------------------------------- the game's checks of a decision
namespace
{
const Table *FindTable(const GameState &g, int sid)
{
    for ( const Table &t : g.tables )
        if ( t.sid == sid )
            return &t;
    return nullptr;
}
const Cand *CandById(const Table &t, int id)
{
    for ( const Cand &c : t.cands )
        if ( c.id == id )
            return &c;
    return nullptr;
}
// the same object in the newest table: same act and sector (and kind for build sites)
const Cand *SameNow(const Table &now, const Cand &c)
{
    for ( const Cand &x : now.cands )
        if ( x.act == c.act && x.x == c.x && x.y == c.y && x.kind == c.kind )
            return &x;
    return nullptr;
}
}

Verdict CheckDecision(const Decision &d, const GameState &g, std::vector<Checked> *out)
{
    out->clear();
    if ( IsStale(g.now, d.t) )
        return V_STALE;
    const Table *then = FindTable(g, d.sid);
    if ( !then || g.tables.empty() || then->t != d.t )
        return then ? V_STALE : V_UNKNOWN_SID;
    const Table &now = g.tables.back();
    // the cited facts exist in the snapshot the decision names
    for ( const std::string &b : d.because )
    {
        const int id = atoi(b.c_str() + 1);
        bool found = false;
        for ( int f : then->factIds )
            found = found || f == id;
        if ( !found )
            return V_BAD;
    }
    int spend = 0, room = g.queueRoom;
    bool built = false, beamed = false;
    std::vector<int> squadsUsed;
    for ( size_t k = 0; k < d.commands.size(); k++ )
    {
        Checked c;
        c.i = (int)k;
        std::string why;
        auto refuse = [&](const char *w) { c.ok = false; c.why = w; };
        if ( !ParseCommand(d.commands[k], &c.cmd, &why) )
        {
            refuse("not_allowed");
            out->push_back(c);
            continue;
        }
        const Cmd &m = c.cmd;
        c.ok = true;
        // the squad: ours now, not the player's, once per decision
        if ( m.cmd == "send_squad" || m.cmd == "set_aggression" )
        {
            const SquadRef *sq = nullptr;
            bool exposed = false;   // the decision's snapshot showed this squad
            for ( int id : then->squadIds )
                exposed = exposed || id == m.squad;
            for ( const SquadRef &r : g.squads )
                if ( r.id == m.squad && exposed )
                    sq = &r;
            bool twice = false;
            for ( int u : squadsUsed )
                twice = twice || u == m.squad;
            if ( !sq )
                refuse("unknown_id");
            else if ( sq->byPlayer || twice )
                refuse("not_allowed");
            else
                c.squadGid = sq->gid, squadsUsed.push_back(m.squad);
        }
        // the candidate (target or site): in the decision's snapshot, then the same object now
        const int cid = m.target ? m.target : m.site;
        if ( c.ok && cid )
        {
            const Cand *a = CandById(*then, cid);
            const Cand *b = a ? SameNow(now, *a) : nullptr;
            if ( !b )
                refuse("unknown_id");
            else
                c.cand = *b;
        }
        if ( c.ok && m.cmd == "new_squad" )
        {
            const Unit *u = nullptr;
            for ( const Unit &x : then->units )
                if ( x.id == m.unit )
                    u = &x;
            const Unit *un = nullptr;
            if ( u )
                for ( const Unit &x : now.units )
                    if ( x.name == u->name && x.vtype == u->vtype )
                        un = &x;
            if ( !un )
                refuse("unknown_id");
            else
                c.unit = *un, c.cost = un->cost * m.count;
        }
        if ( c.ok )
        {
            const std::string &act = c.cand.act;
            if ( (m.cmd == "send_squad" || m.cmd == "new_squad") && act != "attack" && act != "defend" && act != "expand" )
                refuse("not_allowed");
            else if ( m.cmd == "build" && (act != "build" || c.cand.kind != m.kind) )
                refuse("not_allowed");
            else if ( m.cmd == "beam_station" && act != "beam" )
                refuse("not_allowed");
            // our own station first, and the player's "hold": nothing leaves for an attack or an expansion
            else if ( (g.underAttack || g.playerHold) &&
                      (m.cmd == "send_squad" || m.cmd == "new_squad" || m.cmd == "beam_station") &&
                      !PlanGuard::AllowedUnderAttack(act) )
                refuse("blocked");
            else if ( !FitsPlan(g.underAttack ? std::string("defend") : d.plan, m.cmd, act) )
                refuse("not_allowed");
        }
        if ( c.ok && (m.cmd == "build" || m.cmd == "beam_station") )
            c.cost = c.cand.cost > 0 ? c.cand.cost : 0;
        if ( c.ok && c.cost > 0 && (long long)spend + c.cost > (long long)g.energy - g.reserve )
            refuse("energy");
        if ( c.ok && m.cmd == "build" && (g.now < g.buildReadyAt || built || g.buildPending > 0) )
            refuse("cooldown");
        if ( c.ok && m.cmd == "beam_station" && (g.now < g.beamReadyAt || beamed || g.beamPending > 0) )
            refuse("cooldown");
        if ( c.ok && room <= 0 )
            refuse("queue_full");
        if ( c.ok )
        {
            spend += c.cost;
            room--;
            built = built || m.cmd == "build";
            beamed = beamed || m.cmd == "beam_station";
        }
        out->push_back(c);
    }
    return V_OK;
}

std::vector<Seen> PickSeen(const std::vector<Thing> &all, uint8_t sightMask, uint8_t friendMask, size_t max)
{
    std::vector<const Thing *> v;
    for ( const Thing &t : all )
    {
        if ( t.owner <= 0 || t.owner > 7 || ((friendMask >> t.owner) & 1) )
            continue;                    // neutral or a friend: not an enemy
        if ( !(t.viewMask & sightMask) || t.hidden )
            continue;                    // nobody on this side sees it now
        v.push_back(&t);
    }
    for ( size_t a = 1; a < v.size(); a++ ) // stable: nearest first
        for ( size_t b = a; b > 0 && v[b]->dist < v[b - 1]->dist; b-- )
            std::swap(v[b], v[b - 1]);
    std::vector<Seen> r;
    for ( const Thing *t : v )
    {
        if ( r.size() >= max )
            break;
        Seen s;
        s.id = (int)r.size() + 1;
        s.faction = t->faction;
        s.kind = t->kind;
        s.x = t->x;
        s.y = t->y;
        s.gid = t->gid;
        r.push_back(s);
    }
    return r;
}

std::vector<std::string> WrapRows(const std::string &text, int maxWidth, size_t maxBytes,
                                  const std::function<int(const std::string &)> &width)
{
    std::vector<std::string> rows;
    std::string row;
    auto fits = [&](const std::string &r) { return r.size() <= maxBytes && width(r) <= maxWidth; };
    auto charLen = [](unsigned char c) { return c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1; };
    size_t k = 0;
    while ( k < text.size() )
    {
        // the next word with its leading space
        size_t e = k;
        while ( e < text.size() && text[e] == ' ' )
            e++;
        while ( e < text.size() && text[e] != ' ' )
            e++;
        const std::string word = text.substr(k, e - k);
        if ( fits(row + word) )
        {
            row += word;
            k = e;
            continue;
        }
        if ( !row.empty() && row != "  " )
        {
            rows.push_back(row);
            row = "  ";
            while ( k < text.size() && text[k] == ' ' )
                k++;
            continue;
        }
        // one word longer than a row: as many whole characters as fit
        size_t c = k;
        while ( c < e )
        {
            const size_t n = charLen((unsigned char)text[c]);
            if ( !fits(row + text.substr(c, n)) )
                break;
            row += text.substr(c, n);
            c += n;
        }
        if ( c == k )   // not even one character fits: give up on this text
            break;
        rows.push_back(row);
        row = "  ";
        k = c;
    }
    if ( !row.empty() && row != "  " )
        rows.push_back(row);
    return rows;
}

// ---------------------------------------------------------------- guards
std::string PlanGuard::Decide(const std::string &wanted, int now, bool underAttack, bool *changed, const char **why)
{
    *changed = false;
    *why = "";
    std::string next = wanted;
    // our own station first: whatever was asked, the plan is defend while it is under attack
    if ( underAttack && next != "defend" )
    {
        next = "defend";
        *why = "own station under attack";
    }
    if ( next == plan )
        return plan;
    // no flip within PLAN_HOLD_MS, unless the threat changed since the plan was set (or there is none yet)
    const bool threatChanged = underAttack != threatAtSet;
    if ( !plan.empty() && now >= since && now - since < PLAN_HOLD_MS && !threatChanged )
    {
        *why = "plan changed less than 8 s ago";
        return plan;
    }
    plan = next;
    since = now;
    threatAtSet = underAttack;
    *changed = true;
    return plan;
}
}
