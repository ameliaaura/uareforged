// Force feedback and hot-unplug (src/inp_ff.h): a device unplugged while its effects run. The
// owner releases every effect bound to it (FF::ReleaseEffects) before SDL closes the handle, as
// src/joy_devices.cpp Close and src/winp.cpp JoyCloseDevice do; afterwards no effect call, update
// or destructor may reach the closed handle. Built against a stand-in SDL haptic header that
// counts any call on a closed handle.
//   c++ -std=c++14 -Wall -Itests/fake_sdl -Isrc tests/ff_release_test.cpp -o ff_release_test
#include <stdio.h>
#include "inp_ff.h"

namespace FakeHaptic { int calls = 0, staleCalls = 0, created = 0, destroyed = 0; }

using namespace Input::FF;

static int fails = 0;
#define CHECK(c) do { if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

struct Effects
{
    TankEngine tank; JetEngine jet; CopterEngine copter; RotationDamper damper; MiniGun mgun;
    MissileFire miss; GrenadeFire gren; BombFire bomb; Collision coll; Shake shake;
    FFEffect *all[10] = { &tank, &jet, &copter, &damper, &mgun, &miss, &gren, &bomb, &coll, &shake };
    void Bind(SDL_Haptic *h) { for (FFEffect *e : all) e->Bind(h); }
    void Play() { tank.Run(); tank.Update(9000, 120); jet.Run(); damper.Update(5000); coll.Update(1.0f, 0.5f, 0.5f); shake.Update(1.0f, 0.5f, 0.1f, 0.2f); mgun.Run(); }
    void PlayAll() { Play(); for (FFEffect *e : all) { e->Run(); e->Stop(); } }
};

int main()
{
    // unplug during rumble, released first: no call on the closed handle afterwards, destructors included
    {
        SDL_Haptic stick = { true, 1 };
        {
            Effects fx;
            fx.Bind(&stick);
            fx.Play();                                     // rumble running
            CHECK(FakeHaptic::staleCalls == 0);
            const int n = ReleaseEffects(fx.all, 10, &stick);
            CHECK(n == 10);
            CHECK(FakeHaptic::destroyed == FakeHaptic::created);
            SDL_HapticClose(&stick);                       // the device goes away
            fx.PlayAll();                                  // vehicle change, more effects
            for (FFEffect *e : fx.all)
                CHECK(!e->OK() && !e->Uses(&stick));
        }                                                  // mission exit: destructors
        CHECK(FakeHaptic::staleCalls == 0);
    }
    // another device's effects are left alone
    {
        SDL_Haptic pad = { true, 2 }, other = { true, 3 };
        Effects fx;
        fx.Bind(&pad);
        CHECK(ReleaseEffects(fx.all, 10, &other) == 0);
        CHECK(fx.tank.OK() && fx.tank.Uses(&pad));
        CHECK(ReleaseEffects(fx.all, 10, NULL) == 0);
        ReleaseEffects(fx.all, 10, &pad);
        SDL_HapticClose(&pad);
    }
    const int staleBefore = FakeHaptic::staleCalls;
    // the order this guards against (close first, as before): the stand-in sees the stale use
    {
        SDL_Haptic stick = { true, 4 };
        Effects fx;
        fx.Bind(&stick);
        fx.Play();
        SDL_HapticClose(&stick);
        fx.tank.Stop();
        CHECK(FakeHaptic::staleCalls > staleBefore);       // the harness does catch it
        ReleaseEffects(fx.all, 10, &stick);                // (cleanup; calls counted as stale too)
    }
    printf("ff_release_test: %d effect calls, %d failed checks\n", FakeHaptic::calls, fails);
    return fails ? 1 : 0;
}
