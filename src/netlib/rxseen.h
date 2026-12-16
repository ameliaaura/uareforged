#ifndef ZNDNET_RXSEEN_H_INCLUDED
#define ZNDNET_RXSEEN_H_INCLUDED

#include <cstdint>
#include <vector>

namespace ZNDNet
{

// The guaranteed messages one connection has already taken, by transport sequence number. A sender sends a guaranteed
// message again when its receipt is lost (up to RETRY_GARANT times, TIMEOUT_GARANT apart); the receiver acknowledges
// every copy but hands only the first to the game. A sliding window of kBits sequence numbers below the highest one
// seen (one bit each, 4 KiB, kept only while the connection has taken something): a sender uses far fewer numbers
// than that within its resend window. A number older than the window counts as taken (only a resend can be that late).
// The first number taken sets the window, so a new connection starts clean (Reset when one is made).
struct RecvSeen
{
    enum : uint32_t { kBits = 32768 };

    void Reset()
    {
        any = false;
        top = 0;
        std::vector<uint64_t>().swap(bits);
    }

    // true: the first time this number is seen (it is recorded); false: already taken (or too old)
    bool Take(uint32_t seq)
    {
        if ( !any )
        {
            bits.assign(kBits / 64, 0);
            any = true;
            top = seq;
            Set(seq);
            return true;
        }
        const int32_t d = (int32_t)(seq - top);
        if ( d > 0 )
        {
            if ( (uint32_t)d >= kBits )
                bits.assign(kBits / 64, 0);
            else
                for (uint32_t s = top + 1; s != seq; s++)
                    Clear(s);
            top = seq;
            Set(seq);
            return true;
        }
        if ( (uint32_t)(-(int64_t)d) >= kBits )
            return false;
        if ( Has(seq) )
            return false;
        Set(seq);
        return true;
    }

private:
    bool any = false;
    uint32_t top = 0;
    std::vector<uint64_t> bits;

    void Set(uint32_t s) { bits[(s % kBits) / 64] |= 1ULL << (s % 64); }
    void Clear(uint32_t s) { bits[(s % kBits) / 64] &= ~(1ULL << (s % 64)); }
    bool Has(uint32_t s) const { return (bits[(s % kBits) / 64] >> (s % 64)) & 1; }
};

}

#endif
