#ifndef ZNDNET_ADDRSEQ_H_INCLUDED
#define ZNDNET_ADDRSEQ_H_INCLUDED

#include "netaddr.h"


namespace ZNDNet
{

struct AddrSeq
{
    NetAddr addr;
    uint32_t seq;

    AddrSeq()
    {
        seq = 0;
    }

    AddrSeq(const NetAddr &_addr, uint32_t _seq)
    {
        set(_addr, _seq);
    }

    void set(const NetAddr &_addr, uint32_t _seq)
    {
        addr = _addr;
        seq = _seq;
    }

    inline bool operator== (const AddrSeq& b)
    {
        return SameAddr(addr, b.addr) && seq == b.seq;
    };
};

}

#endif
