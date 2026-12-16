#include "look_logic.h"
#include "profile_patch.h"

#include <stdio.h>
#include <stdlib.h>
#include <algorithm>
#include <cctype>
#include <cmath>

namespace LookLogic
{

namespace
{

std::string Trim(const std::string &s)
{
    size_t a = s.find_first_not_of(" \t\r\n");
    if ( a == std::string::npos )
        return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

std::string Lower(std::string s)
{
    for (char &c : s)
        c = (char)std::tolower((unsigned char)c);
    return s;
}

} // namespace

// ------------------------------------------------------------------ prefs

void ParsePrefs(const std::string &text, Prefs *out)
{
    *out = Prefs();
    size_t pos = 0;
    while ( pos < text.size() )
    {
        size_t nl = text.find('\n', pos);
        std::string line = text.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
        pos = nl == std::string::npos ? text.size() : nl + 1;
        size_t c = line.find(';');
        if ( c != std::string::npos )
            line.erase(c);
        size_t eq = line.find('=');
        if ( eq == std::string::npos )
            continue;
        const std::string k = Lower(Trim(line.substr(0, eq))), v = Trim(line.substr(eq + 1));
        if ( k == "hint" )
            out->hintOn = Lower(v) != "off";
        else if ( k == "hint_shown" )
        {
            int n = 0;
            if ( sscanf(v.c_str(), "%d", &n) == 1 && n >= 0 )
                out->hintShown = std::min(n, 1000);
        }
        else if ( k == "seen" )
        {
            size_t p = 0;
            while ( p <= v.size() )
            {
                size_t comma = v.find(',', p);
                const std::string item = MovieKey(Trim(v.substr(p, comma == std::string::npos ? std::string::npos : comma - p)));
                if ( !item.empty() )
                    MarkSeen(out, item);
                if ( comma == std::string::npos )
                    break;
                p = comma + 1;
            }
        }
    }
}

std::string SerializePrefs(const Prefs &p)
{
    std::string s = "; UA Reforged: look switch hint and watched videos (Esc menu > LOOK HINT).\n";
    s += std::string("hint = ") + (p.hintOn ? "on" : "off") + "\n";
    s += "hint_shown = " + std::to_string(p.hintShown) + "\n";
    if ( !p.seen.empty() )
    {
        s += "seen = ";
        for (size_t i = 0; i < p.seen.size(); i++)
            s += (i ? "," : "") + p.seen[i];
        s += "\n";
    }
    return s;
}

bool LoadPrefs(const std::string &path, Prefs *out)
{
    *out = Prefs();
    FILE *f = fopen(path.c_str(), "rb");
    if ( !f )
        return false;
    std::string text;
    char buf[1024];
    size_t n;
    while ( (n = fread(buf, 1, sizeof(buf), f)) > 0 && text.size() < 65536 )
        text.append(buf, n);
    fclose(f);
    ParsePrefs(text, out);
    return true;
}

bool SavePrefs(const std::string &path, const Prefs &p)
{
    // a uniquely named temp file, flushed, synced, renamed over (the old file stays on any failure)
    return ProfilePatch::WriteFileAtomic(path, SerializePrefs(p));
}

void LookKeyLatch::Key(int p, uint32_t t)
{
    press = p;
    at = t;
}

void LookKeyLatch::MissionEntered(uint32_t t, bool lookReload)
{
    if ( lookReload )
        return;
    from = t;
    fromSet = true;
    started = false;
}

int LookKeyLatch::Take(bool *stale)
{
    if ( stale )
        *stale = false;
    if ( !started )
        return 0;   // kept latched until the mission's start work has run
    const int p = press;
    press = 0;
    const bool old = p && fromSet && (int32_t)(at - from) < 0;   // before the entry (tick wrap safe)
    if ( stale )
        *stale = old;
    return old ? 0 : p;
}

bool ReloadMark::Take()
{
    const bool r = armed;
    armed = false;
    return r;
}

bool HintDue(const Prefs &p, bool switchAvailable, bool reforgedNow)
{
    return p.hintOn && p.hintShown < kHintMaxShows && switchAvailable && reforgedNow;
}

void NoteHintShown(Prefs *p)
{
    if ( p->hintShown < 1000 )
        p->hintShown++;
}

void HintStart(HintRun *r, uint32_t now)
{
    r->due = true;
    r->drawn = false;
    r->t0 = now;
}

HintStep HintOnDraw(HintRun *r, bool drawn, uint32_t now)
{
    if ( !r->due || !drawn || r->drawn )
        return HINT_KEEP;
    r->drawn = true;
    r->t0 = now;
    return HINT_COUNT;
}

HintStep HintOnFrame(HintRun *r, uint32_t now)
{
    if ( !r->due )
        return HINT_KEEP;
    if ( r->drawn && now - r->t0 >= kHintMs )
    {
        r->due = false;
        return HINT_HIDE;
    }
    if ( !r->drawn && now - r->t0 >= kHintWaitMs )
    {
        r->due = false;
        return HINT_GIVEUP;
    }
    return HINT_KEEP;
}

static size_t Utf8Back(const std::string &s, size_t n) // largest cut <= n that is not inside a character
{
    if ( n >= s.size() )
        return s.size();
    while ( n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80 )
        n--;
    return n;
}

static size_t Utf8Fwd(const std::string &s, size_t n) // smallest start >= n that is not inside a character
{
    while ( n < s.size() && ((unsigned char)s[n] & 0xC0) == 0x80 )
        n++;
    return n;
}

std::string ShortPath(const std::string &dir, const std::string &sep, const std::string &file, size_t max)
{
    const std::string whole = dir + sep + file;
    if ( whole.size() <= max )
        return whole;
    const std::string dots = "...";
    const size_t tail = sep.size() + file.size();
    if ( tail + dots.size() >= max || dir.empty() )
        return dots + sep + file;                   // only room for the file name
    const size_t room = max - tail - dots.size();   // bytes of the folder that fit
    const size_t head = Utf8Back(dir, (room + 1) / 2);
    const size_t keepEnd = room - head;
    const size_t from = Utf8Fwd(dir, dir.size() - std::min(keepEnd, dir.size()));
    return dir.substr(0, head) + dots + dir.substr(from) + sep + file;
}

bool WinTipDue(bool seenByProfile, const WinTipContext &c)
{
    if ( !c.won || !c.desktop || !c.packPresent || c.netGame || !c.keyFree || seenByProfile )
        return false;
    return !c.harness || c.forced;
}

bool WinTipRecord(const WinTipContext &c)
{
    return !c.forced && !c.harness;
}

const char *WinTipFileName()
{
    return "wintip.txt";
}

std::string WinTipFileText()
{
    return "; UA Reforged: the after-win tip (F10, the other look) was shown for this profile.\nwin_tip = shown\n";
}

bool WinTipFileSeen(const std::string &text)
{
    size_t pos = 0;
    while ( pos < text.size() )
    {
        size_t nl = text.find('\n', pos);
        std::string line = text.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
        pos = nl == std::string::npos ? text.size() : nl + 1;
        size_t c = line.find(';');
        if ( c != std::string::npos )
            line.erase(c);
        size_t eq = line.find('=');
        if ( eq != std::string::npos && Lower(Trim(line.substr(0, eq))) == "win_tip" && Lower(Trim(line.substr(eq + 1))) == "shown" )
            return true;
    }
    return false;
}

std::string MovieKey(const std::string &path)
{
    std::string s = path;
    size_t cut = s.find_last_of("/\\:");
    if ( cut != std::string::npos )
        s = s.substr(cut + 1);
    size_t dot = s.rfind('.');
    if ( dot != std::string::npos && dot > 0 )
        s.erase(dot);
    s = Lower(Trim(s));
    std::string clean;
    for (char c : s) // keys live in a comma list: keep them plain
        if ( std::isalnum((unsigned char)c) || c == '_' || c == '-' )
            clean += c;
    return clean;
}

bool Seen(const Prefs &p, const std::string &key)
{
    return !key.empty() && std::find(p.seen.begin(), p.seen.end(), key) != p.seen.end();
}

bool MarkSeen(Prefs *p, const std::string &key)
{
    if ( key.empty() || Seen(*p, key) || p->seen.size() >= 64 )
        return false;
    p->seen.push_back(key);
    return true;
}

// ------------------------------------------------------------------ labels (5x7 block font)

namespace
{

struct Glyph
{
    char c;
    const char *rows[7];
};

// '#' = ink. Upper case only (labels are upper-cased first).
const Glyph kFont[] = {
    {'A', {" ### ", "#   #", "#   #", "#####", "#   #", "#   #", "#   #"}},
    {'B', {"#### ", "#   #", "#   #", "#### ", "#   #", "#   #", "#### "}},
    {'C', {" ### ", "#   #", "#    ", "#    ", "#    ", "#   #", " ### "}},
    {'D', {"#### ", "#   #", "#   #", "#   #", "#   #", "#   #", "#### "}},
    {'E', {"#####", "#    ", "#    ", "#### ", "#    ", "#    ", "#####"}},
    {'F', {"#####", "#    ", "#    ", "#### ", "#    ", "#    ", "#    "}},
    {'G', {" ### ", "#   #", "#    ", "# ###", "#   #", "#   #", " ####"}},
    {'H', {"#   #", "#   #", "#   #", "#####", "#   #", "#   #", "#   #"}},
    {'I', {" ### ", "  #  ", "  #  ", "  #  ", "  #  ", "  #  ", " ### "}},
    {'J', {"  ###", "   # ", "   # ", "   # ", "   # ", "#  # ", " ##  "}},
    {'K', {"#   #", "#  # ", "# #  ", "##   ", "# #  ", "#  # ", "#   #"}},
    {'L', {"#    ", "#    ", "#    ", "#    ", "#    ", "#    ", "#####"}},
    {'M', {"#   #", "## ##", "# # #", "# # #", "#   #", "#   #", "#   #"}},
    {'N', {"#   #", "#   #", "##  #", "# # #", "#  ##", "#   #", "#   #"}},
    {'O', {" ### ", "#   #", "#   #", "#   #", "#   #", "#   #", " ### "}},
    {'P', {"#### ", "#   #", "#   #", "#### ", "#    ", "#    ", "#    "}},
    {'Q', {" ### ", "#   #", "#   #", "#   #", "# # #", "#  # ", " ## #"}},
    {'R', {"#### ", "#   #", "#   #", "#### ", "# #  ", "#  # ", "#   #"}},
    {'S', {" ####", "#    ", "#    ", " ### ", "    #", "    #", "#### "}},
    {'T', {"#####", "  #  ", "  #  ", "  #  ", "  #  ", "  #  ", "  #  "}},
    {'U', {"#   #", "#   #", "#   #", "#   #", "#   #", "#   #", " ### "}},
    {'V', {"#   #", "#   #", "#   #", "#   #", "#   #", " # # ", "  #  "}},
    {'W', {"#   #", "#   #", "#   #", "# # #", "# # #", "# # #", " # # "}},
    {'X', {"#   #", "#   #", " # # ", "  #  ", " # # ", "#   #", "#   #"}},
    {'Y', {"#   #", "#   #", " # # ", "  #  ", "  #  ", "  #  ", "  #  "}},
    {'Z', {"#####", "    #", "   # ", "  #  ", " #   ", "#    ", "#####"}},
    {'0', {" ### ", "#   #", "#  ##", "# # #", "##  #", "#   #", " ### "}},
    {'1', {"  #  ", " ##  ", "  #  ", "  #  ", "  #  ", "  #  ", " ### "}},
    {'2', {" ### ", "#   #", "    #", "   # ", "  #  ", " #   ", "#####"}},
    {'3', {"#####", "   # ", "  #  ", "   # ", "    #", "#   #", " ### "}},
    {'4', {"   # ", "  ## ", " # # ", "#  # ", "#####", "   # ", "   # "}},
    {'5', {"#####", "#    ", "#### ", "    #", "    #", "#   #", " ### "}},
    {'6', {"  ## ", " #   ", "#    ", "#### ", "#   #", "#   #", " ### "}},
    {'7', {"#####", "    #", "   # ", "  #  ", " #   ", " #   ", " #   "}},
    {'8', {" ### ", "#   #", "#   #", " ### ", "#   #", "#   #", " ### "}},
    {'9', {" ### ", "#   #", "#   #", " ####", "    #", "   # ", " ##  "}},
    {' ', {"     ", "     ", "     ", "     ", "     ", "     ", "     "}},
    {'.', {"     ", "     ", "     ", "     ", "     ", " ##  ", " ##  "}},
    {':', {"     ", " ##  ", " ##  ", "     ", " ##  ", " ##  ", "     "}},
    {'-', {"     ", "     ", "     ", "#####", "     ", "     ", "     "}},
    {'/', {"    #", "    #", "   # ", "  #  ", " #   ", "#    ", "#    "}},
    {'|', {"  #  ", "  #  ", "  #  ", "  #  ", "  #  ", "  #  ", "  #  "}},
    {'+', {"     ", "  #  ", "  #  ", "#####", "  #  ", "  #  ", "     "}},
    {'(', {"   # ", "  #  ", " #   ", " #   ", " #   ", "  #  ", "   # "}},
    {')', {" #   ", "  #  ", "   # ", "   # ", "   # ", "  #  ", " #   "}},
};

const Glyph *FindGlyph(char c)
{
    c = (char)std::toupper((unsigned char)c);
    for (const Glyph &g : kFont)
        if ( g.c == c )
            return &g;
    return nullptr;
}

int GlyphCount(const std::string &txt)
{
    int n = 0;
    for (char c : txt)
        if ( FindGlyph(c) )
            n++;
    return n;
}

void FillRect(uint8_t *img, int w, int h, int x0, int y0, int rw, int rh, uint8_t r, uint8_t g, uint8_t b, bool dim)
{
    const int x1 = std::min(w, x0 + rw), y1 = std::min(h, y0 + rh);
    for (int y = std::max(0, y0); y < y1; y++)
        for (int x = std::max(0, x0); x < x1; x++)
        {
            uint8_t *p = img + ((size_t)y * w + x) * 3;
            if ( dim ) // darken what is behind (the box): a quarter of the picture shows through
            {
                p[0] = (uint8_t)(p[0] / 4 + r);
                p[1] = (uint8_t)(p[1] / 4 + g);
                p[2] = (uint8_t)(p[2] / 4 + b);
            }
            else
            {
                p[0] = r;
                p[1] = g;
                p[2] = b;
            }
        }
}

} // namespace

int LabelScale(int h)
{
    return std::max(1, h / 540); // 2 at 1080p, 4 at 2160p: about 1.3 % of the frame's height
}

int LabelWidth(const std::string &txt, int scale)
{
    const int n = GlyphCount(txt);
    return n ? (n * 6 - 1 + 6) * scale : 0; // 5 px glyph + 1 px space, 3 px padding each side
}

int LabelHeight(int scale)
{
    return (7 + 6) * scale;
}

void DrawLabel(uint8_t *img, int w, int h, int x, int y, const std::string &txt, int scale)
{
    if ( !img || w <= 0 || h <= 0 || scale <= 0 || !GlyphCount(txt) )
        return;
    FillRect(img, w, h, x, y, LabelWidth(txt, scale), LabelHeight(scale), 8, 8, 8, true);
    int cx = x + 3 * scale;
    const int cy = y + 3 * scale;
    for (char c : txt)
    {
        const Glyph *g = FindGlyph(c);
        if ( !g )
            continue;
        for (int r = 0; r < 7; r++)
            for (int col = 0; col < 5; col++)
                if ( g->rows[r][col] == '#' )
                    FillRect(img, w, h, cx + col * scale, cy + r * scale, scale, scale, 236, 232, 220, false);
        cx += 6 * scale;
    }
}

int CompareGap(int h)
{
    return std::max(2, h / 270); // 4 px at 1080p
}

bool ComposeSideBySide(const uint8_t *left, const uint8_t *right, int w, int h,
                       const std::string &leftLabel, const std::string &rightLabel,
                       std::vector<uint8_t> *out, int *ow, int *oh)
{
    if ( !left || !right || !out || w <= 0 || h <= 0 || w > 16384 || h > 16384 )
        return false;
    const int gap = CompareGap(h);
    const int W = 2 * w + gap;
    out->assign((size_t)W * h * 3, 0);
    for (int y = 0; y < h; y++)
    {
        uint8_t *row = out->data() + (size_t)y * W * 3;
        std::copy(left + (size_t)y * w * 3, left + (size_t)(y + 1) * w * 3, row);
        for (int x = 0; x < gap; x++) // dark grey divider
        {
            uint8_t *p = row + (size_t)(w + x) * 3;
            p[0] = p[1] = p[2] = 24;
        }
        std::copy(right + (size_t)y * w * 3, right + (size_t)(y + 1) * w * 3, row + (size_t)(w + gap) * 3);
    }
    const int s = LabelScale(h);
    const int margin = 4 * s;
    const int ly = h - margin - LabelHeight(s);
    DrawLabel(out->data(), W, h, margin, ly, leftLabel, s);
    DrawLabel(out->data(), W, h, w + gap + margin, ly, rightLabel, s);
    *ow = W;
    *oh = h;
    return true;
}

// ------------------------------------------------------------------ Cinema

LevelMovies ParseLevelMovies(const std::string &text)
{
    LevelMovies m;
    size_t pos = 0;
    while ( pos < text.size() )
    {
        size_t nl = text.find('\n', pos);
        std::string line = text.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
        pos = nl == std::string::npos ? text.size() : nl + 1;
        size_t c = line.find(';');
        if ( c != std::string::npos )
            line.erase(c);
        size_t eq = line.find('=');
        if ( eq == std::string::npos )
            continue;
        const std::string k = Lower(Trim(line.substr(0, eq)));
        std::string v = Trim(line.substr(eq + 1));
        size_t sp = v.find_first_of(" \t"); // "mov:tut1.mpg  extra" -> the first word
        if ( sp != std::string::npos )
            v.erase(sp);
        if ( v.empty() )
            continue;
        if ( k == "movie" )
            m.movie = v;
        else if ( k == "win_movie" )
            m.win = v;
        else if ( k == "lose_movie" )
            m.lose = v;
    }
    return m;
}

std::vector<Entry> BuildCinema(const Sources &src, const Prefs &prefs)
{
    std::vector<Entry> list;
    auto add = [&](int kind, const std::string &file, int owner, int level, bool unlocked) {
        const std::string key = MovieKey(file);
        if ( key.empty() )
            return;
        for (const Entry &e : list)
            if ( e.key == key )
                return;
        Entry e;
        e.kind = kind;
        e.file = file;
        e.key = key;
        e.owner = owner;
        e.level = level;
        e.unlocked = unlocked;
        list.push_back(e);
    };

    add(KIND_INTRO, src.intro, 0, 0, true);
    add(KIND_INTRO2, src.intro2, 0, 0, true);

    std::vector<const Sources::Level *> briefings;
    for (const Sources::Level &l : src.levels)
        if ( !l.m.movie.empty() )
            briefings.push_back(&l);
    std::stable_sort(briefings.begin(), briefings.end(), [](const Sources::Level *a, const Sources::Level *b) {
        return MovieKey(a->m.movie) < MovieKey(b->m.movie);
    });
    for (const Sources::Level *l : briefings)
        add(KIND_BRIEFING, l->m.movie, 0, l->id, true);

    const int contactOrder[] = {2, 3, 4, 5, 6};
    for (int o : contactOrder)
        add(KIND_CONTACT, src.contact[o], o, 0, true);

    // endings: reached = watched, or the level that plays it won (the victory one)
    for (const Sources::Level &l : src.levels)
        if ( !l.m.win.empty() )
            add(KIND_WIN, l.m.win, 0, l.id, l.completed || Seen(prefs, MovieKey(l.m.win)));
    add(KIND_WIN, src.winExtro, 0, 0, Seen(prefs, MovieKey(src.winExtro)));
    for (const Sources::Level &l : src.levels)
        if ( !l.m.lose.empty() )
            add(KIND_LOSE, l.m.lose, 0, l.id, Seen(prefs, MovieKey(l.m.lose)));
    add(KIND_LOSE, src.loseExtro, 0, 0, Seen(prefs, MovieKey(src.loseExtro)));
    return list;
}

// ------------------------------------------------------------------ read-back

bool FlipRows(const uint8_t *src, int w, int h, size_t srcStride, std::vector<uint8_t> *dst)
{
    if ( !src || !dst || w <= 0 || h <= 0 || srcStride < (size_t)w * 3 )
        return false;
    const size_t row = (size_t)w * 3;
    dst->resize(row * h);
    for (int y = 0; y < h; y++)
        std::copy(src + (size_t)(h - 1 - y) * srcStride, src + (size_t)(h - 1 - y) * srcStride + row, dst->data() + (size_t)y * row);
    return true;
}

// ------------------------------------------------------------------ snapshot

namespace
{
std::vector<std::string> Lines(const std::string &text)
{
    std::vector<std::string> v;
    size_t pos = 0;
    while ( pos < text.size() )
    {
        size_t nl = text.find('\n', pos);
        std::string l = text.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
        if ( !l.empty() && l.back() == '\r' )
            l.pop_back();
        v.push_back(l);
        pos = nl == std::string::npos ? text.size() : nl + 1;
    }
    return v;
}
} // namespace

bool SnapshotTextValid(const std::string &saveText, int level)
{
    const std::vector<std::string> v = Lines(saveText);
    int last = (int)v.size() - 1;
    while ( last >= 0 && Trim(v[last]).empty() )
        last--;
    if ( last < 0 || Trim(v[last]) != "; look-snapshot-end " + std::to_string(level) )
        return false;
    // the level number block the loader reads (begin_levelnum / levelnum = N / end)
    bool inBlock = false, found = false;
    for (int i = 0; i < last; i++)
    {
        const std::string t = Lower(Trim(v[i]));
        if ( t == "begin_levelnum" )
            inBlock = true;
        else if ( inBlock && t == "end" )
            inBlock = false;
        else if ( inBlock && t.compare(0, 8, "levelnum") == 0 )
        {
            size_t eq = t.find('=');
            int n = -1;
            if ( eq == std::string::npos || sscanf(t.c_str() + eq + 1, "%d", &n) != 1 || n != level )
                return false;
            found = true;
        }
    }
    return found;
}

namespace
{
const char *kMisFmtW = "missile %d %s %d %d %d %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g "
                       "%d %d %d %d %d %.9g %d %.9g %.9g %d %s %d %d %.9g %.9g %.9g %.9g %.9g %.9g\n";
std::string Key(const std::string &k)
{
    return k.empty() ? std::string("-") : k;
}
} // namespace

std::string SerializeExt(const Ext &e)
{
    std::string s = "ua-look-ext 2\nlevel " + std::to_string(e.level) + "\n";
    char buf[2048];
    for (const ExtBuild &b : e.builds)
    {
        snprintf(buf, sizeof(buf), "build %d %d %d %d %d %d\n", b.x, b.y, b.time, b.endTime, b.owner, b.buildId);
        s += buf;
    }
    for (const ExtRobo &r : e.robos)
    {
        snprintf(buf, sizeof(buf), "robo %d %d\n", r.ident, r.reloadPS);
        s += buf;
    }
    for (const ExtUnit &u : e.units)
    {
        snprintf(buf, sizeof(buf), "unit %s %d %d %d %d %d %d %d\n", Key(u.key).c_str(), u.owner, u.type, u.weaponAge, u.mgunAge,
                 u.salve, u.gunFire, u.gunDownAge);
        s += buf;
    }
    for (const ExtMissile &m : e.missiles)
    {
        snprintf(buf, sizeof(buf), kMisFmtW, m.weapon, Key(m.launcher).c_str(), m.launcherOwner, m.launcherType, m.owner,
                 m.pos[0], m.pos[1], m.pos[2], m.dir[0], m.dir[1], m.dir[2], m.speed, m.rot[0], m.rot[1], m.rot[2], m.rot[3],
                 m.rot[4], m.rot[5], m.rot[6], m.rot[7], m.rot[8], m.energy, m.life, m.drive, m.delay, m.flags, m.startHeight,
                 m.type, m.drag, m.dragStatic, m.tgtType, Key(m.tgt).c_str(), m.tgtOwner, m.tgtBactType, m.tgtPos[0],
                 m.tgtPos[1], m.tgtPos[2], m.tgtDir[0], m.tgtDir[1], m.tgtDir[2]);
        s += buf;
    }
    s += "end " + std::to_string(e.level) + "\n";
    return s;
}

bool ParseExt(const std::string &text, Ext *out)
{
    *out = Ext();
    const std::vector<std::string> v = Lines(text);
    if ( v.empty() || Trim(v[0]) != "ua-look-ext 2" )
        return false;
    bool haveLevel = false;
    char k1[128], k2[128];
    for (size_t i = 1; i < v.size(); i++)
    {
        const std::string &l = v[i];
        if ( l.compare(0, 6, "level ") == 0 )
            haveLevel = sscanf(l.c_str() + 6, "%d", &out->level) == 1;
        else if ( l.compare(0, 6, "build ") == 0 )
        {
            ExtBuild b;
            if ( sscanf(l.c_str() + 6, "%d %d %d %d %d %d", &b.x, &b.y, &b.time, &b.endTime, &b.owner, &b.buildId) != 6 )
                return false;
            out->builds.push_back(b);
        }
        else if ( l.compare(0, 5, "robo ") == 0 )
        {
            ExtRobo r;
            if ( sscanf(l.c_str() + 5, "%d %d", &r.ident, &r.reloadPS) != 2 )
                return false;
            out->robos.push_back(r);
        }
        else if ( l.compare(0, 5, "unit ") == 0 )
        {
            ExtUnit u;
            if ( sscanf(l.c_str() + 5, "%127s %d %d %d %d %d %d %d", k1, &u.owner, &u.type, &u.weaponAge, &u.mgunAge, &u.salve,
                        &u.gunFire, &u.gunDownAge) != 8 )
                return false;
            u.key = k1;
            out->units.push_back(u);
        }
        else if ( l.compare(0, 8, "missile ") == 0 )
        {
            ExtMissile m;
            const int n = sscanf(l.c_str() + 8,
                                 "%d %127s %d %d %d %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f %d %d %d %d %d %f %d %f %f %d %127s %d %d "
                                 "%f %f %f %f %f %f",
                                 &m.weapon, k1, &m.launcherOwner, &m.launcherType, &m.owner, &m.pos[0], &m.pos[1], &m.pos[2],
                                 &m.dir[0], &m.dir[1], &m.dir[2], &m.speed, &m.rot[0], &m.rot[1], &m.rot[2], &m.rot[3], &m.rot[4],
                                 &m.rot[5], &m.rot[6], &m.rot[7], &m.rot[8], &m.energy, &m.life, &m.drive, &m.delay, &m.flags,
                                 &m.startHeight, &m.type, &m.drag, &m.dragStatic, &m.tgtType, k2, &m.tgtOwner, &m.tgtBactType,
                                 &m.tgtPos[0], &m.tgtPos[1], &m.tgtPos[2], &m.tgtDir[0], &m.tgtDir[1], &m.tgtDir[2]);
            if ( n != 40 )
                return false;
            m.launcher = k1;
            m.tgt = k2;
            out->missiles.push_back(m);
        }
        else if ( l.compare(0, 4, "end ") == 0 )
        {
            int lv = -1;
            return haveLevel && sscanf(l.c_str() + 4, "%d", &lv) == 1 && lv == out->level;
        }
        else if ( !Trim(l).empty() )
            return false;
    }
    return false; // no end line: incomplete
}

namespace
{
bool Near(const float *a, const float *b, float tol, int n = 3)
{
    for (int i = 0; i < n; i++)
        if ( std::fabs(a[i] - b[i]) > tol )
            return false;
    return true;
}
std::string P3(const float *p)
{
    char buf[96];
    snprintf(buf, sizeof(buf), "%.2f,%.2f,%.2f", p[0], p[1], p[2]);
    return buf;
}
bool SameTiming(const ExtUnit &a, const ExtUnit &b)
{
    // weapon age: exact, except that a shot in the very millisecond of the snapshot comes back 1 ms younger
    // (_weapon_time 0 means "never fired", so the restore uses 1): never earlier, at most 1 ms later
    const bool weaponSame = a.weaponAge == b.weaponAge ||
                            (a.weaponAge != kNeverFired && b.weaponAge != kNeverFired && a.weaponAge - b.weaponAge == 1);
    return weaponSame && a.mgunAge == b.mgunAge && a.salve == b.salve && a.gunFire == b.gunFire &&
           a.gunDownAge == b.gunDownAge;
}
// every field of a missile (positions / directions within tol; the rest exact)
bool SameMissile(const ExtMissile &a, const ExtMissile &b, float tol)
{
    return a.weapon == b.weapon && a.launcher == b.launcher && a.launcherOwner == b.launcherOwner &&
           a.launcherType == b.launcherType && a.owner == b.owner && Near(a.pos, b.pos, tol) && Near(a.dir, b.dir, 1e-4f) &&
           std::fabs(a.speed - b.speed) <= 1e-3f && Near(a.rot, b.rot, 1e-4f, 9) && a.energy == b.energy && a.life == b.life &&
           a.drive == b.drive && a.delay == b.delay && a.flags == b.flags && std::fabs(a.startHeight - b.startHeight) <= tol &&
           a.type == b.type && a.drag == b.drag && a.dragStatic == b.dragStatic && a.tgtType == b.tgtType && a.tgt == b.tgt &&
           a.tgtOwner == b.tgtOwner && a.tgtBactType == b.tgtBactType &&
           // a unit target's position is re-taken from that unit every frame (ypabact.cpp): compared through the unit
           (a.tgtType == 2 || Near(a.tgtPos, b.tgtPos, tol)) &&
           Near(a.tgtDir, b.tgtDir, 1e-4f);
}
} // namespace

std::string DescribeTiming(const ExtUnit &u)
{
    char buf[256];
    snprintf(buf, sizeof(buf), "%s weapon age %d ms, mgun age %d ms, salvo %d, gun fire left %d ms, gun down age %d ms",
             Key(u.key).c_str(), u.weaponAge, u.mgunAge, u.salve, u.gunFire, u.gunDownAge);
    return buf;
}

std::string DescribeMissile(const ExtMissile &m)
{
    char buf[700];
    snprintf(buf, sizeof(buf),
             "w%d launcher %s (owner %d type %d) owner %d pos %s dir %.4f,%.4f,%.4f speed %.3f energy %d life %d drive %d "
             "delay %d flags %d type %d drag %.2f/%.2f target type %d %s (owner %d type %d) at %s heading %.4f,%.4f,%.4f",
             m.weapon, Key(m.launcher).c_str(), m.launcherOwner, m.launcherType, m.owner, P3(m.pos).c_str(), m.dir[0], m.dir[1],
             m.dir[2], m.speed, m.energy, m.life, m.drive, m.delay, m.flags, m.type, m.drag, m.dragStatic, m.tgtType,
             Key(m.tgt).c_str(), m.tgtOwner, m.tgtBactType, P3(m.tgtPos).c_str(), m.tgtDir[0], m.tgtDir[1], m.tgtDir[2]);
    return buf;
}

std::string CompareStates(const WorldState &a, const WorldState &b, float tol)
{
    char buf[512];
    if ( a.units.size() != b.units.size() )
    {
        snprintf(buf, sizeof(buf), "units %zu -> %zu", a.units.size(), b.units.size());
        return buf;
    }
    for (const StateUnit &u : a.units)
    {
        const StateUnit *m = nullptr;
        for (const StateUnit &v : b.units)
            if ( v.key == u.key )
                m = &v;
        if ( !m )
            return "unit " + u.key + " missing";
        // a wreck (status 2, dead): the 1998 loader sets its energy to -10000; the game only ever asks a
        // wreck's energy "<= 0", so any two negative values are the same state
        const bool wreck = u.status == 2 && m->status == 2 && u.energy <= 0 && m->energy <= 0;
        if ( m->owner != u.owner || m->status != u.status || (!wreck && m->energy != u.energy) || !Near(u.pos, m->pos, tol) )
        {
            snprintf(buf, sizeof(buf), "unit %s: owner %d->%d status %d->%d energy %d->%d pos %s->%s", u.key.c_str(), u.owner,
                     m->owner, u.status, m->status, u.energy, m->energy, P3(u.pos).c_str(), P3(m->pos).c_str());
            return buf;
        }
        if ( !SameTiming(u.timing, m->timing) )
            return "unit timing: " + DescribeTiming(u.timing) + " -> " + DescribeTiming(m->timing);
    }
    if ( a.missiles.size() != b.missiles.size() )
    {
        snprintf(buf, sizeof(buf), "missiles %zu -> %zu", a.missiles.size(), b.missiles.size());
        return buf;
    }
    std::vector<bool> used(b.missiles.size(), false);
    for (const ExtMissile &m : a.missiles)
    {
        bool hit = false;
        for (size_t j = 0; j < b.missiles.size() && !hit; j++)
            if ( !used[j] && SameMissile(m, b.missiles[j], tol) )
                used[j] = hit = true;
        if ( !hit )
            return "missile changed or missing after: " + DescribeMissile(m);
    }
    if ( a.builds.size() != b.builds.size() )
    {
        snprintf(buf, sizeof(buf), "constructions %zu -> %zu", a.builds.size(), b.builds.size());
        return buf;
    }
    for (const ExtBuild &x : a.builds)
    {
        bool hit = false;
        for (const ExtBuild &y : b.builds)
            hit = hit || (x.x == y.x && x.y == y.y && x.time == y.time && x.endTime == y.endTime && x.owner == y.owner &&
                          x.buildId == y.buildId);
        if ( !hit )
            return "construction at " + std::to_string(x.x) + "," + std::to_string(x.y) + " changed";
    }
    if ( a.cellOwners != b.cellOwners )
        return "sector owners changed";
    return "";
}

std::string PicturesFromUserDirs(const std::string &text, const std::string &home)
{
    for (const std::string &raw : Lines(text))
    {
        const std::string l = Trim(raw);
        if ( l.compare(0, 16, "XDG_PICTURES_DIR") != 0 )
            continue;
        size_t q1 = l.find('"'), q2 = l.rfind('"');
        if ( q1 == std::string::npos || q2 <= q1 )
            continue;
        std::string v = l.substr(q1 + 1, q2 - q1 - 1);
        if ( v.compare(0, 5, "$HOME") == 0 )
            v = home + v.substr(5);
        if ( v.empty() || v[0] != '/' || v == home || v == home + "/" )
            return ""; // "$HOME/" means "not set" (xdg-user-dirs)
        return v;
    }
    return "";
}

std::string SerializeResume(const ResumeInfo &r)
{
    return "user = " + r.user + "\nlevel = " + std::to_string(r.level) + "\npractice = " + (r.practice ? "1" : "0") +
           "\nwonstate = " + (r.wonState ? "1" : "0") + "\nofferreplay = " + (r.offerReplay ? "1" : "0") + "\n";
}

bool ParseResume(const std::string &text, ResumeInfo *r)
{
    *r = ResumeInfo();
    for (size_t a = 0; a < text.size();)
    {
        const size_t e = text.find('\n', a);
        std::string l = text.substr(a, e == std::string::npos ? std::string::npos : e - a);
        a = e == std::string::npos ? text.size() : e + 1;
        if ( !l.empty() && l.back() == '\r' )
            l.pop_back();
        const size_t eq = l.find(" = ");
        if ( eq == std::string::npos )
            continue;
        const std::string k = l.substr(0, eq), v = l.substr(eq + 3);
        if ( k == "user" )
            r->user = v;
        else if ( k == "level" )
            r->level = atoi(v.c_str());
        else if ( k == "practice" )
            r->practice = v == "1";
        else if ( k == "wonstate" )
            r->wonState = v == "1";
        else if ( k == "offerreplay" )
            r->offerReplay = v == "1";
    }
    return !r->user.empty() && r->level > 0;
}

}
