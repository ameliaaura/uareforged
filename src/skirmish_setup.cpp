#include "skirmish_setup.h"

namespace SkirmishSetup
{
namespace
{
const Station *First(const MapInfo &m, int owner)
{
    for ( const Station &s : m.stations )
        if ( s.owner == owner )
            return &s;
    return nullptr;
}

bool ValidOwner(int o)
{
    return o >= 1 && o <= 7;
}

int Allies(const Choice &c, int except)
{
    int n = 0;
    for ( int o = 1; o < 8; o++ )
        if ( o != c.me && o != except && c.role[o] == ROLE_ALLY )
            n++;
    return n;
}
}

uint32_t OwnerBits(const MapInfo &m)
{
    uint32_t b = 0;
    for ( const Station &s : m.stations )
        if ( ValidOwner(s.owner) )
            b |= 1u << s.owner;
    return b;
}

std::vector<int> Owners(const MapInfo &m)
{
    std::vector<int> v;
    const uint32_t b = OwnerBits(m);
    for ( int o = 1; o < 8; o++ )
        if ( b & (1u << o) )
            v.push_back(o);
    return v;
}

bool Playable(const MapInfo &m)
{
    return m.network && Owners(m).size() >= 2;
}

Choice Default(const MapInfo &m)
{
    Choice c;
    c.map = m.id;
    const std::vector<int> owners = Owners(m);
    if ( owners.empty() )
        return c;
    c.me = (OwnerBits(m) & 2u) ? 1 : owners.front();
    for ( int o = 0; o < 8; o++ )
        c.role[o] = ROLE_ENEMY;
    if ( owners.size() >= 3 )
    {
        const Station *mine = First(m, c.me);
        int best = 0;
        float bestD = 0.f;
        for ( int o : owners )
        {
            if ( o == c.me )
                continue;
            const Station *s = First(m, o);
            const float dx = s->x - mine->x, dz = s->z - mine->z, d = dx * dx + dz * dz;
            if ( !best || d < bestD )
                best = o, bestD = d;
        }
        c.role[best] = ROLE_ALLY;
    }
    return c;
}

void SetMe(Choice *c, const MapInfo &m, int owner)
{
    if ( owner == c->me || !(OwnerBits(m) & (1u << owner)) )
        return;
    const int old = c->me;
    if ( ValidOwner(old) )
        c->role[old] = c->role[owner];
    c->role[owner] = ROLE_ENEMY;
    c->me = owner;
}

int StepMe(const Choice &c, const MapInfo &m, int dir)
{
    const std::vector<int> owners = Owners(m);
    if ( owners.empty() )
        return c.me;
    int at = 0;
    for ( size_t i = 0; i < owners.size(); i++ )
        if ( owners[i] == c.me )
            at = (int)i;
    const int n = (int)owners.size();
    return owners[((at + (dir < 0 ? -1 : 1)) % n + n) % n];
}

int StepRole(const Choice &c, int owner, int dir)
{
    int r = ValidOwner(owner) ? c.role[owner] : ROLE_ENEMY;
    for ( int i = 0; i < ROLE_COUNT; i++ )
    {
        r = ((r + (dir < 0 ? -1 : 1)) % ROLE_COUNT + ROLE_COUNT) % ROLE_COUNT;
        if ( r != ROLE_ALLY || Allies(c, owner) < kMaxAllies )
            return r;
    }
    return r;
}

std::string Text(const Choice &c, const MapInfo &m)
{
    std::string allies, enemies;
    for ( int o : Owners(m) )
    {
        if ( o == c.me )
            continue;
        if ( c.role[o] == ROLE_ALLY )
            allies += (allies.empty() ? "" : ",") + std::to_string(o);
        else if ( c.role[o] == ROLE_ENEMY )
            enemies += (enemies.empty() ? "" : ",") + std::to_string(o);
    }
    std::string t = std::to_string(c.map) + ",me=" + std::to_string(c.me);
    if ( !allies.empty() )
        t += ",ally=" + allies;
    if ( !enemies.empty() )
        t += ",enemy=" + enemies;
    return t;
}

Problem Build(const Choice &c, const MapInfo &m, SkirmishConfig::Config *out, std::string *why)
{
    int allies = 0, enemies = 0;
    for ( int o : Owners(m) )
        if ( o != c.me )
        {
            allies += c.role[o] == ROLE_ALLY ? 1 : 0;
            enemies += c.role[o] == ROLE_ENEMY ? 1 : 0;
        }
    if ( why )
        why->clear();
    if ( !enemies )
    {
        if ( why )
            *why = "no enemy";
        return NO_ENEMY;
    }
    if ( allies > kMaxAllies )
    {
        if ( why )
            *why = "more than " + std::to_string((int)kMaxAllies) + " computer allies";
        return TOO_MANY_ALLIES;
    }
    // the switch's own checks, on the switch's own text
    SkirmishConfig::Config cfg;
    std::string w;
    const std::string text = Text(c, m);
    if ( c.map != m.id || !SkirmishConfig::Parse(text.c_str(), &cfg, &w) ||
         !SkirmishConfig::CheckMap(cfg, m.network, OwnerBits(m), &w) )
    {
        if ( why )
            *why = c.map != m.id ? "the choice is for another map" : w;
        return INVALID;
    }
    if ( out )
        *out = cfg;
    return OK;
}

}
