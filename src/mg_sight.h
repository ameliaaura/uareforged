#ifndef MG_SIGHT_H_INCLUDED
#define MG_SIGHT_H_INCLUDED

// Machine guns and scenery (NC_STACK_ypabact::FireMinigun). Pure, no game headers: tests/mg_sight_test.cpp.
//
// The beam is the shot line (the gun's origin, the shot's direction). A unit the beam touches (the original test,
// with the gun's width) is hit only if the shot line reaches one of its collision spheres before anything solid:
// for each sphere the distance along the line to where the line enters it (EntryDistance); every entry lies on the
// same line, so the unit is exposed exactly when the nearest entry comes before the first obstacle on the line. The
// scenery is traced both ways between the origin and that entry (a shooter against a wall or inside a building
// meets the obstacle only on the way back), over every 300-unit collision tile the line crosses (ForEachTile).

#include <cmath>

namespace MgSight
{

// a unit whose nearest entry is closer to the muzzle than this is never blocked (no trace)
static const float kMuzzle = 1.0f;
// numeric tolerance only: an obstacle this close to the entry point (float rounding of the trace) does not block
static const float kEps = 1.0f;

// distance along the shot line to where it enters a sphere whose centre is `along` down the line and `lateral` off
// it; a sphere the line passes beside (it is touched by the gun's width) is reached at its closest approach
inline float EntryDistance(float along, float lateral, float radius)
{
    const float h2 = radius * radius - lateral * lateral;
    const float d = along - (h2 > 0.0f ? std::sqrt(h2) : 0.0f);
    return d > 0.0f ? d : 0.0f;
}

inline bool NeedsTrace(float entry)
{
    return entry > kMuzzle;
}

// the traces from the origin to the entry (fwd) and back (rev): something solid on the line before the entry?
inline bool Blocks(bool fwdHit, float fwdDist, bool revHit, float revDist, float entry)
{
    if ( !NeedsTrace(entry) )
        return false;
    return (fwdHit && fwdDist < entry - kEps) || (revHit && revDist < entry - kEps);
}

// Every 300-unit collision tile (index (x + 150) / 300, z counted the other way) that the segment (x0,z0)-(x1,z1)
// passes through, in order, each once; where it crosses a tile corner exactly, both side tiles too.
template <class F>
void ForEachTile(double x0, double z0, double x1, double z1, F f)
{
    const double gx0 = (x0 + 150.0) / 300.0, gy0 = (-z0 + 150.0) / 300.0;
    const double gx1 = (x1 + 150.0) / 300.0, gy1 = (-z1 + 150.0) / 300.0;
    int ix = (int)std::floor(gx0), iy = (int)std::floor(gy0);
    const int ex = (int)std::floor(gx1), ey = (int)std::floor(gy1);
    const double dx = gx1 - gx0, dy = gy1 - gy0;
    const int sx = dx > 0 ? 1 : (dx < 0 ? -1 : 0), sy = dy > 0 ? 1 : (dy < 0 ? -1 : 0);
    const double inf = 1e300;
    double tx = sx ? ((sx > 0 ? (ix + 1 - gx0) : (gx0 - ix)) / std::fabs(dx)) : inf;
    double ty = sy ? ((sy > 0 ? (iy + 1 - gy0) : (gy0 - iy)) / std::fabs(dy)) : inf;
    const double ddx = sx ? 1.0 / std::fabs(dx) : inf, ddy = sy ? 1.0 / std::fabs(dy) : inf;
    f(ix, iy);
    for (int n = std::abs(ex - ix) + std::abs(ey - iy) + 2; n > 0 && (ix != ex || iy != ey); n--)
    {
        const double eps = 1e-9;
        if ( sx && sy && std::fabs(tx - ty) <= eps )
        {
            f(ix + sx, iy);
            f(ix, iy + sy);
            ix += sx;
            iy += sy;
            tx += ddx;
            ty += ddy;
        }
        else if ( tx < ty )
        {
            ix += sx;
            tx += ddx;
        }
        else
        {
            iy += sy;
            ty += ddy;
        }
        f(ix, iy);
    }
}

}

#endif
