// Multiplayer unit positions on big maps (src/net_pos.h). No SDL, no game data.
//   c++ -std=c++14 -Wall -Isrc tests/net_pos_test.cpp -o net_pos_test
#include "net_pos.h"

#include <cmath>
#include <cstdio>

static int g_checks = 0, g_failed = 0;

static void Check(bool ok, const char *what)
{
    g_checks++;
    if ( !ok )
    {
        g_failed++;
        if ( g_failed < 20 )
            printf("FAIL: %s\n", what);
    }
}

static double OldDecode(int16_t v) { return 2.0 * v; }   // before: 2 * pos

int main()
{
    const double sector = 1200.0, inside = 1210.0;   // CorrectPositionInLevelBox margin
    int oldWrongBig = 0;
    for (int sectors = 4; sectors <= 109; sectors++)
    {
        const double size = sectors * sector;
        for (double x = inside; x <= size - inside; x += 97.3)
        {
            const double z = -x;
            const double y = fmod(x, 3000.0) - 1500.0;
            const int16_t ex = NetPos::Encode(x), ey = NetPos::Encode(y), ez = NetPos::Encode(z);
            char what[128];
            snprintf(what, sizeof(what), "map %d sectors: x %.1f -> %.1f", sectors, x, NetPos::UnpackX(ex));
            Check(fabs(NetPos::UnpackX(ex) - x) < 2.0, what);
            snprintf(what, sizeof(what), "map %d sectors: z %.1f -> %.1f", sectors, z, NetPos::UnpackZ(ez));
            Check(fabs(NetPos::UnpackZ(ez) - z) < 2.0, what);
            Check(fabs(NetPos::UnpackY(ey) - y) < 2.0, "height");
            if ( size <= 65534.0 )   // up to 54 sectors: exactly the old values
            {
                Check(NetPos::UnpackX(ex) == OldDecode(ex), "normal map: x same as before");
                Check(NetPos::UnpackZ(ez) == OldDecode(ez), "normal map: z same as before");
                Check(NetPos::UnpackY(ey) == OldDecode(ey), "normal map: y same as before");
            }
            else if ( fabs(OldDecode(ex) - x) > 2.0 || fabs(OldDecode(ez) - z) > 2.0 )
                oldWrongBig++;
        }
    }
    Check(oldWrongBig > 0, "the old decoding was wrong somewhere on a 55+ sector map");
    printf("old decoding: %d wrong positions on 55..109 sector maps (the 'ghost unit' jumps)\n", oldWrongBig);
    // a unit on a 64x64 map near the far corner: x 75000, z -75000
    Check(fabs(NetPos::UnpackX(NetPos::Encode(75000.0)) - 75000.0) < 2.0, "64x64 corner x");
    Check(fabs(NetPos::UnpackZ(NetPos::Encode(-75000.0)) + 75000.0) < 2.0, "64x64 corner z");
    Check(OldDecode(NetPos::Encode(75000.0)) < 0.0, "64x64 corner x: old decoding put it outside the map");
    printf("net_pos: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
