// HD rotor blur cards (src/rotor_disc.h). No GL:
//   c++ -std=c++14 -Wall -Isrc tests/rotor_disc_test.cpp -o /tmp/rdt && /tmp/rdt
#include "rotor_disc.h"

#include <cstdio>

static int checks = 0, failures = 0;
#define CHECK(cond) do { checks++; if ( !(cond) ) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

int main()
{
    // every rotorcraft family's blur card, flying and firing models (same group names in both)
    const char *rotors[] = {"VP_HUBI1_rotor_disc", "VP_HUBI2_rotor_disc", "VP_HUBI3_rotor_disc", "VP_HUBI4_rotor_disc",
                            "VP_HUBI5_rotor_disc", "VP_KSATT_rotor_disc", "VP_WASP_rotor_disc", "vp_hubi2_ROTOR_DISC"};
    for (const char *g : rotors)
        CHECK(RotorDisc::IsRotorGroup(g));

    // not rotors: the gun flash on the same map, the hull, the satellite's emitter, near misses
    CHECK(!RotorDisc::IsRotorGroup("VP_HUBI2_flash"));
    CHECK(!RotorDisc::IsRotorGroup("VP_HUBI2__normal"));
    CHECK(!RotorDisc::IsRotorGroup("VP_SATT2_rotor_disc"));
    CHECK(!RotorDisc::IsRotorGroup("vp_satt2_rotor_disc"));
    CHECK(!RotorDisc::IsRotorGroup("VP_HUBI2_rotor_disc2"));
    CHECK(!RotorDisc::IsRotorGroup("rotor_disc"));
    CHECK(!RotorDisc::IsRotorGroup(""));
    CHECK(RotorDisc::IsRotorGroup("x_rotor_disc"));

    // strength: default unless a value in 0..1 is given
    CHECK(RotorDisc::ScaleFromEnv(NULL) == RotorDisc::kDefaultScale);
    CHECK(RotorDisc::ScaleFromEnv("") == RotorDisc::kDefaultScale);
    CHECK(RotorDisc::ScaleFromEnv("abc") == RotorDisc::kDefaultScale);
    CHECK(RotorDisc::ScaleFromEnv("-0.5") == RotorDisc::kDefaultScale);
    CHECK(RotorDisc::ScaleFromEnv("1.5") == RotorDisc::kDefaultScale);
    CHECK(RotorDisc::ScaleFromEnv("nan") == RotorDisc::kDefaultScale);
    CHECK(RotorDisc::ScaleFromEnv("1") == 1.0f);
    CHECK(RotorDisc::ScaleFromEnv("0") == 0.0f);
    CHECK(RotorDisc::ScaleFromEnv("0.25") == 0.25f);
    CHECK(RotorDisc::kDefaultScale > 0.0f && RotorDisc::kDefaultScale < 1.0f);

    std::printf("rotor_disc_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
