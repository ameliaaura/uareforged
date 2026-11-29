#ifndef NET_POS_H_INCLUDED
#define NET_POS_H_INCLUDED

#include <cstdint>

// Multiplayer unit positions (vhcldata in yw_net.h) travel as int16 of position / 2.
// That holds +-65534 world units, about 54 sectors of 1200: on a wider or deeper map
// the value wrapped, and the other players saw the unit jump to the far side of the
// map ("ghost units"; the engine logged "impossible position"). In this world x is
// never negative and z never positive (units stay at least one sector inside the
// border, ypabact.cpp CorrectPositionInLevelBox), so the same 16 bits read as x >= 0
// and z <= 0 are exact up to about 109 sectors. Below 54 sectors this gives exactly
// the old values, and the message format is unchanged.
namespace NetPos
{
inline int16_t Encode(double v)                 // as the sender always did
{
    return (int16_t)(int32_t)((int32_t)v / 2);
}

inline double UnpackY(int16_t v)                // height: signed, small (as before, all platforms)
{
    return 2.0 * (double)v;
}

#ifdef __ANDROID__
// Quest: unchanged for this desktop release (the old signed decoding)
inline double UnpackX(int16_t v) { return 2.0 * (double)v; }
inline double UnpackZ(int16_t v) { return 2.0 * (double)v; }
#else
inline double UnpackX(int16_t v)                // x: 0 .. +131070
{
    return 2.0 * (double)(uint16_t)v;
}

inline double UnpackZ(int16_t v)                // z: -131070 .. 0
{
    int32_t u = (uint16_t)v;
    if ( u > 0 )
        u -= 65536;
    return 2.0 * (double)u;
}
#endif
}

#endif
