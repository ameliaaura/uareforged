// The in-game report box's pure parts (src/report_logic.h): payload, limits, the reference, text rules, answers.
// No SDL, no game data.
//   c++ -std=c++14 -Wall -Isrc tests/report_logic_test.cpp src/report_logic.cpp -o report_logic_test && ./report_logic_test
#include "report_logic.h"
#include "report_key.h"

#include <cstdio>
#include <cstring>
#include <set>
#include <string>

using namespace ReportLogic;

static int g_checks = 0, g_failed = 0;

static void Check(bool ok, const char *what)
{
    g_checks++;
    if ( !ok )
    {
        g_failed++;
        printf("FAIL: %s\n", what);
    }
}

// deterministic "random" bytes for the tests
static uint32_t g_seed = 1;
static bool FakeRandom(uint8_t out[16])
{
    for (int i = 0; i < 16; i++)
    {
        g_seed = g_seed * 1103515245u + 12345u;
        out[i] = (uint8_t)(g_seed >> 16);
    }
    return true;
}
static bool HighBytes(uint8_t out[16]) // every byte rejected by the sampler
{
    memset(out, 0xFF, 16);
    return true;
}
static bool NoRandom(uint8_t *) { return false; }

static Info BaseInfo()
{
    Info in;
    in.version = "0.8.6";
    in.platform = "mac";
    in.look = "reforged";
    in.quality = "high";
    in.resW = 1920;
    in.resH = 1080;
    in.uiScale = "auto";
    in.mission = 7;
    return in;
}

static std::string Repeat(const std::string &s, size_t n)
{
    std::string r;
    for (size_t i = 0; i < n; i++)
        r += s;
    return r;
}

static bool Has(const std::vector<Field> &f, const char *key)
{
    for (const Field &x : f)
        if ( x.key == key )
            return true;
    return false;
}

int main()
{
    // ---------------------------------------------------------------- reference
    {
        const std::string a = MakeRef(FakeRandom), b = MakeRef(FakeRandom);
        Check(a.size() == 16 && ValidRef(a), "reference: 16 characters a-z 0-9");
        Check(a != b, "reference: a new one each time");
        bool clear = true;
        for (char c : a + b)
            clear = clear && !strchr("ilo01", c);
        Check(clear, "reference: no i, l, o, 0 or 1 (read aloud / typed without mistakes)");
        Check(MakeRef(NoRandom).empty(), "reference: no random bytes, no reference");
        Check(MakeRef(HighBytes).empty(), "reference: all bytes rejected, no reference (never a biased one)");
        Check(MakeRef(nullptr).empty(), "reference: no random source");
        // every character of the alphabet shows up, none other (uniform sampler)
        std::set<char> seen;
        for (int i = 0; i < 400; i++)
            for (char c : MakeRef(FakeRandom))
                seen.insert(c);
        Check(seen.size() == 31, "reference: all 31 characters used");
        Check(!ValidRef("abc") && !ValidRef("ABCDEFGHJKMNPQRS") && !ValidRef(std::string(33, 'a')) &&
                  ValidRef(std::string(32, 'a')) && !ValidRef("abcdefghjkmnpqr-"),
              "reference: the board's rule (16-32, a-z 0-9)");
        Check(ShowRef("k3j9x2m4q8w7e5r1") == "k3j9 x2m4 q8w7 e5r1", "reference shown in groups of four");
    }

    // ---------------------------------------------------------------- text
    {
        Check(Utf16Length("abc") == 3, "length: ascii");
        Check(Utf16Length("\xc3\xa4\xc3\xb6\xc3\xbc") == 3, "length: German umlauts count once");
        Check(Utf16Length("\xd0\x9f\xd1\x80\xd0\xb8") == 3, "length: Russian");
        Check(Utf16Length("\xe6\x97\xa5\xe6\x9c\xac") == 2, "length: Japanese");
        Check(Utf16Length("\xf0\x9f\x98\x80") == 2, "length: an emoji counts twice, as on the site (UTF-16)");
        Check(CodePoints("\xf0\x9f\x98\x80x") == 2, "code points");

        std::string s = "a\xc3\xa4\xe6\x97\xa5\xf0\x9f\x98\x80";
        PopCodePoint(&s);
        Check(s == "a\xc3\xa4\xe6\x97\xa5", "backspace: the emoji goes whole");
        PopCodePoint(&s);
        Check(s == "a\xc3\xa4", "backspace: the Japanese character goes whole");
        PopCodePoint(&s);
        Check(s == "a", "backspace: the umlaut goes whole");
        PopCodePoint(&s);
        PopCodePoint(&s);
        Check(s.empty(), "backspace on empty text: nothing happens");

        std::string t;
        Check(Append(&t, "line1\r\nline2\rline3\x01\x7f\tend", 100) == 0 && t == "line1\nline2\nline3\tend",
              "append: CRLF / CR to LF, controls dropped, tab kept");
        std::string u;
        Append(&u, "ok\xff\xfe\xc3", 100);
        Check(u == "ok", "append: invalid UTF-8 bytes dropped");
        std::string v = Repeat("x", 1998);
        Check(Append(&v, "\xf0\x9f\x98\x80", 2000) == 0 && Utf16Length(v) == 2000, "append: an emoji fits exactly at 1998");
        Check(Append(&v, "y", 2000) == 1 && Utf16Length(v) == 2000, "append: the limit holds (nothing past 2000)");
        std::string w = Repeat("x", 1999);
        Check(Append(&w, "\xf0\x9f\x98\x80", 2000) == 1 && Utf16Length(w) == 1999, "append: an emoji never half-fits");
        std::string p;
        Check(Append(&p, Repeat("\xd0\xaf", 2500), 2000) == 500 && Utf16Length(p) == 2000,
              "append: a long paste is cut at the limit and says how much did not fit");

        Check(Clean("  hi there \n\t") == "hi there", "clean: trims white space");
        Check(Clean("\xe2\x80\x8b" "a\xe2\x80\xae" "b\xe2\x81\xa6" "c") == "abc", "clean: zero-width and direction marks dropped");
        Check(Clean("\xe3\x80\x80" "x\xc2\xa0") == "x", "clean: ideographic and no-break spaces trimmed");
        Check(!TextOk("  a ") && !TextOk("ab") && TextOk("abc") && TextOk(Repeat("x", 2000)) && !TextOk(Repeat("x", 2001)),
              "text: 3 to 2000 characters after clean-up");
    }

    // ---------------------------------------------------------------- fields and body
    {
        const std::string ref = "k3j9x2m4q8w7e5r1";
        const Info in = BaseInfo();
        std::vector<Field> f = Fields(ref, TYPE_BUG, "  Rotors glow on the Hubi.  ", in, nullptr);
        const std::string body = Body(f);
        Check(body == "{\"v\":1,\"ref\":\"k3j9x2m4q8w7e5r1\",\"type\":\"bug\",\"text\":\"Rotors glow on the Hubi.\","
                      "\"app\":\"desktop\",\"version\":\"0.8.6\",\"platform\":\"mac\",\"look\":\"reforged\",\"quality\":\"high\","
                      "\"resolution\":\"1920x1080\",\"ui_scale\":\"auto\",\"mission\":7}",
              "body: exactly the listed fields, in order");
        // every key is one the board accepts (it refuses unknown ones)
        static const char *const kKnown[] = {"v", "ref", "type", "text", "contact", "app", "version", "platform", "look",
                                             "quality", "resolution", "ui_scale", "mission", "app_ref", "screenshot", nullptr};
        bool known = true;
        for (const Field &x : f)
            known = known && ValidEnum(x.key, kKnown);
        Check(known, "body: only keys the board knows");
        Check(!Has(f, "contact") && !Has(f, "app_ref") && !Has(f, "screenshot"), "body: nothing that was not given");
        Check(f[3].shown == "Rotors glow on the Hubi.", "what is sent: the cleaned text (as it will be stored)");

        Check(Fields(ref, TYPE_IDEA, "ab", in, nullptr).empty(), "too short: nothing to send");
        Check(Fields("short", TYPE_IDEA, "fine text", in, nullptr).empty(), "bad reference: nothing to send");
        Check(Fields(ref, 7, "fine text", in, nullptr).empty(), "bad type: nothing to send");
        Info badV = in;
        badV.version = "dev";
        Check(Fields(ref, TYPE_BUG, "fine text", badV, nullptr).empty(), "bad version: nothing to send");
        Info badP = in;
        badP.platform = "amiga";
        Check(Fields(ref, TYPE_BUG, "fine text", badP, nullptr).empty(), "bad platform: nothing to send");
        Check(Body(std::vector<Field>()).empty(), "empty list: no body");

        Info opt = in;
        opt.look = "neon";
        opt.quality = "insane";
        opt.resW = 5;
        opt.uiScale = "9x";
        opt.mission = 1000;
        std::vector<Field> g = Fields(ref, TYPE_CONFUSING, "where is the map?", opt, nullptr);
        Check(!g.empty() && !Has(g, "look") && !Has(g, "quality") && !Has(g, "resolution") && !Has(g, "ui_scale") &&
                  !Has(g, "mission") && !Has(g, "app_ref"),
              "optional values that break a rule are left out, the report still goes");
        Info title = in;
        title.mission = -1;
        std::vector<Field> h = Fields(ref, TYPE_IDEA, "more maps", title, nullptr);
        Check(!Has(h, "mission") && !Has(h, "app_ref"), "title screen: no mission; never a usage stats reference");
        Check(Body(h).find("\"type\":\"idea\"") != std::string::npos, "type key: idea");
        Check(Body(Fields(ref, TYPE_CONFUSING, "abc", in, nullptr)).find("\"type\":\"confusing\"") != std::string::npos,
              "type key: confusing");

        // escaping and non-ASCII
        std::vector<Field> e = Fields(ref, TYPE_BUG, "say \"hi\" \\ back\nslash \xc3\xa4\xd0\xaf\xe6\x97\xa5", in, nullptr);
        Check(Body(e).find("\"text\":\"say \\\"hi\\\" \\\\ back\\nslash \xc3\xa4\xd0\xaf\xe6\x97\xa5\"") != std::string::npos,
              "body: quotes, backslash and newline escaped; UTF-8 passed through");
        Check(JsonString(std::string("a\x01" "b", 3)) == "\"a\\u0001b\"", "json: control characters as \\u");

        // screenshot
        Shot s;
        s.type = "image/jpeg";
        s.data.assign(3000, 0xAB);
        s.data[0] = 0xFF;
        s.w = 1280;
        s.h = 720;
        std::vector<Field> k = Fields(ref, TYPE_BUG, "with a picture", in, &s);
        Check(Has(k, "screenshot") && k.back().shown == "1280 x 720 JPEG, 3 KB", "screenshot: listed with size and kind");
        Check(Body(k).find("\"screenshot\":{\"type\":\"image/jpeg\",\"data\":\"/6ur") != std::string::npos,
              "screenshot: {type, data} with base64");
        Shot big = s;
        big.data.assign(kShotMax + 1, 1);
        Check(!Has(Fields(ref, TYPE_BUG, "too big", in, &big), "screenshot"), "screenshot over 1 MiB is never sent");
        Shot gif = s;
        gif.type = "image/gif";
        Check(!Has(Fields(ref, TYPE_BUG, "gif", in, &gif), "screenshot"), "screenshot: only JPEG or PNG");
        Shot most = s;
        most.data.assign(kShotMax, 7);
        const std::string mb = Body(Fields(ref, TYPE_BUG, Repeat("\xf0\x9f\x98\x80", 1000), in, &most));
        Check(!mb.empty() && mb.size() <= kBodyMax, "largest picture + longest text still fit the 1.5 MiB body");
    }

    // ---------------------------------------------------------------- base64
    {
        const uint8_t a[] = {'M'}, b[] = {'M', 'a'}, c[] = {'M', 'a', 'n'};
        Check(Base64(a, 1) == "TQ==" && Base64(b, 2) == "TWE=" && Base64(c, 3) == "TWFu" && Base64(c, 0).empty(),
              "base64: padding");
    }

    // ---------------------------------------------------------------- rules
    {
        Check(ValidVersion("0.8.6") && ValidVersion("0.8.6.1") && ValidVersion("0.8.6-rc.2") && ValidVersion("10.12.123") &&
                  ValidVersion("0.8") && !ValidVersion("dev") && !ValidVersion("0.8.6-") &&
                  !ValidVersion("0.8.6 ") && !ValidVersion("100.1"),
              "version: the board's pattern");
        Check(std::string(UiScaleKey(0)) == "auto" && std::string(UiScaleKey(1)) == "1x" &&
                  std::string(UiScaleKey(2)) == "1.5x" && std::string(UiScaleKey(3)) == "2x" &&
                  std::string(UiScaleKey(4)) == "3x" && std::string(UiScaleKey(99)) == "auto",
              "interface size names");
        Check(UrlAllowed(kBoardUrl), "url: the board");
        Check(UrlAllowed("http://127.0.0.1:8788/api/board/report") && UrlAllowed("http://localhost:8788/api/board/report"),
              "url: a local test server");
        Check(UrlAllowed("https://no-such-host.invalid/api/board/report") && !UrlAllowed("https://x.invalid.example.com/") &&
                  !UrlAllowed("https://a.b.invalid/") && !UrlAllowed("http://x.invalid/") && !UrlAllowed("https://.invalid/"),
              "url: a never-resolving .invalid name (DNS failure test)");
        Check(!UrlAllowed("http://uareforged.pages.dev/api/board/report") && !UrlAllowed("https://evil.example/") &&
                  !UrlAllowed("http://127.0.0.1/x") && !UrlAllowed("http://127.0.0.1:99999999/") &&
                  !UrlAllowed("http://127.0.0.1:80@evil.example/") && !UrlAllowed("http://127.0.0.1:80/a?b"),
              "url: nothing else (no plain http to the site, no other host)");
    }

    // ---------------------------------------------------------------- answers
    {
        Check(Classify(201) == OUT_SENT && Classify(200) == OUT_SENT, "201 / 200 (already received): sent");
        Check(Classify(400) == OUT_REFUSED && Classify(415) == OUT_REFUSED && Classify(411) == OUT_REFUSED,
              "400 / 411 / 415: refused (not sent unchanged again)");
        Check(Classify(413) == OUT_TOO_LARGE, "413: too large");
        Check(Classify(429) == OUT_RATE_LIMITED, "429: rate limited");
        Check(Classify(503) == OUT_SITE_DOWN && Classify(500) == OUT_SITE_DOWN, "5xx: site down");
        Check(Classify(-2) == OUT_TIMEOUT, "-2: timed out");
        Check(Classify(-1) == OUT_NETWORK, "-1: could not reach the board");
        Check(Classify(302) == OUT_SITE_DOWN && Classify(404) == OUT_SITE_DOWN && Classify(520) == OUT_SITE_DOWN,
              "anything else (a platform error page): like 500, retry later with the same reference");
        Check(RetrySame(OUT_NETWORK) && RetrySame(OUT_TIMEOUT) && RetrySame(OUT_SITE_DOWN) && RetrySame(OUT_RATE_LIMITED) &&
                  RetrySame(OUT_CLOSED) && !RetrySame(OUT_REFUSED) && !RetrySame(OUT_TOO_LARGE),
              "retry the same body only where the board's advice allows it");

        // the board's replies (the current contract)
        // a 200 / 201 is "sent" only with the board's receipt for this report
        Check(ParseAnswer(200, "<html>ok</html>").out == OUT_SITE_DOWN, "200 HTML page: not sent");
        Check(ParseAnswer(200, "").out == OUT_SITE_DOWN && ParseAnswer(201, "  ").out == OUT_SITE_DOWN, "200 / 201 empty: not sent");
        Check(ParseAnswer(201, "{\"status\":\"received\"}").out == OUT_SITE_DOWN, "201 without ok:true: not sent");
        Check(ParseAnswer(201, "{\"ok\":false}").out == OUT_SITE_DOWN, "201 ok:false: not sent");
        Check(ParseAnswer(201, "{\"ok\":true,\"ref\":\"other\"}", "mine").out == OUT_SITE_DOWN, "201 for another reference: not sent");
        Check(ParseAnswer(201, "{\"ok\":true,\"ref\":\"mine\"}", "mine").out == OUT_SENT, "201 receipt for this reference: sent");
        Answer ok = ParseAnswer(201, "{\"ok\":true,\"ref\":\"abcd\",\"status\":\"received\",\"screenshot\":\"stored\",\"status_url\":\"/api/board/report/abcd\"}");
        Check(ok.out == OUT_SENT && ok.json && ok.screenshot == "stored" && !ok.ShotLost() && !ok.duplicate, "201 received, screenshot stored");
        Answer lost = ParseAnswer(201, "{\"ok\":true,\"status\":\"received\",\"screenshot\":\"refused\",\"screenshot_reason\":\"limit\"}");
        Check(lost.ShotLost(), "201 with the screenshot refused: sent, but the screenshot could not be included");
        Check(ParseAnswer(201, "{\"ok\":true,\"screenshot\":\"failed\"}").ShotLost(), "201 with the screenshot failed: the same");
        Check(!ParseAnswer(201, "{\"ok\":true,\"screenshot\":\"none\"}").ShotLost(), "201 none: nothing lost (none was sent)");
        Answer dup = ParseAnswer(200, "{\"ok\":true,\"duplicate\":true,\"screenshot\":\"stored\"}");
        Check(dup.out == OUT_SENT && dup.duplicate && dup.screenshot == "stored", "200 duplicate (a retry may add the screenshot)");
        Answer burst = ParseAnswer(429, "{\"ok\":false,\"error\":\"rate_limited\",\"limit\":\"burst\",\"retry_after\":600}");
        Check(burst.out == OUT_RATE_LIMITED && !burst.Daily() && WaitSeconds(burst) == 600, "429 burst: wait 600 s");
        Answer daily = ParseAnswer(429, "{\"ok\":false,\"error\":\"rate_limited\",\"limit\":\"reports_per_day\",\"retry_after\":43210}");
        Check(daily.Daily() && WaitSeconds(daily) == 43210, "429 daily: wait until 00:00 UTC (the board's seconds)");
        Check(WaitSeconds(ParseAnswer(429, "")) == kRateWaitS, "429 without a body: 10 minutes");
        Answer closed = ParseAnswer(503, "{\"ok\":false,\"error\":\"closed\",\"reason\":\"queue_full\",\"retry_after\":3600}");
        Check(closed.out == OUT_CLOSED && closed.reason == "queue_full" && WaitSeconds(closed) == 3600, "503 closed: reason, wait");
        Check(ParseAnswer(503, "{\"ok\":false,\"error\":\"closed\",\"reason\":\"daily_total\",\"retry_after\":5}").Daily(),
              "503 closed for the day's total counts as daily");
        Answer off = ParseAnswer(503, "{\"ok\":false,\"error\":\"offline\"}");
        Check(off.out == OUT_SITE_DOWN && WaitSeconds(off) == 300, "503 offline without retry_after: at least 5 minutes");
        Check(WaitSeconds(ParseAnswer(503, "{\"ok\":false,\"error\":\"offline\",\"retry_after\":3600}")) == 3600,
              "503 offline with retry_after 3600 (round 3): an hour");
        Check(WaitSeconds(ParseAnswer(503, "{\"ok\":false,\"error\":\"closed\",\"reason\":\"switch\",\"retry_after\":1}")) == 1,
              "503 closed: the exact seconds to 00:00 UTC, down to 1");
        Check(WaitSeconds(ParseAnswer(503, "{\"ok\":false,\"error\":\"closed\",\"reason\":\"switch\"}")) == 300,
              "503 closed without retry_after: at least 5 minutes");
        Check(WaitSeconds(ParseAnswer(-2, "")) == 30 && WaitSeconds(ParseAnswer(-1, "")) == 0,
              "no answer: 30 s; no connection: when the player asks");
        Answer big = ParseAnswer(413, "{\"ok\":false,\"error\":\"too_large\"}");
        Check(DropShotAndResend(big, true) && !DropShotAndResend(big, false), "413 too_large with a picture: resend without it");
        Answer bad = ParseAnswer(400, "{\"ok\":false,\"error\":\"invalid\",\"message\":\"screenshot: not a PNG or JPEG picture\"}");
        Check(DropShotAndResend(bad, true) && !DropShotAndResend(bad, false), "400 about the picture: resend without it (once)");
        Check(DropShotAndResend(ParseAnswer(400, "{\"ok\":false,\"error\":\"invalid\",\"message\":\"screenshot.data: not valid base64\"}"), true),
              "400 about screenshot.data: resend without it");
        Check(!DropShotAndResend(ParseAnswer(400, "{\"ok\":false,\"error\":\"invalid\",\"message\":\"text: at least 3 characters\"}"), true),
              "400 about another field: the picture is not dropped");
        Check(!DropShotAndResend(ParseAnswer(201, "{\"ok\":true}"), true) && !DropShotAndResend(ParseAnswer(429, ""), true) &&
                  !DropShotAndResend(ParseAnswer(503, "{\"error\":\"closed\"}"), true),
              "other answers never drop the picture");
        Answer err = ParseAnswer(500, "{\"ok\":false,\"error\":\"server_error\",\"retry_after\":300}");
        Check(err.out == OUT_SITE_DOWN && WaitSeconds(err) == 300, "500: retry later (300 s), same reference");
        Answer page = ParseAnswer(502, "<html><body>Bad gateway</body></html>");
        Check(page.out == OUT_SITE_DOWN && !page.json, "a non-JSON error page: retry later");
        Check(WaitSeconds(ParseAnswer(500, "oops")) == 30 && WaitSeconds(page) == 30, "a non-JSON reply: 30 s first");
        Check(ParseAnswer(413, "{\"ok\":false,\"error\":\"too_large\"}").out == OUT_TOO_LARGE, "413");
        Check(ParseAnswer(-1, "").out == OUT_NETWORK && ParseAnswer(-2, "").out == OUT_TIMEOUT, "network / timeout");
        Answer huge = ParseAnswer(429, "{\"retry_after\":99999999999}");
        Check(huge.retryAfter == -1 && WaitSeconds(huge) == kRateWaitS, "absurd retry_after ignored");
        Check(WaitSeconds(ParseAnswer(503, "{\"error\":\"closed\",\"retry_after\":200000}")) == 86400, "waits capped at a day");
        Check(JsonValue("{\"a\":{\"error\":\"inner\"},\"error\":\"outer\"}", "error") == "outer", "json: top level only");
        Check(JsonValue("{\"m\":\"say \\\"x\\\", y\",\"k\":true}", "k") == "true", "json: escaped quotes and commas in strings");
        Check(JsonValue("[1,2]", "a").empty() && JsonValue("nope", "a").empty() && JsonValue("{}", "a").empty(), "json: not an object / absent");
    }

    // ---------------------------------------------------------------- screenshot size
    {
        int w, h;
        ShotSize(2560, 1440, 0, &w, &h);
        Check(w == 1920 && h == 1080, "shot: 2560x1440 -> 1920x1080");
        ShotSize(1280, 720, 0, &w, &h);
        Check(w == 1280 && h == 720, "shot: small screens keep their size");
        ShotSize(2056, 1329, 0, &w, &h);
        Check(w == 1920 && h <= 1242 && h >= 1240 && h % 2 == 0, "shot: 2056x1329 -> 1920 wide, even height");
        int w2, h2;
        ShotSize(2560, 1440, 2, &w2, &h2);
        Check(w2 == 1080 && h2 == 606, "shot: each step about 3/4");
        ShotSize(1000, 9000, 0, &w, &h);
        Check(h <= kShotMaxSide && w > 0, "shot: a tall picture is held to 4096 px a side");
        ShotSize(1900, 8000, 0, &w, &h);
        Check((long)w * h <= kShotMaxPixels && h <= kShotMaxSide, "shot: and to 8,388,608 pixels");
        for (int sw2 : {640, 1280, 1920, 2056, 2560, 3440, 3840, 5120, 7680})
            for (int sh2 : {480, 720, 1080, 1329, 1440, 2160, 2880, 4320})
            {
                ShotSize(sw2, sh2, 0, &w, &h);
                if ( w > kShotMaxW || h > kShotMaxSide || (long)w * h > kShotMaxPixels )
                    Check(false, "shot: a screen size breaks the pixel limits");
            }
        ShotSize(0, 100, 0, &w, &h);
        Check(w == 0 && h == 0, "shot: no picture");
        const uint8_t px[4 * 2 * 3] = {0, 0, 0, 255, 255, 255, 0, 0, 0, 255, 255, 255,
                                       0, 0, 0, 255, 255, 255, 0, 0, 0, 255, 255, 255};
        std::vector<uint8_t> o;
        Downscale(px, 4, 2, 2, 1, &o);
        Check(o.size() == 6 && o[0] == 127 && o[3] == 127, "downscale: box filter averages");
    }

    // ---------------------------------------------------------------- the Send Feedback key per profile (report_key.h)
    {
        const int16_t F3 = 9, F12 = 18, F7 = 13, F6 = 12;
        // a 1998 / 0.8.5 profile (no slot 47) with F12 free: the default
        Check(ReportKey::Choose(false, 0, {F6, F7, 0}, F12) == F12, "key: no slot 47, F12 free -> F12");
        // the player bound F12 to another action (e.g. Cycle units): that wins, Send Feedback stays unbound
        Check(ReportKey::Choose(false, 0, {F12, F7}, F12) == 0, "key: F12 is the player's other binding -> unbound");
        // the profile names the slot: kept, an unbind stays an unbind
        Check(ReportKey::Choose(true, F7, {F12}, F12) == F7, "key: the profile's own key is kept");
        Check(ReportKey::Choose(true, 0, {}, F12) == 0, "key: the profile's own unbind (nop) is kept");
        // switching profiles: decided from the new profile alone (profile A had F7; legacy profile B: default)
        int16_t live = ReportKey::Choose(true, F7, {F6}, F12);
        live = ReportKey::Choose(false, 0, {F6, F3}, F12);
        Check(live == F12, "key: a legacy profile after one with F7 gets the default, not F7");
        live = ReportKey::Choose(false, 0, {F12}, F12);
        Check(live == 0, "key: ... and a legacy profile using F12 elsewhere leaves it unbound, not the earlier key");
    }

    printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
