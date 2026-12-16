// Dev aid (inert unless UA_GAME_INPUT is set): scripted keyboard and mouse input during a
// mission, pushed as real SDL events so it takes the normal path (scancode -> key, the
// player's bindings, mouse hit-testing). Synthetic OS input never reaches a hidden window,
// so this is how a hidden, silent run drives a tank or orders a squad unattended.
//
//   UA_GAME_INPUT=<frame>:<op>[:<a>[:<b>]],...      frames count from the mission's first frame
//     kd:<key> / ku:<key>   key down / up; <key> = SDL scancode name ("W", "Left Shift", "Up")
//     move:<x>:<y>          mouse to window position x,y
//     click:<x>:<y>         left click there (down now, up the next frame); rclick = right
//     rdown:<x>:<y> / rup:<x>:<y>  the right button pressed / let go there (held in between; test builds only)
//     ldown:<x>:<y> / lup:<x>:<y>  the left button pressed / let go there (a drag box; test builds only)
//     mapdown:<x>:<z> / mapup:<x>:<z>  the same at a world point on the open map (test builds only)
//     window:lost|gained|min|restore    the window loses / gets the focus, is minimised / restored (test builds only;
//                           a hidden window never has the focus to lose: IN BACKGROUND, src/background_mode.h)
//     mapclick:<wx>:<wz>    left click on world position wx,wz of the open map
//     mapmove:<wx>:<wz>     the mouse to that map position (no click)
//     mapclick:enemy        left click on the open map on the enemy unit nearest to the selected squad
//     mapmiddle:<wx>:<wz>   middle click there on the open map (a co-op ping)
//     squad:<n>             select the n-th squad of the host station (as clicking it does)
//     save / load           the in-mission menu's Save / Load (slot 0)
//     shot[:<name>]         a screenshot of this frame into UA_SHOT_DIR (from the second mission of a run: <name>_m<n>)
//     log                   one state line (unit, mouse, selected squad and its route)
//   UA_GAME_LOG_EVERY=<n>   the state line every n mission frames
#include "dev_input.h"

#include <SDL2/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

#include "yw.h"
#include "system/system.h"
#include "system/gfx.h"

Common::Point yw_DevMapPoint(NC_STACK_ypaworld *yw, float x, float z);
bool yw_DevMapOpen();
std::string yw_DevStateLine(NC_STACK_ypaworld *yw);
bool yw_DevSelectSquad(NC_STACK_ypaworld *yw, int n);
bool yw_DevNearestEnemy(NC_STACK_ypaworld *yw, float *x, float *z);

namespace DevInput
{
namespace
{
struct Step
{
    int frame;
    std::string op, a, b;
};

std::vector<Step> s_steps;
bool s_parsed = false;
int s_logEvery = 0;
int s_frame = 0;
int s_level = -1;
int s_mission = 0;   // missions seen (a shot's name carries it from the second on: chained levels keep every shot)
struct Up { int frame; int x, y; uint8_t button; };
std::vector<Up> s_ups;
std::string s_shot;
int s_state = -1;

void Parse()
{
    s_parsed = true;
    if ( const char *e = getenv("UA_GAME_LOG_EVERY") )
        s_logEvery = atoi(e);
    const char *v = getenv("UA_GAME_INPUT");
    if ( !v )
        return;
    std::string all(v);
    size_t at = 0;
    while ( at < all.size() )
    {
        size_t comma = all.find(',', at);
        std::string tok = all.substr(at, comma == std::string::npos ? std::string::npos : comma - at);
        std::vector<std::string> f;
        size_t p = 0;
        while ( true )
        {
            size_t c = tok.find(':', p);
            f.push_back(tok.substr(p, c == std::string::npos ? std::string::npos : c - p));
            if ( c == std::string::npos )
                break;
            p = c + 1;
        }
        if ( f.size() >= 2 )
            s_steps.push_back({atoi(f[0].c_str()), f[1], f.size() > 2 ? f[2] : "", f.size() > 3 ? f[3] : ""});
        if ( comma == std::string::npos )
            break;
        at = comma + 1;
    }
    printf("devinput: %d scripted steps\n", (int)s_steps.size());
}

uint32_t WindowId()
{
    SDL_Window *w = SDL_GL_GetCurrentWindow();
    return w ? SDL_GetWindowID(w) : 0;
}

void Key(const std::string &name, bool down)
{
    const SDL_Scancode sc = SDL_GetScancodeFromName(name.c_str());
    if ( sc == SDL_SCANCODE_UNKNOWN )
    {
        printf("devinput: frame %d unknown key \"%s\"\n", s_frame, name.c_str());
        return;
    }
    SDL_Event e;
    memset(&e, 0, sizeof(e));
    e.type = down ? SDL_KEYDOWN : SDL_KEYUP;
    e.key.windowID = WindowId();
    e.key.state = down ? SDL_PRESSED : SDL_RELEASED;
    e.key.keysym.scancode = sc;
    e.key.keysym.sym = SDL_GetKeyFromScancode(sc);
    SDL_PushEvent(&e);
    printf("devinput: frame %d key %s %s\n", s_frame, name.c_str(), down ? "down" : "up");
}

void Move(int x, int y)
{
    SDL_Event e;
    memset(&e, 0, sizeof(e));
    e.type = SDL_MOUSEMOTION;
    e.motion.windowID = WindowId();
    e.motion.x = x;
    e.motion.y = y;
    SDL_PushEvent(&e);
}

void Button(int x, int y, uint8_t button, bool down)
{
    SDL_Event e;
    memset(&e, 0, sizeof(e));
    e.type = down ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
    e.button.windowID = WindowId();
    e.button.button = button;
    e.button.state = down ? SDL_PRESSED : SDL_RELEASED;
    e.button.clicks = 1;
    e.button.x = x;
    e.button.y = y;
    SDL_PushEvent(&e);
}

// logical (game resolution) -> window position, the inverse of the click path's scaling
Common::Point LogicalToWindow(Common::Point l)
{
    const Common::Point ws = System::GetWindowSize(), ds = System::GetResolution();
    const Common::Point d0 = GFX::GFXEngine::Instance.ConvertPosTo2DStuff(System::WindowToDrawable(Common::Point(0, 0)));
    const Common::Point d1 = GFX::GFXEngine::Instance.ConvertPosTo2DStuff(System::WindowToDrawable(ws));
    if ( d1.x == d0.x || d1.y == d0.y )
        return l;
    (void)ds;
    return Common::Point((l.x - d0.x) * ws.x / (d1.x - d0.x), (l.y - d0.y) * ws.y / (d1.y - d0.y));
}
}

void AfterProcess(NC_STACK_ypaworld *yw)
{
    if ( s_state >= 0 && yw->GetLevelInfo().State == TLevelInfo::STATE_PLAYING )
        yw->GetLevelInfo().State = s_state;
    s_state = -1;
}

std::string PendingShot()
{
    std::string s;
    s.swap(s_shot);
    return s;
}

void GameplayFrame(NC_STACK_ypaworld *yw)
{
    if ( !s_parsed )
        Parse();
    if ( s_steps.empty() && s_logEvery <= 0 )
        return;

    const int level = yw->GetLevelInfo().LevelID;
    if ( level != s_level )
    {
        s_level = level;
        s_frame = 0;
        s_mission++;
        s_ups.clear();
    }
    s_frame++;

    for (size_t i = 0; i < s_ups.size(); )
    {
        if ( s_ups[i].frame == s_frame )
        {
            Button(s_ups[i].x, s_ups[i].y, s_ups[i].button, false);
            s_ups.erase(s_ups.begin() + i);
        }
        else
            i++;
    }

    for (const Step &s : s_steps)
    {
        if ( s.frame != s_frame )
            continue;
        if ( s.op == "kd" || s.op == "ku" )
            Key(s.a, s.op == "kd");
        else if ( s.op == "move" )
            Move(atoi(s.a.c_str()), atoi(s.b.c_str()));
        else if ( s.op == "mapmove" )
        {
            const Common::Point w = LogicalToWindow(yw_DevMapPoint(yw, atof(s.a.c_str()), atof(s.b.c_str())));
            Move(w.x, w.y);
            printf("devinput: frame %d mouse to map %s,%s = window %d,%d\n", s_frame, s.a.c_str(), s.b.c_str(), w.x, w.y);
        }
        else if ( s.op == "click" || s.op == "rclick" || s.op == "mapclick" || s.op == "mapmiddle" )
        {
            Common::Point w(atoi(s.a.c_str()), atoi(s.b.c_str()));
            if ( s.op == "mapclick" || s.op == "mapmiddle" )
            {
                float wx = atof(s.a.c_str()), wz = atof(s.b.c_str());
                if ( s.a == "enemy" && !yw_DevNearestEnemy(yw, &wx, &wz) )
                    printf("devinput: frame %d no enemy found\n", s_frame);
                if ( s.a == "enemy" )
                    printf("devinput: frame %d nearest enemy at %.0f,%.0f\n", s_frame, wx, wz);
                const Common::Point l = yw_DevMapPoint(yw, wx, wz);
                w = LogicalToWindow(l);
                printf("devinput: frame %d map %s -> logical %d,%d -> window %d,%d (map %s)\n", s_frame,
                       (s.a + "," + s.b).c_str(), l.x, l.y, w.x, w.y, yw_DevMapOpen() ? "open" : "CLOSED");
            }
            const uint8_t btn = s.op == "rclick" ? SDL_BUTTON_RIGHT : s.op == "mapmiddle" ? SDL_BUTTON_MIDDLE : SDL_BUTTON_LEFT;
            Move(w.x, w.y);
            Button(w.x, w.y, btn, true);
            s_ups.push_back({s_frame + 1, w.x, w.y, btn});
            printf("devinput: frame %d %s at window %d,%d\n", s_frame, s.op.c_str(), w.x, w.y);
        }
#ifdef UA_TEST_HOOKS
        else if ( s.op == "window" )
        {
            const int ev = s.a == "lost" ? SDL_WINDOWEVENT_FOCUS_LOST : s.a == "gained" ? SDL_WINDOWEVENT_FOCUS_GAINED
                         : s.a == "min" ? SDL_WINDOWEVENT_MINIMIZED : s.a == "restore" ? SDL_WINDOWEVENT_RESTORED : -1;
            if ( ev >= 0 )
            {
                SDL_Event e;
                memset(&e, 0, sizeof(e));
                e.type = SDL_WINDOWEVENT;
                e.window.windowID = WindowId();
                e.window.event = (Uint8)ev;
                SDL_PushEvent(&e);
            }
            printf("devinput: frame %d window %s\n", s_frame, s.a.c_str());
        }
        else if ( s.op == "rdown" || s.op == "rup" )
        {
            const int x = atoi(s.a.c_str()), y = atoi(s.b.c_str());
            Move(x, y);
            Button(x, y, SDL_BUTTON_RIGHT, s.op == "rdown");
            printf("devinput: frame %d right button %s at window %d,%d\n", s_frame, s.op == "rdown" ? "down" : "up", x, y);
        }
        else if ( s.op == "mapdown" || s.op == "mapup" )
        {
            // the left button pressed / let go at a world point on the open map (a drag box: mapdown, mapmove, mapup)
            const Common::Point w = LogicalToWindow(yw_DevMapPoint(yw, atof(s.a.c_str()), atof(s.b.c_str())));
            Move(w.x, w.y);
            Button(w.x, w.y, SDL_BUTTON_LEFT, s.op == "mapdown");
            printf("devinput: frame %d left button %s at map %s,%s = window %d,%d\n", s_frame, s.op == "mapdown" ? "down" : "up",
                   s.a.c_str(), s.b.c_str(), w.x, w.y);
        }
        else if ( s.op == "ldown" || s.op == "lup" )
        {
            // a held left button (a drag box on the map: ldown, moves, lup)
            const int x = atoi(s.a.c_str()), y = atoi(s.b.c_str());
            Move(x, y);
            Button(x, y, SDL_BUTTON_LEFT, s.op == "ldown");
            printf("devinput: frame %d left button %s at window %d,%d\n", s_frame, s.op == "ldown" ? "down" : "up", x, y);
        }
#endif
        else if ( s.op == "squad" )
            printf("devinput: frame %d squad %s %s\n", s_frame, s.a.c_str(),
                   yw_DevSelectSquad(yw, atoi(s.a.c_str())) ? "selected" : "NOT FOUND");
        else if ( s.op == "save" || s.op == "load" )
        {
            // the mission save / load of the in-mission menu: the engine's own level states, set after this
            // frame's Process() (AfterProcess), which would otherwise reset them
            s_state = s.op == "save" ? TLevelInfo::STATE_SAVE : TLevelInfo::STATE_LOAD;
            printf("devinput: frame %d %s the mission (save slot 0)\n", s_frame, s.op == "save" ? "saving" : "loading");
        }
        else if ( s.op == "shot" )
            s_shot = (s.a.empty() ? "game_" + std::to_string(s_frame) : s.a) +
                     (s_mission > 1 ? "_m" + std::to_string(s_mission) : std::string());
        else if ( s.op == "log" )
            printf("devinput: frame %d %s\n", s_frame, yw_DevStateLine(yw).c_str());
        else
            printf("devinput: frame %d unknown op %s\n", s_frame, s.op.c_str());
    }

    if ( s_logEvery > 0 && s_frame % s_logEvery == 0 )
        printf("devinput: frame %d %s\n", s_frame, yw_DevStateLine(yw).c_str());
    fflush(stdout);
}
}
