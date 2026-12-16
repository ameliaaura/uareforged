#ifndef ZNDNET_INPKT_H_INCLUDED
#define ZNDNET_INPKT_H_INCLUDED

#include <cstring>
#include <list>
#include <map>

#include "types.h"
#include "addrseq.h"
#include "utils.h"

namespace ZNDNet
{

struct InRawPktHdr
{
    uint8_t   flags;
    uint32_t  fsize;    //Full size
    uint32_t  offset;   //Offset
    uint32_t  seqid;
    uint8_t  *data;
    size_t    datasz;
    uint8_t   uchnl;
    uint64_t  token;    // PKT_FLAG_TOKEN: the sender's session token (as sent, in its byte order)

    InRawPktHdr()
    : flags(0), fsize(0), offset(0), seqid(0)
    , data(NULL), datasz(0), uchnl(PKT_CHNL_NOT_SET), token(0)
    {}

    bool Parse(uint8_t *_data, size_t len)
    {
        if (!_data || len < 1)
            return false; // No data

        flags = _data[HDR_OFF_FLAGS];

        if (flags & PKT_FLAG_SYSTEM)
        {
            if (flags & (~PKT_FLAG_MASK_SYSTEM)) // Only system flags must be setted
                return false;

            if (len < HDR_OFF_SYS_MINSZ)
                return false;

            data = &_data[HDR_OFF_SYS_DATA];
            datasz = len - HDR_OFF_SYS_DATA;
        }
        else
        {
            // Incorrect flags
            if ( (flags & (~PKT_FLAG_MASK_NORMAL)) )
                return false;

            // every header field is inside the packet before it is read (a 5-byte packet once read its channel byte
            // past the end)
            const size_t tk = (flags & PKT_FLAG_TOKEN) ? HDR_TOKEN_SZ : 0;
            const size_t minsz = ((flags & PKT_FLAG_PART) ? HDR_OFF_PART_MINSZ : HDR_OFF_MINSZ) + tk;
            if (len < minsz)
                return false;

            seqid  = readU32( &_data[HDR_OFF_SEQID] );
            uchnl  = _data[HDR_OFF_CHANNEL];
            token  = 0;
            if (tk)
                memcpy(&token, &_data[HDR_OFF_CHANNEL + 1], HDR_TOKEN_SZ);

            if (uchnl >= ZNDNET_USER_SCHNLS)
                uchnl = PKT_CHNL_NOT_SET;

            if (flags & PKT_FLAG_PART)
            {
                fsize  = readU32( &_data[HDR_OFF_PART_FSIZE + tk] );
                offset = readU32( &_data[HDR_OFF_PART_OFFSET + tk] );
                data   = &_data[HDR_OFF_PART_DATA + tk];
                datasz = len - HDR_OFF_PART_DATA - tk;
            }
            else
            {
                offset = 0;
                fsize  = len - HDR_OFF_DATA - tk;
                data   = &_data[HDR_OFF_DATA + tk];
                datasz = fsize;
            }

            if ( (uint64_t)offset + datasz > fsize )
                return false;
        }

        return true;
    }
};





// Raw input packets
struct InRawPkt
{
    NetAddr addr;
    uint8_t  *data;
    size_t    len;
    NetAddr   local;   // the local address it came to (no family: unknown; src/netlib/udpio.h)

    // Fill by parser
    InRawPktHdr hdr;

    // a datagram from `from` (the IPv4 socket's are converted from pkt->address: src/netlib/utils.h FromIPaddress)
    InRawPkt(const UDPpacket *pkt, const NetAddr &from)
    {
        if (pkt->len && pkt->data)
        {
            len = pkt->len;
            data = new uint8_t[len];
            memcpy(data, pkt->data, len);
            addr = from;
        }
        else
        {
            data = NULL;
            len = 0;
        }
    }

    ~InRawPkt()
    {
        if (data)
            delete[] data;
    }

    bool Parse()
    {
        if (!data)
            return false; // No data

        return hdr.Parse(data, len);
    }
};

typedef std::list<InRawPkt *> InRawList;





// Used for packets assembly. Every piece goes straight into the message's own buffer (its announced size, the size the
// pending limits count): a piece that came early is copied to its place and only its offset and size are kept, so an
// unfinished message never holds more than its announced size (a sender cannot make it hold its datagrams on top).
// Pieces of one message must agree with its first: the same full size, channel and delivery flags; a piece that
// overlaps one already waiting is dropped.
struct InPartedPkt
{
    AddrSeq   ipseq;
    uint64_t  timeout;
    size_t    nextOff;
    uint8_t  *data;
    size_t    len;
    uint8_t   flags;
    uint8_t   uchnl;
    uint8_t   retry;
    std::map<size_t, size_t> parts;   // pieces that came early: offset -> size (their bytes are in data already)

    InPartedPkt(const AddrSeq& _ipseq, size_t _len, uint8_t _flags, uint8_t _channel)
    {
        ipseq = _ipseq;
        timeout = 0;
        nextOff = 0;
        data = NULL;
        len = 0;
        flags = _flags;
        uchnl = _channel;
        retry = RETRY_GARANT;

        if (_len)
        {
            data = new uint8_t[_len];
            len = _len;
        }
    }

    ~InPartedPkt()
    {
        if (data)
            delete[] data;
    }

    // the piece belongs to this message as its first piece announced it
    bool Matches(const InRawPkt *pkt) const
    {
        const uint8_t kind = PKT_FLAG_GARANT | PKT_FLAG_ASYNC;
        return pkt->hdr.fsize == len && pkt->hdr.uchnl == uchnl && (pkt->hdr.flags & kind) == (flags & kind);
    }

    bool Feed(InRawPkt *pkt, uint64_t timestamp)
    {
        if (!pkt || !pkt->hdr.data || pkt->hdr.datasz <= 0 ||
            pkt->hdr.seqid != ipseq.seq || !Matches(pkt) ||
            pkt->hdr.offset < nextOff ||
            pkt->hdr.offset > len || (size_t)pkt->hdr.datasz > len - pkt->hdr.offset)
        {
            delete pkt;
            return false;
        }

        const size_t off = pkt->hdr.offset, sz = pkt->hdr.datasz;
        if (off == nextOff)
        {
            if (pkt->hdr.flags & PKT_FLAG_GARANT)
                timeout = timestamp + TIMEOUT_PENDING_GARANT; // For retry
            else
                timeout = timestamp + TIMEOUT_PENDING;

            memcpy(&data[off], pkt->hdr.data, sz);
            nextOff = off + sz;
            delete pkt;

            // the pieces that came early: the ones now behind are dropped, the next in line taken (their bytes are in place)
            std::map<size_t, size_t>::iterator it = parts.begin();
            while (it != parts.end() && it->first <= nextOff)
            {
                if (it->first == nextOff)
                    nextOff += it->second;
                it = parts.erase(it);
            }
        }
        else
        {
            // a part that is already waiting, one that overlaps a waiting part, or one too many, is dropped
            bool drop = parts.size() >= ZNDNET_MAX_PARTS;
            std::map<size_t, size_t>::iterator after = parts.lower_bound(off);
            if (!drop && after != parts.end() && after->first < off + sz)
                drop = true;
            if (!drop && after != parts.begin())
            {
                std::map<size_t, size_t>::iterator before = after;
                before--;
                if (before->first + before->second > off)
                    drop = true;
            }
            if (!drop)
            {
                // the message's first accepted part (whatever its offset) starts its deadline: a later part that came
                // first waits as long as the first one would (later in-order parts move the deadline on as before)
                if ( timeout == 0 )
                    timeout = timestamp + ((pkt->hdr.flags & PKT_FLAG_GARANT) ? TIMEOUT_PENDING_GARANT : TIMEOUT_PENDING);
                memcpy(&data[off], pkt->hdr.data, sz);
                parts[off] = sz;
            }
            delete pkt;
        }

        return nextOff >= len;
    }

    size_t RetryUpTo()
    {
        size_t tmp = parts.empty() ? len : std::min(len, parts.begin()->first);

        if (tmp > nextOff)
            return tmp;

        return 0;
    }
};

typedef std::list<InPartedPkt *> PartedList;






struct Pkt
{
    NetAddr addr;
    uint8_t  *_raw_data;
    size_t    _raw_len;

    uint8_t   flags;
    uint32_t  seqid;
    uint8_t  *data;
    size_t    datasz;

    uint8_t   uchnl;
    NetAddr   local;       // the local address a single datagram came to (none for an assembled message)

    NetUser  *user;

    Pkt(InRawPkt *pk, NetUser *usr)
    {
        addr = pk->addr;
        local = pk->local;
        _raw_data = pk->data;
        _raw_len = pk->len;
        flags = pk->hdr.flags;
        seqid = pk->hdr.seqid;
        data = pk->hdr.data;
        datasz = pk->hdr.datasz;
        user = usr;
        uchnl = pk->hdr.uchnl;

        //Detach data and delete
        pk->data = NULL;
        pk->len = 0;

        delete pk;
    }

    Pkt(InPartedPkt *pk, NetUser *usr)
    {
        addr = pk->ipseq.addr;
        _raw_data = pk->data;
        _raw_len = pk->len;
        flags = pk->flags;
        seqid = pk->ipseq.seq;
        data = pk->data;
        datasz = pk->len;
        user = usr;
        uchnl = pk->uchnl;

        //Detach data and delete
        pk->data = NULL;
        pk->len = 0;

        delete pk;
    }

    ~Pkt()
    {
        if (_raw_data)
            delete[] _raw_data;
    }
};


}

#endif
