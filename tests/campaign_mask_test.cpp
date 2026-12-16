#include "campaign_mask.h"
#include <cstdio>
#include <cstdlib>
#include <climits>

static void check(bool ok) { if (!ok) std::abort(); }

int main()
{
    using namespace CampaignUI;
    check(MaskCoordinate(640,640,640) == -1);
    check(MaskCoordinate(480,480,480) == -1);
    check(MaskCoordinate(-1,640,320) == -1);
    check(MaskCoordinate(0,0,640) == -1);
    check(MaskCoordinate(0,10,0) == -1);
    check(MaskCoordinate(INT_MAX-1,INT_MAX,1920) == 1919);
    for ( int size : {480,640,1080,1920,3440} )
        for ( int x = 0; x < size; ++x )
            check(MaskCoordinate(x,size,640) == x*640/size);

    // Check every ID against brute force, including padding, concavities,
    // disconnected islands, single-pixel regions and screen borders.
    constexpr int w = 23, h = 19, pitch = 31;
    uint8_t ids[h*pitch] = {};
    for ( int y = 0; y < h; ++y )
        for ( int x = 0; x < pitch; ++x )
            ids[y*pitch+x] = x >= w ? 7 : (x<6 || y<5 || y>15) ? 2 : (x<16 ? 4 : 9);
    ids[11*pitch+9] = 2;
    ids[3*pitch+17] = 255;
    auto a = Locate(ids,w,h,pitch);
    check(a[0].radius == 0 && a[7].radius == 0 && a[255].radius == 1);
    for ( int y=0; y<h; ++y )
        for ( int x=0; x<w; ++x )
        {
            const int i = ids[y*pitch+x];
            check(ids[a[i].y*pitch+a[i].x] == i);
            int r = std::min({x+1,w-x,y+1,h-y});
            for ( int v=0; v<h; ++v )
                for ( int u=0; u<w; ++u )
                    if ( ids[v*pitch+u] != i )
                        r = std::min(r,std::max(std::abs(x-u),std::abs(y-v)));
            check(a[i].radius >= r);
            if ( x == a[i].x && y == a[i].y ) check(a[i].radius == r);
        }

    // The single-player view under a long tip: moved down by the tip and a
    // row shorter above the button row. Clicks follow the drawn picture.
    {
        const int x0 = 0, y0 = 58, w = 640, h = 480-58-14, mw = 640, mh = 480;
        int mx = 0, my = 0;
        check(!MaskAt(320,y0-1,x0,y0,w,h,mw,mh,&mx,&my));           // in the tip above the picture
        check(MaskAt(320,y0,x0,y0,w,h,mw,mh,&mx,&my) && my == 0);    // the picture's top row
        check(MaskAt(639,y0+h-1,x0,y0,w,h,mw,mh,&mx,&my) && mx == 639 && my == (h-1)*mh/h && my >= mh-2);
        check(!MaskAt(320,y0+h,x0,y0,w,h,mw,mh,&mx,&my));           // the button row picks nothing
        check(!MaskAt(640,y0+5,x0,y0,w,h,mw,mh,&mx,&my));            // right edge excluded
        check(!MaskAt(-1,y0+5,x0,y0,w,h,mw,mh,&mx,&my));
        for ( int sy = y0; sy < y0+h; ++sy )
        {
            check(MaskAt(10,sy,x0,y0,w,h,mw,mh,&mx,&my));
            check(my == (sy-y0)*mh/h && my < mh);                    // the whole mask, squashed in order
        }
        // the unshifted view (the 1998 look) is the old full-screen rule
        for ( int sy : {0,1,239,479} )
            check(MaskAt(5,sy,0,0,640,480,mw,mh,&mx,&my) && mx == 5 && my == sy);
    }

    // Map picking and the pointer's presence. A desktop mouse outside the
    // window or in a bar of a boxed menu picks nothing. A VR laser picks
    // whatever the window and the system cursor did before.
    {
        PointerPresence p;
        check(p.inside && MapPickAllowed(-1, p.inside));
        check(!MapPickAllowed(1018, p.inside));                // a button has the pointer
        p.WindowLeft();
        check(!p.inside && !MapPickAllowed(-1, p.inside));     // the mouse left the window
        p.MouseMoved(true);
        check(!p.inside);                                      // in a bar of a boxed menu
        p.MouseMoved(false);
        check(p.inside);
        p.WindowLeft();                                        // focus lost (an app switch)
        p.FocusGained(false);
        check(!p.inside);                                      // focus back, the system cursor elsewhere
        p.LaserAimed();
        check(p.inside && MapPickAllowed(-1, p.inside));       // the headset laser still picks
        p.WindowLeft();
        p.LaserAimed();
        check(p.inside);                                       // every laser frame counts again
        p.MouseMoved(true);
        check(!p.inside);                                      // the desktop mouse takes over
        p.FocusGained(true);
        check(p.inside);
        p.WindowLeft();
        p.WindowEntered();
        check(p.inside);
    }
    std::puts("Campaign mask bounds, scaling and mission markers passed");
}
