#ifndef UA_HOME_JOIN_H
#define UA_HOME_JOIN_H

#include <cstdint>

// A friend in the host's own home with the host's internet invite (src/coop_page.cpp Join, GuestPunchFrame).
// Most home routers do not pass traffic for the home's own outside address back in, so from inside the home the
// invite's outside address never answers and a reply code cannot help either. An internet invite of this version also
// holds the host's home-network address (src/invite_code.h sub-kinds 3 and 4); the guest's join may try it as well
// (src/netlib/joincand.h, the held address: not one packet goes there, and none is taken from there, until released).
// The one release point is the outside-address decision (Decision below), made once, from the STUN answer asked as soon
// as the join starts:
//   - SAME: this computer's outside address is the invite's (one home behind one router): released;
//   - OFFLINE: no STUN server answered at all (no internet here; the friends can only meet on a home network): released;
//   - ELSEWHERE: the outside address is known and differs, or an answer came without a usable address, or no answer
//     could even be asked for: never released. A home-network address alone says nothing: two homes often use the same
//     private numbers, so a match of this computer's own network with the invite's home address never releases it.
// A guest released this way never sees a reply code; the status line says where the game is looking, after a while what
// to check, and at the end that it was not found.
// No dependencies (tests/coop_status_test.cpp, tests/joincand_test.cpp).
namespace HomeJoin
{

const uint32_t kSlowMs = 8000;     // looking on the home network this long: the status line says what to check
const uint32_t kGiveUpMs = 30000;  // ... and this long: the join ends with that advice

// this computer's outside address (from the STUN answer) is the invite's outside IPv4 address
inline bool SameHome(bool stunOk, uint32_t stunIp, uint32_t codeIp)
{
    return stunOk && codeIp != 0 && stunIp == codeIp;
}

enum Place { SAME, OFFLINE, ELSEWHERE };

// where this computer is, seen from the invite: `answered` = a STUN server answered (any verdict but no answer),
// `ip` = the outside address learned from the answer (0 = none usable)
inline Place Where(bool answered, uint32_t ip, uint32_t codeIp)
{
    if ( !answered )
        return OFFLINE;
    return SameHome(ip != 0, ip, codeIp) ? SAME : ELSEWHERE;
}

// the guest's home decision for one join: made once, at the first STUN verdict; a later answer changes nothing
struct Decision
{
    uint32_t home = 0, codeIp = 0;
    bool decided = false;
    Place place = ELSEWHERE;

    void Begin(uint32_t homeAddr, uint32_t outsideIp)
    {
        *this = Decision();
        home = homeAddr;
        codeIp = outsideIp;
    }
    // the verdict: `answered` (a STUN server answered, or none could be asked: never offline then), `ip` the outside
    // address learned (0: none usable). True once, when the home-network address may be contacted from now on
    bool Verdict(bool answered, uint32_t ip)
    {
        if ( decided )
            return false;
        decided = true;
        place = Where(answered, ip, codeIp);
        return Release();
    }
    bool Release() const { return decided && home != 0 && (place == SAME || place == OFFLINE); }
};

enum Stage { LOOKING, SLOW, GIVE_UP };

// how the look on the home network stands `sinceMs` after it started
inline Stage StageAt(uint32_t sinceMs)
{
    return sinceMs >= kGiveUpMs ? GIVE_UP : sinceMs >= kSlowMs ? SLOW : LOOKING;
}

}

#endif
