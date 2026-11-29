// Test stand-in for SDL's haptic header (tests/ff_release_test.cpp): the types and constants
// src/inp_ff.h uses, and haptic calls that record what they were given and flag any use of a
// handle after SDL_HapticClose. Not SDL; only what the test needs.
#ifndef FAKE_SDL_HAPTIC_H
#define FAKE_SDL_HAPTIC_H
#include <stdint.h>
#include <string.h>
typedef uint8_t Uint8; typedef uint16_t Uint16; typedef int16_t Sint16; typedef uint32_t Uint32; typedef int32_t Sint32;
typedef enum { SDL_FALSE = 0, SDL_TRUE = 1 } SDL_bool;
#define SDL_memset memset
#define SDL_HAPTIC_SINE (1u<<1)
#define SDL_HAPTIC_SQUARE (1u<<2)
#define SDL_HAPTIC_RAMP (1u<<6)
#define SDL_HAPTIC_DAMPER (1u<<8)
#define SDL_HAPTIC_POLAR 0
#define SDL_HAPTIC_CARTESIAN 1
#define SDL_HAPTIC_INFINITY 4294967295U
struct SDL_Haptic { bool open; int id; };
typedef struct { Uint8 type; Sint32 dir[3]; } SDL_HapticDirection;
typedef struct { Uint16 type; SDL_HapticDirection direction; Uint32 length; Uint16 delay; Uint16 button; Uint16 interval;
                 Uint16 period; Sint16 magnitude; Sint16 offset; Uint16 phase;
                 Uint16 attack_length; Uint16 attack_level; Uint16 fade_length; Uint16 fade_level; } SDL_HapticPeriodic;
typedef struct { Uint16 type; SDL_HapticDirection direction; Uint32 length; Uint16 delay; Uint16 button; Uint16 interval;
                 Uint16 right_sat[3]; Uint16 left_sat[3]; Sint16 right_coeff[3]; Sint16 left_coeff[3]; Uint16 deadband[3]; Sint16 center[3]; } SDL_HapticCondition;
typedef struct { Uint16 type; SDL_HapticDirection direction; Uint32 length; Uint16 delay; Uint16 button; Uint16 interval;
                 Sint16 start; Sint16 end; Uint16 attack_length; Uint16 attack_level; Uint16 fade_length; Uint16 fade_level; } SDL_HapticRamp;
typedef union { Uint16 type; SDL_HapticPeriodic periodic; SDL_HapticCondition condition; SDL_HapticRamp ramp; } SDL_HapticEffect;

namespace FakeHaptic { extern int calls, staleCalls, created, destroyed; }
static inline void FakeUse(SDL_Haptic *h) { FakeHaptic::calls++; if ( !h || !h->open ) FakeHaptic::staleCalls++; }
static inline SDL_bool SDL_HapticEffectSupported(SDL_Haptic *h, SDL_HapticEffect *) { FakeUse(h); return SDL_TRUE; }
static inline int SDL_HapticNewEffect(SDL_Haptic *h, SDL_HapticEffect *) { FakeUse(h); return FakeHaptic::created++; }
static inline int SDL_HapticDestroyEffect(SDL_Haptic *h, int) { FakeUse(h); FakeHaptic::destroyed++; return 0; }
static inline int SDL_HapticRunEffect(SDL_Haptic *h, int, Uint32) { FakeUse(h); return 0; }
static inline int SDL_HapticStopEffect(SDL_Haptic *h, int) { FakeUse(h); return 0; }
static inline int SDL_HapticUpdateEffect(SDL_Haptic *h, int, SDL_HapticEffect *) { FakeUse(h); return 0; }
static inline void SDL_HapticClose(SDL_Haptic *h) { if ( h ) h->open = false; }
#endif
