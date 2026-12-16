#include "game_clock.h"

#include <cstdlib>
#include <cstring>

namespace GameClock
{

uint32_t FrameTicks(State &st, uint32_t measured, Mode mode)
{
    if ( mode == MODE_1998 )
        return measured + 1;

    st.carry += (int64_t)measured * kTicksPerSecond;
    int64_t whole = st.carry >= 0 ? st.carry / kMeasuredPerSecond : 0;
    st.carry -= whole * kMeasuredPerSecond;

    if ( whole < 1 )
    {
        // Lend one tick; the following frames pay it back. Above ~1000 fps the
        // debt stops growing at kMaxDebt (the game then runs slightly fast, as
        // every frame still needs one tick).
        whole = 1;
        st.carry -= kMeasuredPerSecond;
        if ( st.carry < -kMaxDebt )
            st.carry = -kMaxDebt;
    }

    return (uint32_t)whole;
}

Mode CurrentMode()
{
    static int mode = -1;
    if ( mode < 0 )
    {
        const char *v = getenv("UA_GAME_CLOCK");
        mode = (v && !strcmp(v, "1998")) ? MODE_1998 : MODE_FIXED_RATE;
    }
    return (Mode)mode;
}

static State g_state;

uint32_t FrameTicks(uint32_t measured)
{
    return FrameTicks(g_state, measured, CurrentMode());
}

void Reset()
{
    g_state = State();
}

State Current()
{
    return g_state;
}

void Set(const State &st)
{
    g_state = st;
}

uint32_t DisplaySeconds(uint64_t ticks, uint32_t legacyDivisor, Mode mode)
{
    const uint64_t div = (mode == MODE_FIXED_RATE) ? kTicksPerSecond : (legacyDivisor ? legacyDivisor : kMeasuredPerSecond);
    return (uint32_t)(ticks / div);
}

uint32_t DisplaySeconds(uint64_t ticks, uint32_t legacyDivisor)
{
#ifdef __ANDROID__
    return DisplaySeconds(ticks, legacyDivisor, MODE_1998);   // Quest clock unchanged
#else
    return DisplaySeconds(ticks, legacyDivisor, CurrentMode());
#endif
}

}
