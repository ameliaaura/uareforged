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
// The propeller planes' prop blur cards get the same treatment (IsPropDiscGroup below).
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

inline bool EqualsNoCase(const std::string &s, const char *t)
{
    return s.size() == std::string(t).size() && EndsWithNoCase(s, t);
}

// Propeller planes, Reforge pack 0.8.1 and older (pipeline fixedwing.prop_disc): the prop blur is a card on the
// inner part of the radial sprite in "<model>_fx_flash", exported in the generic "<model>_plume" group, d < 1 like
// the rotor discs. It is the same kind of draw and read as a glowing white plate for the same two reasons. "_plume"
// is also the exhaust group of the jets and rockets, so only the models whose plume group holds nothing but prop
// discs are listed (checked in pack 0.8.1: one flat card per propeller, flying and firing models):
// FLUG2 = Hetzel, FLUG1, TFLUG (two props). VP_ZEPPL_plume mixes its prop discs with other cards: not listed.
// From pack 0.8.2 on, the prop cards of FLUG2, FLUG1, TFLUG and ZEPPL are "<model>_rotor_disc" groups with their
// own turning blade-blur material ("<model>_fx_prop", flipbook r<deg> frames), so the "_rotor_disc" rule below
// covers them and this list only serves installs that still have pack 0.8.1 or older. ZEPPL's remaining
// "_plume" group in 0.8.2 holds only its crossed effect cards, which keep glowing.
inline bool IsPropDiscGroup(const std::string &group)
{
    return EqualsNoCase(group, "vp_flug2_plume") || EqualsNoCase(group, "vp_flug1_plume") ||
           EqualsNoCase(group, "vp_tflug_plume");
}

// OBJ "g"/"o" name of a rotor or propeller blur card.
inline bool IsRotorGroup(const std::string &group)
{
    return (EndsWithNoCase(group, "_rotor_disc") && !StartsWithNoCase(group, "vp_satt2_")) || IsPropDiscGroup(group);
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
