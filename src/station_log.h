#ifndef STATION_LOG_H_INCLUDED
#define STATION_LOG_H_INCLUDED

// Test aid UA_STATION_LOG=1 (test-hook builds only): the player's station, once per second of mission (energy,
// reload, flags, nearby enemies) and once per change of its energy by damage (source, path, amount), so a shared
// mission's host and the same mission in single player can be compared second by second. Lines start "[STATION]".

class NC_STACK_ypaworld;
class NC_STACK_ypabact;
struct bact_arg84;

namespace StationLog
{
#ifdef UA_TEST_HOOKS
// The damage path that is about to call ModifyEnergy (set by the caller, cleared by Hit)
extern const char *g_path;
extern float g_base, g_div;

void Frame(NC_STACK_ypaworld *yw);                                       // once per world update
void Hit(NC_STACK_ypaworld *yw, NC_STACK_ypabact *victim, const bact_arg84 *arg, int energyBefore);
inline void Path(const char *p, float base, float div) { g_path = p; g_base = base; g_div = div; }
#endif
}

#endif
