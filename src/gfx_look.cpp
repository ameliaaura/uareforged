// Graphics LOOK and QUALITY: mapping, migration, benchmark pick. See gfx_look.h.

#include "gfx_look.h"

#include <ctype.h>
#include <stdlib.h>

namespace GfxLook
{

namespace
{
std::string Lower(const std::string &s)
{
    std::string r = s;
    for (char &c : r)
        c = (char)tolower((unsigned char)c);
    return r;
}
}

bool IsQuality(int q)
{
    return q >= P_LOW && q <= P_ULTRA;
}

int PresetFor(int look, int quality)
{
    if ( look == LOOK_1998 )
        return P_ORIGINAL;
    return IsQuality(quality) ? quality : kQualityDefault;
}

int UiFor(int look, int quality)
{
    if ( look == LOOK_1998 )
        return 0;
    return quality == P_ULTRA ? 3 : 2;
}

int UiStyleFor(int look)
{
    return look == LOOK_1998 ? 0 : 1;
}

int NextQuality(int q)
{
    if ( !IsQuality(q) || q == P_ULTRA )
        return P_LOW;
    return q + 1;
}

const char *LookKey(int look)
{
    return look == LOOK_1998 ? "1998" : (look == LOOK_REFORGED ? "reforged" : "ask");
}

int ParseLook(const std::string &v, bool *ask)
{
    const std::string s = Lower(v);
    if ( ask )
        *ask = s == "ask";
    if ( s == "1998" || s == "original" || s == "classic" )
        return LOOK_1998;
    if ( s == "reforged" )
        return LOOK_REFORGED;
    return LOOK_UNSET;
}

const char *QualityKey(int q)
{
    switch ( q )
    {
    case P_LOW: return "low";
    case P_MEDIUM: return "medium";
    case P_HIGH: return "high";
    case P_ULTRA: return "ultra";
    default: return "";
    }
}

int ParseQuality(const std::string &v)
{
    const std::string s = Lower(v);
    for (int q = P_LOW; q <= P_ULTRA; q++)
        if ( s == QualityKey(q) )
            return q;
    return QUALITY_UNSET;
}

SideState ParseSide(const std::string &text)
{
    SideState s;
    s.present = true;
    for (size_t a = 0; a < text.size();)
    {
        size_t e = text.find('\n', a);
        std::string l = text.substr(a, e == std::string::npos ? std::string::npos : e - a);
        a = e == std::string::npos ? text.size() : e + 1;
        const size_t c = l.find(';');
        if ( c != std::string::npos )
            l = l.substr(0, c);
        const size_t eq = l.find('=');
        if ( eq == std::string::npos )
            continue;
        auto trim = [](std::string v) {
            const size_t b = v.find_first_not_of(" \t\r");
            if ( b == std::string::npos )
                return std::string();
            return v.substr(b, v.find_last_not_of(" \t\r") - b + 1);
        };
        const std::string k = trim(l.substr(0, eq)), v = Lower(trim(l.substr(eq + 1)));
        if ( k == "look" )
            s.look = ParseLook(v, &s.lookAsk);
        else if ( k == "quality" )
            s.quality = ParseQuality(v);
        else if ( k == "videos" )
            s.videos = v == "hd" ? 1 : (v == "1998" ? 0 : -1);
        else if ( k == "viewshape" )
            s.viewshape = v == "wide" ? 1 : 0;
        else if ( k == "drawdist_own" && !v.empty() )
            s.drawOwn = atoi(v.c_str()) < 0 ? -1 : (atoi(v.c_str()) > 4 ? 4 : atoi(v.c_str()));
        else if ( k == "preset" )
        {
            const char *keys[P_COUNT] = {"original", "low", "medium", "high", "ultra", "vr", "vrclassic"};
            for (int p = 0; p < P_COUNT; p++)
                if ( v == keys[p] )
                    s.preset = p;
        }
    }
    if ( s.look == LOOK_UNSET && !s.lookAsk )
        s.present = false;    // not a usable side file
    return s;
}

Settings Reconcile(const FileState &f, const SideState &side)
{
    if ( f.lookLine || !side.present )
        return Migrate(f);
    if ( f.preset == side.preset )
    {
        // only rewritten by the older version: the side file's choices hold
        FileState n = f;
        n.lookLine = true;
        n.look = side.look;
        n.lookAsk = side.lookAsk;
        n.quality = side.quality;
        return Migrate(n);
    }
    // changed in the older version: its preset wins (a 0.8.5 file), the quality kept under the 1998 look
    Settings s = Migrate(f);
    if ( s.lookMode && s.look == LOOK_1998 && IsQuality(side.quality) )
        s.quality = side.quality;
    return s;
}

int QualityFromBench(const std::string &benchLine)
{
    const size_t a = benchLine.rfind("->");
    if ( a == std::string::npos )
        return QUALITY_UNSET;
    size_t b = a + 2;
    while ( b < benchLine.size() && benchLine[b] == ' ' )
        b++;
    size_t e = b;
    while ( e < benchLine.size() && benchLine[e] != ' ' && benchLine[e] != '\r' && benchLine[e] != '\n' )
        e++;
    const std::string pick = Lower(benchLine.substr(b, e - b));
    if ( pick == "original" )
        return P_LOW;
    return ParseQuality(pick);
}

Settings Migrate(const FileState &f)
{
    Settings s;
    if ( f.lookLine )
    {
        // 0.8.6+: as saved. A "look =" line with no usable preset is still a saved choice.
        s.lookMode = true;
        s.look = f.lookAsk ? LOOK_UNSET : f.look;
        s.choicePending = s.look == LOOK_UNSET;
        s.quality = IsQuality(f.quality) ? f.quality : QUALITY_UNSET;
        s.preset = PresetFor(s.look, s.quality);
        return s;
    }
    switch ( f.preset )
    {
    case P_ORIGINAL:
        s.lookMode = true;
        s.look = LOOK_1998;
        s.quality = QualityFromBench(f.bench);
        break;
    case P_LOW:
    case P_MEDIUM:
    case P_HIGH:
    case P_ULTRA:
        s.lookMode = true;
        s.look = LOOK_REFORGED;
        s.quality = f.preset;
        break;
    default:
        // vr / vrclassic: the VR apps' own rules; no preset: not a saved file
        s.lookMode = false;
        s.preset = f.preset;
        return s;
    }
    s.preset = PresetFor(s.look, s.quality);
    return s;
}

int BenchPick(double p90, double mean, const double ratio[P_COUNT])
{
    const int order[] = {P_ULTRA, P_HIGH, P_MEDIUM, P_LOW};
    for (int p : order)
    {
        const double k = ratio[p];
        if ( p90 * k <= 16.7 && mean * k <= 15.0 )
            return p;
    }
    return P_LOW;
}

}
