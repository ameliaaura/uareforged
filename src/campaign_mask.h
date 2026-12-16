#ifndef UA_CAMPAIGN_MASK_H
#define UA_CAMPAIGN_MASK_H

#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

namespace CampaignUI
{
// The right and bottom of the screen are exclusive. A pointer outside the
// viewport must not wrap to the next row or select a border mission.
inline int MaskCoordinate(int p, int screen, int mask)
{
    return p >= 0 && p < screen && mask > 0 ? int(int64_t(p) * mask / screen) : -1;
}

// Whether the shell pointer is over the picture, for map picking. The mouse
// and the window events decide it on the desktop. A VR laser moves the
// pointer itself and is always aimed at the picture it is drawn into, so it
// counts as inside whatever the window's focus or the system cursor do.
struct PointerPresence
{
    bool inside = true;
    void WindowLeft() { inside = false; }          // leave or focus lost
    void WindowEntered() { inside = true; }
    void FocusGained(bool cursorOver) { inside = cursorOver; }
    void MouseMoved(bool inBar) { inside = !inBar; }
    void LaserAimed() { inside = true; }
};

// A map region may be picked when no button has the pointer and it is inside.
inline bool MapPickAllowed(int selectedButton, bool inside)
{
    return selectedButton == -1 && inside;
}

// The mask pixel under a screen point of the map picture drawn at x0, y0, w x h (the single-player
// view moves down and shrinks under a long tip and above the button row); false outside it.
inline bool MaskAt(int sx, int sy, int x0, int y0, int w, int h, int mw, int mh, int *mx, int *my)
{
    *mx = MaskCoordinate(sx-x0, w, mw);
    *my = MaskCoordinate(sy-y0, h, mh);
    return *mx >= 0 && *my >= 0;
}

struct Anchor
{
    int x = 0, y = 0, radius = 0;
};
using Anchors = std::array<Anchor, 256>;

// A region can curve round another one, or have islands. Its average point
// may be on another mission. Find the point farthest from another ID or the
// edge of the map, using two linear passes of a square distance transform.
inline Anchors Locate(const uint8_t *ids, int w, int h, int pitch)
{
    Anchors out{};
    if ( !ids || w <= 0 || h <= 0 || pitch < w ) return out;
    std::vector<int> d(size_t(w)*h, 1);
    for ( int pass = 0; pass < 2; ++pass )
    {
        const int step = pass ? -1 : 1;
        for ( int row = 0; row < h; ++row )
        {
            const int y = pass ? h-1-row : row;
            const auto *p = ids + size_t(y)*pitch;
            for ( int col = 0; col < w; ++col )
            {
                const int x = pass ? w-1-col : col;
                const uint8_t id = p[x];
                if ( !id ) continue;
                int &value = d[size_t(y)*w + x];
                if ( x && y && x+1 < w && y+1 < h )
                {
                    auto neighbour = [&](int dx, int dy) {
                        return p[x+dx+dy*pitch] == id ? d[size_t(y+dy)*w + x+dx] : 0;
                    };
                    const int r = 1 + std::min({neighbour(-step,0), neighbour(-1,-step),
                                               neighbour(0,-step), neighbour(1,-step)});
                    value = pass ? std::min(r,value) : r;
                }
                if ( pass && value > out[id].radius ) out[id] = {x,y,value};
            }
        }
    }
    return out;
}
}
#endif
