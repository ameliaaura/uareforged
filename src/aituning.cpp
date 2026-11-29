// Loader for ai-tuning.txt + the UA_AI_DEBUG log channel.
// See aituning.h for the contract.

#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <errno.h>
#include <limits.h>
#include <string>
#include <fstream>
#include <sstream>

#include "aituning.h"

namespace AITune
{

Values g;

bool Debug()
{
    static int cached = -1;
    if ( cached < 0 )
    {
        const char *v = getenv("UA_AI_DEBUG");
        cached = ( v && v[0] && strcmp(v, "0") != 0 ) ? 1 : 0;
    }
    return cached != 0;
}

void Log(const char *fmt, ...)
{
    if ( !Debug() )
        return;

    fputs("[UA_AI] ", stderr);

    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
}

static std::string Trim(const std::string &s)
{
    size_t b = s.find_first_not_of(" \t\r\n");
    if ( b == std::string::npos )
        return std::string();
    size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

// One table drives parsing, the debug dump and DefaultsText(). Every entry is
// either an int or a double member of Values.
struct TKey
{
    const char *name;
    int    Values::*pi;
    double Values::*pd;
    const char *help;   // the comment DefaultsText() writes after the value
};

static const TKey Keys[] =
{
    // commander mode is handled separately ("commander = influence|classic")
    { "commander.reserve_fraction",     NULL, &Values::ReserveFraction, "the station never spends its last 20% of energy" },
    { "commander.price_surcharge",      NULL, &Values::PriceSurcharge, "each vehicle costs +5% of the side's fielded energy (anti-snowball)" },
    { "commander.delay_scale",          NULL, &Values::DelayScale, "multiplies every desire's cool-down (0.5 = acts twice as often)" },

    { "force.conquer_floor",            &Values::ForceConquerFloor, NULL, "minimum conquest force before the conquer_min clamp" },
    { "force.conquer_min",              &Values::ForceConquerMin, NULL, "hard minimum energy of a conquest squad" },
    { "force.defense_floor",            &Values::ForceDefenseFloor, NULL, "minimum defence force" },
    { "force.defense_cap",              &Values::ForceDefenseCap, NULL, "maximum defence force" },
    { "force.robo_floor",               &Values::ForceRoboFloor, NULL, "minimum strike force sent at an enemy host station" },
    { "force.recon_energy",             &Values::ForceReconEnergy, NULL, "recon force: one cheap scout" },

    { "aggr.conquer",                   &Values::AggrConquer, NULL, "aggression of conquest squads (0..100)" },
    { "aggr.conquer_powerstation",      &Values::AggrConquerPowerStation, NULL, "squads sent at power stations: capture quietly" },
    { "aggr.defense",                   &Values::AggrDefense, NULL, "defence and anti-station squads" },
    { "aggr.recon",                     &Values::AggrRecon, NULL, "scouts: look, don't fight" },
    { "aggr.new_unit",                  &Values::AggrNewUnit, NULL, "a freshly beamed vehicle" },

    { "aggr.keep_primary",              &Values::AggrKeepPrimary, NULL, "below this a squad abandons ordered fights" },
    { "aggr.engage_secondary",          &Values::AggrEngageSecondary, NULL, "at or above: picks up threats on its own" },
    { "aggr.opportunist_capture",       &Values::AggrOpportunistCapture, NULL, "exactly this: also grabs sectors it flies over" },
    { "aggr.berserk",                   &Values::AggrBerserk, NULL, "attack anything, ignore morale" },

    { "morale.fight_ratio",             NULL, &Values::MoraleFightRatio, "fight while own/enemy energy ratio is above this" },
    { "morale.rally_ratio",             NULL, &Values::MoraleRallyRatio, "once fleeing, the ratio needed to turn around" },

    { "cadence.layer1_ms",              &Values::CadenceLayer1Ms, NULL, "lifecycle / order-relay tick, ms (keep >= 50)" },
    { "cadence.layer2_ms",              &Values::CadenceLayer2Ms, NULL, "target-acquisition tick, ms" },
    { "cadence.threat_scan_ms",         &Values::CadenceThreatScanMs, NULL, "sector threat scan, ms" },

    { "desire.conquer.base",            NULL, &Values::DesireConquerBase, "conquer score = base / distance" },
    { "desire.conquer.self",            &Values::DesireConquerSelf, NULL, "score of the cell the station stands on" },
    { "desire.conquer.purpose_flat",    &Values::DesireConquerPurposeFlat, NULL, "special-purpose sector flat score" },
    { "desire.conquer.gate_bonus",      &Values::DesireConquerGateBonus, NULL, "the beam gate" },
    { "desire.conquer.power_bonus",     &Values::DesireConquerPowerBonus, NULL, "power stations" },
    { "desire.conquer.adj_friendly",    &Values::DesireConquerAdjFriendly, NULL, "per adjacent own sector" },
    { "desire.conquer.enemy_robo",      &Values::DesireConquerEnemyRobo, NULL, "per enemy host station sighted there" },
    { "desire.conquer.enemy_unit",      &Values::DesireConquerEnemyUnit, NULL, "per enemy unit sighted there" },

    { "desire.defense.station_threat",  &Values::DesireDefenseStationThreat, NULL, "enemy within 2 sectors of the station" },
    { "desire.defense.base",            NULL, &Values::DesireDefenseBase, "squad score = base / distance" },
    { "desire.defense.territory_bonus", NULL, &Values::DesireDefenseTerritoryBonus, "squad inside own territory" },

    { "desire.radar.unseen_neighbor",   NULL, &Values::DesireRadarUnseenNeighbor, "per fogged neighbour sector" },
    { "desire.radar.coverage_div",      &Values::DesireRadarCoverageDiv, NULL, "build radar while unseen sectors / this > own radars (>= 1)" },
    { "desire.recon.unseen_neighbor",   NULL, &Values::DesireReconUnseenNeighbor, "per fogged neighbour sector" },
    { "desire.power.adjacent_factor",   NULL, &Values::DesirePowerAdjacentFactor, "score multiplier if a power station is already adjacent" },
    { "desire.power.unit_penalty",      NULL, &Values::DesirePowerUnitPenalty, "per unit loitering in the build sector" },
    { "desire.safety.adj_building",     NULL, &Values::DesireSafetyAdjBuilding, "flak: per adjacent own special-purpose sector" },

    { "influence.tick_ms",              &Values::InfluenceTickMs, NULL, "influence map rebuild, ms" },
    { "influence.spread",               NULL, &Values::InfluenceSpread, "how far power bleeds into neighbour sectors (0..1)" },
    { "influence.threat_decay",         NULL, &Values::InfluenceThreatDecay, "threat memory per tick (0..1; 0.95 = ~14 s half-life)" },
    { "influence.threat_norm",          NULL, &Values::InfluenceThreatNorm, "energy at which a sector counts as half threatened (> 0)" },
    { "influence.conquer_weight",       NULL, &Values::InfluenceConquerWeight, "conquer-score shift at total local dominance" },
    { "influence.defense_weight",       NULL, &Values::InfluenceDefenseWeight, "defence-score bonus at full threat" },
};

static void DumpEffective(const char *origin)
{
    Log("tuning source: %s\n", origin);
    Log("tune commander = %s\n",
        g.CommanderMode == COMMANDER_INFLUENCE ? "influence" : "classic");

    for ( const TKey &k : Keys )
    {
        if ( k.pi )
            Log("tune %s = %d\n", k.name, g.*k.pi);
        else
            Log("tune %s = %.6g\n", k.name, g.*k.pd);
    }
}

// ---- the player's switch ----

static int s_choice = CHOICE_1998;

void SetChoice(int choice)
{
    s_choice = choice == CHOICE_SMARTER ? CHOICE_SMARTER : CHOICE_1998;
}

int Choice()
{
    return s_choice;
}

const char *ChoiceKey(int choice)
{
    return choice == CHOICE_SMARTER ? "smarter" : "1998";
}

int ChoiceFromKey(const std::string &key)
{
    std::string k = Trim(key);
    for ( char &c : k )
        if ( c >= 'A' && c <= 'Z' )
            c = c - 'A' + 'a';
    return k == "smarter" ? CHOICE_SMARTER : CHOICE_1998;
}

ESource Decide(bool fileExists, bool netGame, int choice)
{
    if ( netGame )
        return SOURCE_NET;       // every machine of a network game plays the same commander
    if ( fileExists )
        return SOURCE_FILE;      // the file wins over the switch
    return choice == CHOICE_SMARTER ? SOURCE_SMARTER : SOURCE_1998;
}

// ---- the file ----

std::string FilePath()
{
    const char *envPath = getenv("UA_AI_TUNING");
    return ( envPath && envPath[0] ) ? std::string(envPath) : std::string("ai-tuning.txt");
}

bool FileExists(const std::string &path)
{
    FILE *f = fopen(path.c_str(), "rb");
    if ( !f )
        return false;
    fclose(f);
    return true;
}

std::string OffPath(const std::string &path)
{
    std::string stem = path;
    const size_t slash = stem.find_last_of("/\\");
    const size_t dot = stem.rfind('.');
    if ( dot != std::string::npos && (slash == std::string::npos || dot > slash) )
        stem.erase(dot);
    std::string off = stem + ".off.txt";
    for ( int n = 2; FileExists(off) && n < 1000; n++ )
        off = stem + ".off-" + std::to_string(n) + ".txt";
    return off;
}

bool Equal(const Values &a, const Values &b)
{
    if ( a.CommanderMode != b.CommanderMode )
        return false;
    for ( const TKey &k : Keys )
        if ( k.pi ? a.*k.pi != b.*k.pi : a.*k.pd != b.*k.pd )
            return false;
    return true;
}

// Values the game cannot work with: back in range (warned once each).
int Sanitize(Values &v, const std::string &name)
{
    const Values d;
    int fixed = 0;

    // not-a-number / infinity / absurd sizes: the default
    for ( const TKey &k : Keys )
    {
        if ( !k.pd )
            continue;
        double &x = v.*k.pd;
        if ( !std::isfinite(x) || x > 1e9 || x < -1e9 )
        {
            fprintf(stderr, "[UA_AI] %s: '%s' out of range, using %.6g\n", name.c_str(), k.name, d.*k.pd);
            x = d.*k.pd;
            fixed++;
        }
    }

    auto clampD = [&](double &x, double lo, double hi, const char *key)
    {
        if ( x < lo || x > hi )
        {
            const double was = x;
            x = x < lo ? lo : hi;
            fprintf(stderr, "[UA_AI] %s: '%s' = %.6g out of range, using %.6g\n", name.c_str(), key, was, x);
            fixed++;
        }
    };
    auto clampI = [&](int &x, int lo, int hi, const char *key)
    {
        if ( x < lo || x > hi )
        {
            const int was = x;
            x = x < lo ? lo : hi;
            fprintf(stderr, "[UA_AI] %s: '%s' = %d out of range, using %d\n", name.c_str(), key, was, x);
            fixed++;
        }
    };

    // a divisor (integer division by zero stops the game)
    clampI(v.DesireRadarCoverageDiv, 1, INT_MAX, "desire.radar.coverage_div");
    // threat / (threat + norm): norm <= 0 divides by zero
    if ( v.InfluenceThreatNorm <= 0.0 )
    {
        fprintf(stderr, "[UA_AI] %s: 'influence.threat_norm' must be above 0, using %.6g\n", name.c_str(), d.InfluenceThreatNorm);
        v.InfluenceThreatNorm = d.InfluenceThreatNorm;
        fixed++;
    }
    // memory that grows without end turns into infinity, then not-a-number
    clampD(v.InfluenceThreatDecay, 0.0, 1.0, "influence.threat_decay");
    clampD(v.InfluenceSpread, 0.0, 1.0, "influence.spread");
    // cool-downs become int: keep the product inside int
    clampD(v.DelayScale, 0.0, 100.0, "commander.delay_scale");
    // ticks: 0 = every frame (allowed); below 0 makes no sense
    clampI(v.CadenceLayer1Ms, 0, 600000, "cadence.layer1_ms");
    clampI(v.CadenceLayer2Ms, 0, 600000, "cadence.layer2_ms");
    clampI(v.CadenceThreatScanMs, 0, 600000, "cadence.threat_scan_ms");
    clampI(v.InfluenceTickMs, 0, 600000, "influence.tick_ms");
    return fixed;
}

int ParseText(std::istream &in, Values &v, const std::string &name)
{
    const char *path = name.c_str();
    int warnings = 0;

    // The file's presence opts into the modern commander unless it says
    // otherwise ("commander = classic").
    v.CommanderMode = COMMANDER_INFLUENCE;

    int lineNo = 0;
    std::string line;
    while ( std::getline(in, line) )
    {
        lineNo++;

        // a UTF-8 byte order mark (some editors write one) is not part of the first key
        if ( lineNo == 1 && line.size() >= 3 && (unsigned char)line[0] == 0xEF && (unsigned char)line[1] == 0xBB &&
             (unsigned char)line[2] == 0xBF )
            line.erase(0, 3);

        size_t hash = line.find('#');
        if ( hash != std::string::npos )
            line.erase(hash);

        line = Trim(line);
        if ( line.empty() )
            continue;

        size_t eq = line.find('=');
        if ( eq == std::string::npos )
        {
            fprintf(stderr, "[UA_AI] %s:%d: ignored line without '=': %.60s%s\n", path, lineNo, line.c_str(),
                    line.size() > 60 ? "..." : "");
            warnings++;
            continue;
        }

        std::string key = Trim( line.substr(0, eq) );
        std::string val = Trim( line.substr(eq + 1) );

        if ( key.empty() || val.empty() )
        {
            fprintf(stderr, "[UA_AI] %s:%d: ignored malformed line\n", path, lineNo);
            warnings++;
            continue;
        }

        if ( key == "commander" )
        {
            if ( val == "influence" )
                v.CommanderMode = COMMANDER_INFLUENCE;
            else if ( val == "classic" )
                v.CommanderMode = COMMANDER_CLASSIC;
            else
            {
                fprintf(stderr, "[UA_AI] %s:%d: commander must be 'influence' or 'classic', got '%.40s'\n",
                        path, lineNo, val.c_str());
                warnings++;
            }
            continue;
        }

        bool matched = false;
        for ( const TKey &k : Keys )
        {
            if ( key == k.name )
            {
                char *end = NULL;
                errno = 0;
                if ( k.pi )
                {
                    long n = strtol(val.c_str(), &end, 10);
                    if ( end && end != val.c_str() && *end == '\0' && errno != ERANGE && n >= INT_MIN && n <= INT_MAX )
                        v.*k.pi = (int)n;
                    else
                    {
                        fprintf(stderr, "[UA_AI] %s:%d: '%s' wants a whole number, got '%.40s'\n",
                                path, lineNo, key.c_str(), val.c_str());
                        warnings++;
                    }
                }
                else
                {
                    double n = strtod(val.c_str(), &end);
                    if ( end && end != val.c_str() && *end == '\0' && std::isfinite(n) )
                        v.*k.pd = n;
                    else
                    {
                        fprintf(stderr, "[UA_AI] %s:%d: '%s' wants a number, got '%.40s'\n",
                                path, lineNo, key.c_str(), val.c_str());
                        warnings++;
                    }
                }
                matched = true;
                break;
            }
        }

        if ( !matched )
        {
            fprintf(stderr, "[UA_AI] %s:%d: unknown key '%.60s' ignored\n", path, lineNo, key.c_str());
            warnings++;
        }
    }

    return warnings + Sanitize(v, name);
}

// Read the file at `path` into v from the built-in values. False when there is none.
static bool ReadFile(const std::string &path, Values &v)
{
    std::ifstream f(path.c_str(), std::ios::in | std::ios::binary);
    if ( !f.is_open() )
        return false;
    v = Values();
    ParseText(f, v, path);
    return true;
}

void Load()
{
    const char *envPath = getenv("UA_AI_TUNING");
    const std::string path = FilePath();

    Values v;
    if ( !ReadFile(path, v) )
    {
        // No tuning file: compiled-in defaults, classic commander,
        // bit-identical to a build without the tuning code.
        if ( envPath && envPath[0] )
            fprintf(stderr, "[UA_AI] UA_AI_TUNING points to unreadable '%s', using built-in defaults\n", path.c_str());

        if ( Debug() )
            DumpEffective("built-in defaults (no ai-tuning.txt)");
        return;
    }

    g = v;
    if ( Debug() )
        DumpEffective(path.c_str());
}

ESource Apply(bool netGame)
{
    const std::string path = FilePath();
    Values v;
    const bool file = !netGame && ReadFile(path, v);
    const ESource src = Decide(file, netGame, s_choice);

    switch ( src )
    {
    case SOURCE_FILE:
        g = v;
        printf("commander: tuning file %s (%s commander)\n", path.c_str(),
               g.CommanderMode == COMMANDER_INFLUENCE ? "influence" : "classic");
        break;
    case SOURCE_SMARTER:
        g = Values();
        g.CommanderMode = COMMANDER_INFLUENCE;
        printf("commander: smarter (influence commander, built-in values, no tuning file)\n");
        break;
    case SOURCE_NET:
        g = Values();
        printf("commander: 1998 (multiplayer: every player the same; switch and tuning file not used)\n");
        break;
    default:
        g = Values();
        printf("commander: 1998 (classic commander, built-in values)\n");
        break;
    }

    if ( Debug() )
        DumpEffective(src == SOURCE_FILE ? path.c_str() : "built-in defaults");
    return src;
}

// ---- "Edit tuning file" ----

std::string DefaultsText()
{
    const Values d;
    std::string t;
    t += "# ai-tuning.txt - UA Reforged enemy commander tuning\n";
    t += "#\n";
    t += "# While this file exists it decides how the enemy host stations play in single\n";
    t += "# player missions, instead of the Options switch \"Enemy commanders\". It is read\n";
    t += "# at every mission start: save it, then start or load a mission.\n";
    t += "# Format: \"key = value\", one per line; \"#\" starts a comment. Every key is\n";
    t += "# optional: one left out keeps the built-in value written here.\n";
    t += "# Multiplayer always uses the 1998 commander and these built-in values.\n";
    t += "# To go back to the switch, rename or remove this file (Options does it for you:\n";
    t += "# \"Use the switch instead\" renames it to ai-tuning.off.txt).\n";
    t += "\n";
    t += "# influence = the newer commander (prefers fronts where it outguns you, defends\n";
    t += "# sectors under pressure); classic = the 1998 target choice.\n";
    t += "commander = influence\n\n";
    char buf[96];
    std::string group;
    for ( const TKey &k : Keys )
    {
        const std::string name(k.name);
        const std::string g0 = name.substr(0, name.find('.'));
        if ( g0 != group )
        {
            if ( !group.empty() )
                t += "\n";
            group = g0;
        }
        if ( k.pi )
            snprintf(buf, sizeof(buf), "%s = %d", k.name, d.*k.pi);
        else
            snprintf(buf, sizeof(buf), "%s = %.6g", k.name, d.*k.pd);
        std::string l(buf);
        if ( l.size() < 44 )
            l.append(44 - l.size(), ' ');
        t += l + "# " + k.help + "\n";
    }
    return t;
}

std::vector<std::string> ExampleCandidates(const std::string &baseDir)
{
    std::string b = baseDir;
    if ( !b.empty() && b.back() != '/' && b.back() != '\\' )
        b += '/';
    const char *name = "ai-tuning.example.txt";
    return {
        b + "../Resources/" + name,          // macOS: UA Reforged.app/Contents/MacOS -> Contents/Resources
        b + "../" + name,                    // Windows: <install>/engine -> <install>
        b + "../share/ua-reforged/" + name,  // Linux AppImage: usr/bin -> usr/share/ua-reforged
        b + name,                            // a build or a folder with everything in it
        b + "docs/" + name,                  // a source checkout
    };
}

static bool ReadWhole(const std::string &path, std::string *out)
{
    std::ifstream f(path.c_str(), std::ios::in | std::ios::binary);
    if ( !f.is_open() )
        return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    *out = ss.str();
    return !out->empty();
}

static bool WriteWhole(const std::string &path, const std::string &data)
{
    FILE *f = fopen(path.c_str(), "wb");   // only ever for a file that does not exist yet
    if ( !f )
        return false;
    const bool ok = fwrite(data.data(), 1, data.size(), f) == data.size();
    const bool closed = fclose(f) == 0;
    if ( !ok || !closed )
    {
        remove(path.c_str());
        return false;
    }
    return true;
}

EEnsure EnsureFile(const std::string &path, const std::vector<std::string> &exampleCandidates)
{
    if ( FileExists(path) )
        return ENSURE_EXISTED;

    // the player's own file, put aside earlier with "Use the switch instead": back, edits and all
    std::string stem = path;
    const size_t slash = stem.find_last_of("/\\");
    const size_t dot = stem.rfind('.');
    if ( dot != std::string::npos && (slash == std::string::npos || dot > slash) )
        stem.erase(dot);
    const std::string off = stem + ".off.txt";
    if ( FileExists(off) && rename(off.c_str(), path.c_str()) == 0 )
        return ENSURE_RESTORED;

    std::string text;
    for ( const std::string &c : exampleCandidates )
        if ( ReadWhole(c, &text) )
            return WriteWhole(path, text) ? ENSURE_FROM_EXAMPLE : ENSURE_FAILED;

    return WriteWhole(path, DefaultsText()) ? ENSURE_FROM_DEFAULTS : ENSURE_FAILED;
}

std::string TurnOff(const std::string &path)
{
    if ( !FileExists(path) )
        return std::string();
    const std::string off = OffPath(path);
    if ( FileExists(off) )   // every free name taken: leave everything as it is
        return std::string();
    if ( rename(path.c_str(), off.c_str()) != 0 )
        return std::string();
    return off;
}

std::string FileUrl(const std::string &absPath)
{
    static const char *hex = "0123456789ABCDEF";
    std::string p = absPath;
    for ( char &c : p )
        if ( c == '\\' )
            c = '/';
    std::string u = "file://";
    if ( p.empty() || p[0] != '/' )
        u += '/';             // C:/... -> file:///C:/...
    for ( unsigned char c : p )
    {
        const bool plain = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                           c == '-' || c == '_' || c == '.' || c == '~' || c == '/' || c == ':';
        if ( plain )
            u += (char)c;
        else
        {
            u += '%';
            u += hex[c >> 4];
            u += hex[c & 15];
        }
    }
    return u;
}

}
