// The log file's size cap (src/log_cap.h, used by src/log.cpp for env/ypa_log.txt): lines go in while they fit with
// room for the line that says the cap was reached, that line comes once, and nothing comes after it.
//   c++ -std=c++14 -Wall -Isrc tests/log_cap_test.cpp -o log_cap_test
#include "log_cap.h"

#include <cstdio>
#include <string>

static int g_checks = 0, g_failed = 0;

static void Check(bool ok, const std::string &what)
{
    g_checks++;
    if ( !ok )
    {
        g_failed++;
        printf("FAIL: %s\n", what.c_str());
    }
}

int main()
{
    {
        LogCap c(1000, 100);
        size_t written = 0;
        int marks = 0, dropped = 0;
        for ( int i = 0; i < 100; i++ )
        {
            const size_t n = i == 40 ? 300 : 20;   // one long line in the middle
            switch ( c.Take(n) )
            {
            case LogCap::WRITE: c.Wrote(n); written += n; break;
            case LogCap::MARK: marks++; written += 100; break;
            case LogCap::DROP: dropped++; break;
            }
        }
        Check(marks == 1, "the line that says so comes once");
        Check(written <= 1000, "the file stays within the cap with that line in it (" + std::to_string(written) + ")");
        Check(c.full && c.Take(1) == LogCap::DROP, "sticky: after it nothing, not even a 1-byte line");
        Check(dropped == 59 && written == 40 * 20 + 100, "every line after the long one is dropped, short ones too (" + std::to_string(dropped) + ")");
    }
    {
        LogCap c(1000, 100);
        int writes = 0;
        while ( c.Take(10) == LogCap::WRITE )
        {
            c.Wrote(10);
            writes++;
        }
        Check(writes == 90 && c.used == 900, "short lines fill up to the cap less the room kept (" + std::to_string(writes) + ")");
    }
    {
        LogCap c(1000, 100);
        Check(c.Take(2000) == LogCap::MARK && c.used == 0, "a first line larger than the cap: only the line that says so");
    }
    printf("log_cap_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
