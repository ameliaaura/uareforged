// HD rotor and propeller blur cards (src/rotor_disc.h). No GL:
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

    // propeller planes: the prop blur card is the "<model>_plume" group (Hetzel = FLUG2; FLUG1; TFLUG, two props)
    const char *props[] = {"VP_FLUG2_plume", "VP_FLUG1_plume", "VP_TFLUG_plume", "vp_flug2_PLUME"};
    for (const char *g : props)
    {
        CHECK(RotorDisc::IsPropDiscGroup(g));
        CHECK(RotorDisc::IsRotorGroup(g));
    }
    // not prop discs: the planes' gun flash and hull, the jets' and rockets' exhaust plumes, the airship's mixed
    // plume group, near misses
    const char *notProps[] = {"VP_FLUG2_flash", "VP_FLUG2", "VP_FLUG1_flash", "VP_TFLUG_flash", "VP_TFLUG_wait",
                              "VP_MIG_plume", "VP_JET1_plume", "VP_ZEPPL_plume", "VP_GLID1_plume", "VP_TSERP_plume",
                              "VP_FLUG2_plume2", "X_VP_FLUG2_plume", "VP_FLUG2_", "_plume", "plume"};
    for (const char *g : notProps)
    {
        CHECK(!RotorDisc::IsPropDiscGroup(g));
        CHECK(!RotorDisc::IsRotorGroup(g));
    }
    // pack 0.8.2: the prop cards are "<model>_rotor_disc" groups on their own turning material (ZEPPL included);
    // ZEPPL's "_plume" keeps only its crossed effect cards (still glows)
    const char *props082[] = {"VP_FLUG2_rotor_disc", "VP_FLUG1_rotor_disc", "VP_TFLUG_rotor_disc", "VP_ZEPPL_rotor_disc"};
    for (const char *g : props082)
    {
        CHECK(RotorDisc::IsRotorGroup(g));
        CHECK(!RotorDisc::IsPropDiscGroup(g));
    }
    CHECK(!RotorDisc::IsRotorGroup("VP_ZEPPL_plume"));

    // both pack generations, every group of the flying and firing models as exported (0.8.1 / 0.8.2):
    // exactly the prop cards are blur cards, the gun flash and the hull are not
    struct Model { const char *groups[4]; int blur; };
    const Model packs[] = {
        {{"VP_FLUG2", "VP_FLUG2_plume", NULL, NULL}, 1},                    // VP_FLUG2.obj 0.8.1
        {{"VP_FLUG2", "VP_FLUG2_flash", "VP_FLUG2_plume", NULL}, 1},        // VPfFLUG2.obj 0.8.1
        {{"VP_FLUG2", "VP_FLUG2_rotor_disc", NULL, NULL}, 1},               // VP_FLUG2.obj 0.8.2
        {{"VP_FLUG2", "VP_FLUG2_flash", "VP_FLUG2_rotor_disc", NULL}, 1},   // VPfFLUG2.obj 0.8.2
        {{"VP_FLUG1", "VP_FLUG1_flash", "VP_FLUG1_plume", NULL}, 1},        // VPfFLUG1.obj 0.8.1
        {{"VP_FLUG1", "VP_FLUG1_flash", "VP_FLUG1_rotor_disc", NULL}, 1},   // VPfFLUG1.obj 0.8.2
        {{"VP_TFLUG", "VP_TFLUG_flash", "VP_TFLUG_plume", NULL}, 1},        // VPfTFLUG.obj 0.8.1
        {{"VP_TFLUG", "VP_TFLUG_flash", "VP_TFLUG_rotor_disc", NULL}, 1},   // VPfTFLUG.obj 0.8.2
        {{"VP_TFLUG_wait", NULL, NULL, NULL}, 0},                           // VPwTFLUG.obj (both)
        {{"VP_ZEPPL", "VP_ZEPPL_plume", NULL, NULL}, 0},                    // VP_ZEPPL.obj 0.8.1 (glows, as before)
        {{"VP_ZEPPL", "VP_ZEPPL_rotor_disc", "VP_ZEPPL_plume", NULL}, 1},   // VP_ZEPPL.obj 0.8.2
    };
    for (const Model &m : packs)
    {
        int n = 0;
        for (const char *g : m.groups)
            if (g && RotorDisc::IsRotorGroup(g))
                n++;
        CHECK(n == m.blur);
    }

    CHECK(RotorDisc::EqualsNoCase("Vp_Flug2_Plume", "vp_flug2_plume"));
    CHECK(!RotorDisc::EqualsNoCase("vp_flug2_plume", "p_flug2_plume"));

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
