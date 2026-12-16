#ifndef UA_LOG_CAP_H
#define UA_LOG_CAP_H

// A log file's size cap for one run (src/log.cpp): lines go in while they fit with room kept for the one line that says
// the cap was reached; the first that does not fit gets that line instead, and nothing more goes in after it (sticky: no
// later shorter line either). No SDL, no files here (tests/log_cap_test.cpp).

#include <cstddef>

struct LogCap
{
    size_t max, room;
    size_t used = 0;
    bool full = false;

    LogCap(size_t max, size_t room) : max(max), room(room) {}

    enum Verdict { WRITE, MARK, DROP };
    // a line of n bytes: WRITE it (then Wrote), write the MARK line instead (once), or DROP it
    Verdict Take(size_t n)
    {
        if ( full )
            return DROP;
        if ( used + n + room <= max )
            return WRITE;
        full = true;
        return MARK;
    }
    void Wrote(size_t n) { used += n; }
};

#endif
