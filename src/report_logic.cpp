#include "report_logic.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <cstring>

namespace ReportLogic
{

const char *const kBoardUrl = "https://uareforged.pages.dev/api/board/report";

const char *const kApps[] = {"desktop", "vr", nullptr};
const char *const kPlatforms[] = {"mac", "windows", "linux", "quest", nullptr};
const char *const kLooks[] = {"1998", "reforged", nullptr};
const char *const kQualities[] = {"original", "low", "medium", "high", "ultra", "custom", nullptr};
const char *const kUiScales[] = {"auto", "1x", "1.5x", "2x", "3x", "4x", nullptr};

const char *TypeKey(int t)
{
    switch ( t )
    {
    case TYPE_BUG: return "bug";
    case TYPE_CONFUSING: return "confusing";
    case TYPE_IDEA: return "idea";
    default: return "";
    }
}

// ------------------------------------------------------------------ UTF-8
namespace
{
// The next code point at s[i]: its value and length, or length 0 for an invalid sequence (overlong, surrogate,
// past U+10FFFF, cut short).
uint32_t Next(const std::string &s, size_t i, size_t *len)
{
    const unsigned char c = (unsigned char)s[i];
    *len = 0;
    if ( c < 0x80 ) { *len = 1; return c; }
    int n;
    uint32_t cp, min;
    if ( (c & 0xE0) == 0xC0 ) { n = 2; cp = c & 0x1F; min = 0x80; }
    else if ( (c & 0xF0) == 0xE0 ) { n = 3; cp = c & 0x0F; min = 0x800; }
    else if ( (c & 0xF8) == 0xF0 ) { n = 4; cp = c & 0x07; min = 0x10000; }
    else return 0;
    if ( i + n > s.size() )
        return 0;
    for (int k = 1; k < n; k++)
    {
        const unsigned char d = (unsigned char)s[i + k];
        if ( (d & 0xC0) != 0x80 )
            return 0;
        cp = (cp << 6) | (d & 0x3F);
    }
    if ( cp < min || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF) )
        return 0;
    *len = (size_t)n;
    return cp;
}

// characters the site drops: C0 controls except \t \n, DEL, zero-width / direction marks
bool Dropped(uint32_t cp)
{
    if ( cp == '\t' || cp == '\n' )
        return false;
    if ( cp < 0x20 || cp == 0x7F )
        return true;
    return (cp >= 0x200B && cp <= 0x200F) || (cp >= 0x202A && cp <= 0x202E) || (cp >= 0x2066 && cp <= 0x2069);
}

bool Space(uint32_t cp)
{
    return cp == ' ' || cp == '\t' || cp == '\n' || cp == 0xA0 || cp == 0x3000 || (cp >= 0x2000 && cp <= 0x200A) ||
           cp == 0x1680 || cp == 0x2028 || cp == 0x2029 || cp == 0x202F || cp == 0x205F || cp == 0xFEFF || cp == 0x0B ||
           cp == 0x0C || cp == 0x85;
}

size_t Units(uint32_t cp) { return cp >= 0x10000 ? 2 : 1; }
}

size_t Utf16Length(const std::string &s)
{
    size_t n = 0;
    for (size_t i = 0; i < s.size();)
    {
        size_t len;
        const uint32_t cp = Next(s, i, &len);
        if ( !len ) { i++; continue; }
        n += Units(cp);
        i += len;
    }
    return n;
}

size_t CodePoints(const std::string &s)
{
    size_t n = 0;
    for (size_t i = 0; i < s.size();)
    {
        size_t len;
        Next(s, i, &len);
        if ( !len ) { i++; continue; }
        n++;
        i += len;
    }
    return n;
}

void PopCodePoint(std::string *s)
{
    if ( s->empty() )
        return;
    size_t i = s->size() - 1;
    while ( i > 0 && ((unsigned char)(*s)[i] & 0xC0) == 0x80 && s->size() - i < 4 )
        i--;
    s->erase(i);
}

size_t Append(std::string *s, const std::string &add, size_t maxUnits)
{
    size_t have = Utf16Length(*s), left = 0;
    for (size_t i = 0; i < add.size();)
    {
        size_t len;
        uint32_t cp = Next(add, i, &len);
        if ( !len ) { i++; continue; }
        std::string piece = add.substr(i, len);
        i += len;
        if ( cp == '\r' )
        {
            if ( i < add.size() && add[i] == '\n' )
                continue;   // CRLF: the LF comes next
            cp = '\n';
            piece = "\n";
        }
        if ( Dropped(cp) )
            continue;
        if ( have + Units(cp) > maxUnits )
        {
            left++;
            continue;
        }
        *s += piece;
        have += Units(cp);
    }
    return left;
}

std::string Clean(const std::string &s)
{
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();)
    {
        size_t len;
        uint32_t cp = Next(s, i, &len);
        if ( !len ) { i++; continue; }
        std::string piece = s.substr(i, len);
        i += len;
        if ( cp == '\r' )
        {
            if ( i < s.size() && s[i] == '\n' )
                continue;
            piece = "\n";
            cp = '\n';
        }
        if ( Dropped(cp) )
            continue;
        out += piece;
    }
    // trim white space at both ends (code points)
    size_t b = 0;
    while ( b < out.size() )
    {
        size_t len;
        const uint32_t cp = Next(out, b, &len);
        if ( !len || !Space(cp) )
            break;
        b += len;
    }
    size_t e = out.size();
    while ( e > b )
    {
        size_t k = e - 1;
        while ( k > b && ((unsigned char)out[k] & 0xC0) == 0x80 )
            k--;
        size_t len;
        const uint32_t cp = Next(out, k, &len);
        if ( !len || !Space(cp) )
            break;
        e = k;
    }
    return out.substr(b, e - b);
}

namespace
{
size_t CreditCost(uint32_t cp)
{
    if ( cp < 0x80 || (cp >= 0x4E00 && cp <= 0x9FFF) ) return 1;
    if ( (cp >= 0x400 && cp <= 0x4FF) || (cp >= 0x3041 && cp <= 0x30FF) ) return 2;
    return cp >= 0x10000 ? 6 : 4;
}
}

size_t BoardUnits(const std::string &s)
{
    size_t n = 0;
    for (size_t i = 0; i < s.size();)
    {
        size_t len;
        const uint32_t cp = Next(s, i, &len);
        if ( !len ) { i++; continue; }
        n += CreditCost(cp);
        i += len;
    }
    return n;
}

size_t AppendCredit(std::string *s, const std::string &add)
{
    size_t have = BoardUnits(*s), left = 0;
    for (size_t i = 0; i < add.size();)
    {
        size_t len;
        uint32_t cp = Next(add, i, &len);
        if ( !len ) { i++; continue; }
        std::string piece = add.substr(i, len);
        i += len;
        if ( cp == '\n' || cp == '\r' || cp == '\t' )
        {
            cp = ' ';
            piece = " ";
        }
        if ( Dropped(cp) )
            continue;
        if ( have + CreditCost(cp) > kCreditMax )
        {
            left++;
            continue;
        }
        *s += piece;
        have += CreditCost(cp);
    }
    return left;
}

std::string CleanCredit(const std::string &s)
{
    std::string one;
    one.reserve(s.size());
    for (char c : s)
        one += (c == '\n' || c == '\r' || c == '\t') ? ' ' : c;
    const std::string c = Clean(one);
    // runs of white space: one space; stop at the first character that would take the count over kCreditMax (one pass)
    std::string out;
    bool space = false;
    size_t units = 0;
    for (size_t i = 0; i < c.size();)
    {
        size_t len;
        const uint32_t cp = Next(c, i, &len);
        if ( !len ) { i++; continue; }
        const bool sp = Space(cp);
        if ( !(sp && space) )
        {
            const size_t cost = sp ? 1 : CreditCost(cp);
            if ( units + cost > kCreditMax )
                break;
            units += cost;
            if ( sp )
                out += ' ';
            else
                out.append(c, i, len);
        }
        space = sp;
        i += len;
    }
    return Clean(out);
}

bool TextOk(const std::string &s)
{
    const std::string c = Clean(s);
    const size_t n = Utf16Length(c);
    return n >= kTextMin && n <= kTextMax;
}

// ------------------------------------------------------------------ reference
static const char kAlphabet[] = "abcdefghjkmnpqrstuvwxyz23456789"; // 31 characters: no i, l, o, 0, 1

std::string MakeRef(RandomFn rnd)
{
    std::string ref;
    if ( !rnd )
        return ref;
    // rejection sampling: bytes 0..247 (8 * 31 = 248) map evenly onto the alphabet
    for (int round = 0; round < 8 && ref.size() < 16; round++)
    {
        uint8_t b[16];
        if ( !rnd(b) )
            return std::string();
        for (int i = 0; i < 16 && ref.size() < 16; i++)
            if ( b[i] < 248 )
                ref += kAlphabet[b[i] % 31];
    }
    return ref.size() == 16 ? ref : std::string();
}

bool ValidRef(const std::string &ref)
{
    if ( ref.size() < 16 || ref.size() > 32 )
        return false;
    for (char c : ref)
        if ( !((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) )
            return false;
    return true;
}

std::string ShowRef(const std::string &ref)
{
    std::string s;
    for (size_t i = 0; i < ref.size(); i++)
    {
        if ( i && i % 4 == 0 )
            s += ' ';
        s += ref[i];
    }
    return s;
}

// ------------------------------------------------------------------ fields
bool ValidEnum(const std::string &v, const char *const *allowed)
{
    for (; *allowed; allowed++)
        if ( v == *allowed )
            return true;
    return false;
}

bool ValidVersion(const std::string &v)
{
    // \d{1,2}\.\d{1,2}(\.\d{1,3}){0,2}([-+][a-z0-9.]{1,16})?
    size_t i = 0;
    auto digits = [&](size_t lo, size_t hi) {
        size_t n = 0;
        while ( i < v.size() && v[i] >= '0' && v[i] <= '9' ) { i++; n++; }
        return n >= lo && n <= hi;
    };
    if ( !digits(1, 2) || i >= v.size() || v[i] != '.' ) return false;
    i++;
    if ( !digits(1, 2) ) return false;
    for (int k = 0; k < 2 && i < v.size() && v[i] == '.'; k++)
    {
        i++;
        if ( !digits(1, 3) ) return false;
    }
    if ( i == v.size() ) return true;
    if ( v[i] != '-' && v[i] != '+' ) return false;
    i++;
    const size_t start = i;
    while ( i < v.size() && ((v[i] >= 'a' && v[i] <= 'z') || (v[i] >= '0' && v[i] <= '9') || v[i] == '.') ) i++;
    return i == v.size() && i - start >= 1 && i - start <= 16;
}

const char *UiScaleKey(int s)
{
    switch ( s ) // DisplayLayout::UiSize
    {
    case 1: return "1x";
    case 2: return "1.5x";
    case 3: return "2x";
    case 4: return "3x";
    default: return "auto";
    }
}

std::string JsonString(const std::string &s)
{
    std::string o = "\"";
    for (unsigned char c : s)
    {
        if ( c == '"' ) o += "\\\"";
        else if ( c == '\\' ) o += "\\\\";
        else if ( c == '\n' ) o += "\\n";
        else if ( c == '\t' ) o += "\\t";
        else if ( c < 0x20 || c == 0x7F )
        {
            char b[8];
            snprintf(b, sizeof(b), "\\u%04x", c);
            o += b;
        }
        else
            o += (char)c;
    }
    return o + "\"";
}

std::string Base64(const uint8_t *d, size_t n)
{
    static const char t[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string o;
    o.reserve((n + 2) / 3 * 4);
    size_t i = 0;
    for (; i + 2 < n; i += 3)
    {
        const uint32_t v = (uint32_t)d[i] << 16 | (uint32_t)d[i + 1] << 8 | d[i + 2];
        o += t[v >> 18];
        o += t[(v >> 12) & 63];
        o += t[(v >> 6) & 63];
        o += t[v & 63];
    }
    if ( i < n )
    {
        uint32_t v = (uint32_t)d[i] << 16;
        if ( i + 1 < n ) v |= (uint32_t)d[i + 1] << 8;
        o += t[v >> 18];
        o += t[(v >> 12) & 63];
        o += i + 1 < n ? t[(v >> 6) & 63] : '=';
        o += '=';
    }
    return o;
}

std::vector<Field> Fields(const std::string &ref, int type, const std::string &text, const Info &in, const Shot *shot)
{
    return Fields(ref, type, text, std::string(), in, shot);
}

std::vector<Field> Fields(const std::string &ref, int type, const std::string &text, const std::string &credit,
                          const Info &in, const Shot *shot)
{
    std::vector<Field> f;
    const std::string clean = Clean(text);
    const char *tk = TypeKey(type);
    if ( !ValidRef(ref) || !tk[0] || !TextOk(clean) || !ValidEnum(in.app, kApps) || !ValidVersion(in.version) ||
         !ValidEnum(in.platform, kPlatforms) )
        return f;
    auto str = [&f](const char *k, const std::string &v) { f.push_back({k, JsonString(v), v}); };
    f.push_back({"v", "1", "1"});
    str("ref", ref);
    str("type", tk);
    str("text", clean);
    const std::string name = CleanCredit(credit);
    if ( !name.empty() )
        str("credit", name);
    str("app", in.app);
    str("version", in.version);
    str("platform", in.platform);
    if ( ValidEnum(in.look, kLooks) )
        str("look", in.look);
    if ( ValidEnum(in.quality, kQualities) )
        str("quality", in.quality);
    if ( in.resW >= 100 && in.resW <= 99999 && in.resH >= 100 && in.resH <= 99999 )
        str("resolution", std::to_string(in.resW) + "x" + std::to_string(in.resH));
    if ( ValidEnum(in.uiScale, kUiScales) )
        str("ui_scale", in.uiScale);
    if ( in.mission >= 0 && in.mission <= 999 )
        f.push_back({"mission", std::to_string(in.mission), std::to_string(in.mission)});
    if ( shot && !shot->type.empty() && !shot->data.empty() && shot->data.size() <= kShotMax &&
         (shot->type == "image/jpeg" || shot->type == "image/png") )
    {
        f.push_back({"screenshot", "{\"type\":" + JsonString(shot->type) + ",\"data\":\"" +
                                       Base64(shot->data.data(), shot->data.size()) + "\"}",
                     ShotShown(*shot)});
    }
    return f;
}

std::string ShotShown(const Shot &shot)
{
    char shown[64];
    snprintf(shown, sizeof(shown), "%d x %d %s, %u KB", shot.w, shot.h, shot.type == "image/png" ? "PNG" : "JPEG",
             (unsigned)((shot.data.size() + 1023) / 1024));
    return shown;
}

std::string Body(const std::vector<Field> &fields)
{
    if ( fields.empty() )
        return std::string();
    size_t n = 2;
    for (const Field &x : fields)
        n += x.key.size() + x.value.size() + 4;
    std::string b;
    b.reserve(n);
    b += '{';
    for (size_t i = 0; i < fields.size(); i++)
    {
        if ( i )
            b += ',';
        b += JsonString(fields[i].key);
        b += ':';
        b += fields[i].value;
    }
    b += '}';
    return b.size() <= kBodyMax ? b : std::string();
}

// ------------------------------------------------------------------ sending
bool UrlAllowed(const std::string &url)
{
    if ( url == kBoardUrl )
        return true;
    // test runs: a name under .invalid (RFC 2606: never resolves) for the "no such host" case
    {
        const std::string pre = "https://", tld = ".invalid/";
        const size_t at = url.find(tld);
        if ( url.compare(0, pre.size(), pre) == 0 && at != std::string::npos && at > pre.size() )
        {
            for (size_t i = pre.size(); i < at; i++)
                if ( !((url[i] >= 'a' && url[i] <= 'z') || (url[i] >= '0' && url[i] <= '9') || url[i] == '-') )
                    return false;
            for (size_t i = at + tld.size(); i < url.size(); i++)
                if ( !((url[i] >= 'a' && url[i] <= 'z') || (url[i] >= '0' && url[i] <= '9') || strchr("/._-", url[i])) )
                    return false;
            return true;
        }
    }
    for (const char *pre : {"http://127.0.0.1:", "http://localhost:"})
    {
        const size_t n = strlen(pre);
        if ( url.compare(0, n, pre) != 0 )
            continue;
        size_t i = n, digits = 0;
        while ( i < url.size() && url[i] >= '0' && url[i] <= '9' ) { i++; digits++; }
        if ( digits == 0 || digits > 5 || (i < url.size() && url[i] != '/') )
            return false;
        for (; i < url.size(); i++)
        {
            const char c = url[i];
            if ( !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || strchr("/._-", c)) )
                return false;
        }
        return true;
    }
    return false;
}

Outcome Classify(int status)
{
    if ( status == 200 || status == 201 ) return OUT_SENT;
    if ( status == 400 || status == 411 || status == 415 ) return OUT_REFUSED;
    if ( status == 413 ) return OUT_TOO_LARGE;
    if ( status == 429 ) return OUT_RATE_LIMITED;
    if ( status == -2 ) return OUT_TIMEOUT;
    if ( status < 0 ) return OUT_NETWORK;
    return OUT_SITE_DOWN; // 5xx and anything else (a proxy's page, a redirect): retry later with the same reference
}

bool RetrySame(Outcome o)
{
    return o == OUT_NETWORK || o == OUT_TIMEOUT || o == OUT_SITE_DOWN || o == OUT_RATE_LIMITED || o == OUT_CLOSED;
}

std::string JsonValue(const std::string &j, const std::string &key)
{
    size_t i = 0;
    while ( i < j.size() && (j[i] == ' ' || j[i] == '\n' || j[i] == '\r' || j[i] == '\t') ) i++;
    if ( i >= j.size() || j[i] != '{' )
        return std::string();
    int depth = 0;
    bool expectKey = true;
    std::string lastKey;
    for (; i < j.size(); i++)
    {
        const char c = j[i];
        if ( c == '"' )
        {
            std::string s;
            for (i++; i < j.size() && j[i] != '"'; i++)
            {
                if ( j[i] == '\\' && i + 1 < j.size() )
                {
                    const char e = j[++i];
                    s += e == 'n' ? '\n' : e == 't' ? '\t' : e; // \uXXXX is kept as text (values here are ASCII)
                }
                else
                    s += j[i];
            }
            if ( depth == 1 && expectKey )
            {
                lastKey = s;
                expectKey = false;
            }
            else if ( depth == 1 && lastKey == key )
                return s;
            continue;
        }
        if ( c == '{' || c == '[' ) { depth++; continue; }
        if ( c == '}' || c == ']' ) { depth--; continue; }
        if ( depth != 1 ) continue;
        if ( c == ',' ) { expectKey = true; lastKey.clear(); continue; }
        if ( c == ':' || c == ' ' || c == '\n' || c == '\r' || c == '\t' ) continue;
        // a bare token
        size_t e = i;
        while ( e < j.size() && j[e] != ',' && j[e] != '}' && j[e] != ' ' && j[e] != '\n' ) e++;
        if ( !expectKey && lastKey == key )
            return j.substr(i, e - i);
        i = e - 1;
    }
    return std::string();
}

Answer ParseAnswer(int status, const std::string &body, const std::string &expectedRef, long retryAfterHeader)
{
    Answer a;
    a.status = status;
    a.retryAfter = retryAfterHeader >= 0 ? retryAfterHeader : -1; // a non-JSON answer may still carry the header
    a.out = Classify(status);
    size_t b = 0;
    while ( b < body.size() && (body[b] == ' ' || body[b] == '\n' || body[b] == '\r' || body[b] == '\t') ) b++;
    a.json = b < body.size() && body[b] == '{';
    if ( !a.json )
    {
        if ( a.out == OUT_SENT )
            a.out = OUT_SITE_DOWN; // a 200 / 201 without a receipt (an HTML page, nothing): not sent
        return a; // not JSON (a platform error page): as Classify says (5xx / other: retry later)
    }
    a.error = JsonValue(body, "error");
    a.limit = JsonValue(body, "limit");
    a.reason = JsonValue(body, "reason");
    a.screenshot = JsonValue(body, "screenshot");
    a.message = JsonValue(body, "message");
    a.duplicate = JsonValue(body, "duplicate") == "true";
    const std::string ra = JsonValue(body, "retry_after");
    if ( !ra.empty() && ra.size() < 10 && ra.find_first_not_of("0123456789") == std::string::npos )
        a.retryAfter = std::max(a.retryAfter, atol(ra.c_str())); // the larger of the header and the body
    if ( status == 503 && a.error == "closed" )
        a.out = OUT_CLOSED;
    if ( a.out == OUT_SENT && (JsonValue(body, "ok") != "true" || (!expectedRef.empty() && JsonValue(body, "ref") != expectedRef)) )
        a.out = OUT_SITE_DOWN; // not the board's receipt for this report
    return a;
}

long WaitSeconds(const Answer &a)
{
    // the board's retry_after (seconds; to 00:00 UTC for daily limits and "closed"), capped at a day
    if ( a.retryAfter >= 0 && (a.out == OUT_RATE_LIMITED || a.out == OUT_CLOSED || a.out == OUT_SITE_DOWN) )
        return std::min(a.retryAfter, 86400L);
    if ( a.out == OUT_RATE_LIMITED ) return kRateWaitS;          // 429 without one: 10 minutes
    if ( a.out == OUT_CLOSED ) return 300;                       // without one: at least 5 minutes
    if ( a.out == OUT_SITE_DOWN ) return a.json ? 300 : 30;      // 500 / 503: 5 minutes; a non-JSON page: 30 s first
    if ( a.out == OUT_TIMEOUT ) return 30;                       // no answer: 30 s before the same body again
    return 0;                                                    // no connection / no such host: when the player asks
}

bool DropShotAndResend(const Answer &a, bool shotSent)
{
    // a screenshot over the limits or malformed fails the whole request (413 too_large / 400) and nothing is stored
    return shotSent && (a.out == OUT_TOO_LARGE || (a.status == 400 && a.message.compare(0, 10, "screenshot") == 0));
}

// ------------------------------------------------------------------ screenshot size
void ShotSize(int w, int h, int step, int *ow, int *oh)
{
    *ow = *oh = 0;
    if ( w <= 0 || h <= 0 )
        return;
    double s = 1.0;
    if ( w > kShotMaxW ) s = (double)kShotMaxW / w;
    if ( h * s > kShotMaxSide ) s = (double)kShotMaxSide / h;
    if ( (double)w * s * h * s > (double)kShotMaxPixels ) s = std::sqrt((double)kShotMaxPixels / ((double)w * h));
    for (int i = 0; i < step; i++) s *= 0.75;
    int dw = (int)(w * s), dh = (int)(h * s);
    dw &= ~1;
    dh &= ~1;
    *ow = dw < 2 ? 2 : dw;
    *oh = dh < 2 ? 2 : dh;
}

void Downscale(const uint8_t *src, int sw, int sh, int dw, int dh, std::vector<uint8_t> *out)
{
    out->assign((size_t)dw * dh * 3, 0);
    if ( sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0 )
        return;
    for (int y = 0; y < dh; y++)
    {
        const int y0 = (int)((long long)y * sh / dh), y1 = std::max(y0 + 1, (int)((long long)(y + 1) * sh / dh));
        for (int x = 0; x < dw; x++)
        {
            const int x0 = (int)((long long)x * sw / dw), x1 = std::max(x0 + 1, (int)((long long)(x + 1) * sw / dw));
            uint32_t r = 0, g = 0, b = 0, n = 0;
            for (int yy = y0; yy < y1 && yy < sh; yy++)
            {
                const uint8_t *p = src + ((size_t)yy * sw + x0) * 3;
                for (int xx = x0; xx < x1 && xx < sw; xx++, p += 3)
                {
                    r += p[0];
                    g += p[1];
                    b += p[2];
                    n++;
                }
            }
            uint8_t *d = out->data() + ((size_t)y * dw + x) * 3;
            if ( n )
            {
                d[0] = (uint8_t)(r / n);
                d[1] = (uint8_t)(g / n);
                d[2] = (uint8_t)(b / n);
            }
        }
    }
}

} // namespace ReportLogic
