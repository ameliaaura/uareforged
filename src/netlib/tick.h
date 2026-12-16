#ifndef ZNDNET_TICK_H_INCLUDED
#define ZNDNET_TICK_H_INCLUDED

#include <chrono>
#include <cstdint>

namespace ZNDNet
{

// Milliseconds of a monotonic clock, 64 bits wide. The update, send and game threads all read it at the same time, so
// it keeps no state of its own: a wrap counter kept by the reader (as the 32-bit tick count needed) could be advanced by
// one thread while another still holds an older tick, which moved every later time 2^32 ms ahead at once and made every
// timeout due (a connection closed with no warning).
struct Tick64
{
    uint64_t GetTicks() const
    {
        return (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
                   std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    uint32_t GetSec() const
    {
        return (uint32_t)(GetTicks() / 1000);
    }
};

}

#endif
