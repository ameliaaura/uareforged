#include "skirmish_config.h"

#include <cerrno>
#include <cstdlib>

namespace SkirmishConfig
{
namespace
{
// a whole decimal token in [lo, hi]
bool Number(const std::string &s, long lo, long hi, int *out)
{
    if ( s.empty() || s.size() > 9 )
        return false;
    for ( char ch : s )
        if ( ch < '0' || ch > '9' )
            return false;
    errno = 0;
    char *end = NULL;
    const long v = strtol(s.c_str(), &end, 10);
    if ( errno || !end || *end || v < lo || v > hi )
        return false;
    *out = (int)v;
    return true;
}

bool Has(const std::vector<int> &v, int o)
{
    for ( int x : v )
        if ( x == o )
            return true;
    return false;
}

bool Fail(std::string *why, const std::string &what)
{
    if ( why )
        *why = what;
    return false;
}
}

bool Parse(const char *text, Config *out, std::string *why)
{
    Config c;
    if ( !text || !*text )
        return Fail(why, "empty");
    const std::string s(text);
    std::vector<std::string> toks;
    size_t at = 0;
    while ( true )
    {
        const size_t comma = s.find(',', at);
        toks.push_back(s.substr(at, comma == std::string::npos ? std::string::npos : comma - at));
        if ( comma == std::string::npos )
            break;
        at = comma + 1;
    }

    if ( !Number(toks[0], 1, 255, &c.map) )
        return Fail(why, "map '" + toks[0] + "' is not a level id 1..255");

    std::vector<std::string> seen;
    std::vector<int> *list = NULL;
    for ( size_t i = 1; i < toks.size(); i++ )
    {
        const std::string &t = toks[i];
        const size_t eq = t.find('=');
        if ( eq == std::string::npos )
        {
            int o = 0;
            if ( !list )
                return Fail(why, "'" + t + "' is not key=value");
            if ( !Number(t, 1, 7, &o) )
                return Fail(why, "owner '" + t + "' is not 1..7");
            list->push_back(o);
            continue;
        }
        const std::string key = t.substr(0, eq), val = t.substr(eq + 1);
        for ( const std::string &k : seen )
            if ( k == key )
                return Fail(why, "'" + key + "' given twice");
        seen.push_back(key);
        list = NULL;
        int v = 0;
        if ( key == "me" || key == "ally" || key == "enemy" )
        {
            if ( !Number(val, 1, 7, &v) )
                return Fail(why, key + " '" + val + "' is not an owner 1..7");
            if ( key == "me" )
                c.me = v;
            else
            {
                list = key == "ally" ? &c.allies : &c.enemies;
                list->push_back(v);
            }
        }
        else if ( key == "bot" )
        {
            if ( !Number(val, 0, 1, &v) )
                return Fail(why, "bot '" + val + "' is not 0 or 1");
            c.bot = v != 0;
        }
        else if ( key == "failstation" )
        {
            if ( !Number(val, 1, 7, &v) )
                return Fail(why, "failstation '" + val + "' is not an owner 1..7");
            c.failStation = v;
        }
        else if ( key == "status" )
        {
            if ( !Number(val, 1, MAX_STATUS, &v) )
                return Fail(why, "status '" + val + "' is not 1..3600 seconds");
            c.statusSecs = v;
        }
        else
        {
            int *slot = key == "killenemies" ? &c.killEnemiesAt : key == "killme" ? &c.killMeAt :
                        key == "berserk" ? &c.berserkAt : key == "allymove" ? &c.allyMoveAt :
                        key == "allyorder" ? &c.allyOrderAt : key == "killally" ? &c.killAllyAt : NULL;
            if ( !slot )
                return Fail(why, "unknown option '" + key + "'");
            if ( !Number(val, 0, MAX_SECS, &v) )
                return Fail(why, key + " '" + val + "' is not 0..86400 game seconds");
            *slot = v;
        }
    }

    if ( !c.me )
        return Fail(why, "me=<owner> missing");
    if ( c.enemies.empty() )
        return Fail(why, "enemy=<owner> missing");
    std::vector<int> all{c.me};
    for ( const std::vector<int> *l : {&c.allies, &c.enemies} )
        for ( int o : *l )
        {
            if ( Has(all, o) )
                return Fail(why, "owner " + std::to_string(o) + " has two seats");
            all.push_back(o);
        }
    if ( c.failStation && !Has(all, c.failStation) )
        return Fail(why, "failstation " + std::to_string(c.failStation) + " is not a seat");
    if ( (c.allyMoveAt >= 0 || c.allyOrderAt >= 0 || c.killAllyAt >= 0) && c.allies.empty() )
        return Fail(why, "allymove / allyorder / killally need an ally");
    *out = c;
    return true;
}

bool CheckMap(const Config &c, bool networkMap, uint32_t stationOwnerBits, std::string *why)
{
    if ( !networkMap )
        return Fail(why, "level " + std::to_string(c.map) + " is not a multiplayer map");
    std::vector<int> all{c.me};
    all.insert(all.end(), c.allies.begin(), c.allies.end());
    all.insert(all.end(), c.enemies.begin(), c.enemies.end());
    for ( int o : all )
        if ( !(stationOwnerBits & (1u << o)) )
            return Fail(why, "map " + std::to_string(c.map) + " has no station for owner " + std::to_string(o));
    return true;
}
}
