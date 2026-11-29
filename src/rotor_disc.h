#ifndef ROTOR_DISC_H_INCLUDED
#define ROTOR_DISC_H_INCLUDED

// HD helicopter rotor blur (Reforge pack): the OBJ group "<model>_rotor_disc" is a card textured with the
// spinning-blade blur from the model's _fx_air map. Its material has d < 1, so it draws in the lumtracy pass
// like the 1998 rotor sprite (PROP1.ANM and friends on FX2.ILBM). Two differences made the HD disc read as a
// glowing white plate instead of the 1998 faint grey blur:
//   1. the GLOW (bloom) pass takes every lumtracy draw as a light source;
//   2. the HD blur is close to white and fairly opaque, so after the luminance-as-alpha conversion it covers
//      about twice as much of what is behind it as the 1998 sprite does.
// The rotor disc groups therefore stay out of the glow and draw with their strength scaled down to the 1998
// sprite's. The same map's other cell (gun flash, group "<model>_flash") is unchanged.
// The satellite's group of the same name (VP_SATT2_rotor_disc) is its energy emitter, not a rotor: unchanged.
// No GL here (tests/rotor_disc_test.cpp).

#include <cstdlib>
#include <string>

namespace RotorDisc
{

// 1998 rotor sprite vs HD blur, mean emitted coverage over the disc (luminance-as-alpha texels):
// see the comment in obj3d.cpp where this is applied.
const float kDefaultScale = 0.5f;

inline bool EndsWithNoCase(const std::string &s, const char *suffix)
{
    const std::string t(suffix);
    if (s.size() < t.size())
        return false;
    for (size_t i = 0; i < t.size(); i++)
    {
        char a = s[s.size() - t.size() + i], b = t[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b)
            return false;
    }
    return true;
}

inline bool StartsWithNoCase(const std::string &s, const char *prefix)
{
    const std::string t(prefix);
    if (s.size() < t.size())
        return false;
    for (size_t i = 0; i < t.size(); i++)
    {
        char a = s[i], b = t[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b)
            return false;
    }
    return true;
}

// OBJ "g"/"o" name of a rotor blur card.
inline bool IsRotorGroup(const std::string &group)
{
    return EndsWithNoCase(group, "_rotor_disc") && !StartsWithNoCase(group, "vp_satt2_");
}

// Strength scale from UA_ROTOR_STRENGTH (look-dev / before-after checks): 0..1, empty or bad = default,
// 1 = the 0.8.5 look (glow exclusion still applies).
inline float ScaleFromEnv(const char *v)
{
    if (!v || !v[0])
        return kDefaultScale;
    char *end = NULL;
    double d = strtod(v, &end);
    if (end == v || !(d >= 0.0) || d > 1.0)
        return kDefaultScale;
    return (float)d;
}

} // namespace RotorDisc

#endif
