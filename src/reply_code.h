#ifndef UA_REPLY_CODE_H
#define UA_REPLY_CODE_H

#include <cstdint>
#include <string>

#include "invite_code.h"
#include "netlib/netsecure.h"

// Co-op reply codes: joining a host over the internet without router setup (src/netlib/punch.h). The friend's game
// learns its own outside address and port (public STUN servers, src/netlib/stun.h) and shows them as a reply code; the
// friend sends it back to the host by chat, and the host pastes it. Nothing is looked up anywhere: the code carries the
// friend's outside IPv4 address and UDP port, and a tag made with the host's join key (from the host's invite code), so
// the host's game takes only a reply code made for its own current invite code and refuses one made for an earlier
// game, a stranger's or a typo. The tag is not encryption and the address in the code is not secret (the host sees the
// friend's address as soon as they play anyway); the code carries no key, so it may be logged by its address only.
//
// Format, reply version 1: 80 bits, 16 symbols of the invite code's alphabet (src/invite_code.h), shown in groups of
// four: XXXX-XXXX-XXXX-XXXX (19 characters).
//     bits 79..78   0: the invite code framing's reserved version, so the invite code box of this and earlier games
//                   reads a reply code as a valid code of an unknown kind (never as an address), and this game can tell
//                   the player it went into the wrong box
//     bits 77..75   the reply code's version (1; 0 and 4..7 reserved: a reply code of another version says so)
//     bits 74..43   the friend's outside IPv4 address
//     bits 42..27   its UDP port
//     bits 26..10   the tag (17 bits): SipHash-2-4 keyed with the join key of the bits before it
//     bits  9..0    CRC-10 over every bit before it, exactly as in the invite code (same polynomial and start)
// A slip (a symbol wrong, two neighbours swapped, one dropped or added) is caught by the checksum or the length; a code
// for another invite code is caught by the tag (1 in 131072 passes by chance, and then names an address the host's game
// sends at most a few small datagrams to: src/netlib/punch.h).
namespace ReplyCode
{

enum : int
{
    kFrame = 0,          // the invite framing's version field
    kVersion = 1,
    kSymbols = 16,
    kVersion6 = 2, kVersionBoth = 3,
    kSymbols6 = 36, kSymbolsBoth = 45,
    kTagBits = 17,
};

enum Result
{
    OK = 0,
    BAD,          // a typo: the checksum, the length, or a character that is no symbol
    NEWER,        // a reply code of another version
    INVITE,       // a valid invite code (the host's own, most likely), not a reply code
    OTHER_GAME,   // a valid reply code made for another invite code (another hosted game's key)
    NO_ADDRESS,   // a valid reply code whose address cannot be a friend's outside address
};

// the 17-bit tag of an address and port under a join key (40 bits)
inline uint32_t Tag(uint64_t joinKey, uint32_t ip, uint16_t port)
{
    uint8_t key[16] = {'U', 'A', 'r', 'e', 'p', 'l', 'y', '1', 0, 0, 0, 0, 0, 0, 0, 0};
    for ( int i = 0; i < 5; i++ )
        key[8 + i] = (uint8_t)(joinKey >> (8 * i));
    const uint8_t in[7] = {(uint8_t)kVersion, (uint8_t)(ip >> 24), (uint8_t)(ip >> 16), (uint8_t)(ip >> 8), (uint8_t)ip,
                           (uint8_t)(port >> 8), (uint8_t)port};
    return (uint32_t)(ZNDNet::Secure::SipHash24(key, in, sizeof(in)) & ((1u << kTagBits) - 1));
}

// The outside address a friend's reply code may hold: usable (src/invite_code.h UsableAddress) and outside the home
// (ZNDNet::Secure::HomeSource: never loopback, a private range or link-local; a STUN server never sees those). Test
// builds that stand two computers in on one (loopback counted as outside) pass `loopbackOk`.
inline bool OutsideAddress(uint32_t ip, uint16_t port, bool loopbackOk = false)
{
    if ( !InviteCode::UsableAddress(ip, port) )
        return false;
    if ( loopbackOk && (ip >> 24) == 127 )
        return true;
    return !ZNDNet::Secure::HomeSource(ip);
}

// the reply code of an outside address and port for the host whose invite code holds `joinKey`; "" when the address
// cannot be one (OutsideAddress)
inline std::string Encode(uint32_t ip, uint16_t port, uint64_t joinKey, bool loopbackOk = false)
{
    if ( !OutsideAddress(ip, port, loopbackOk) )
        return std::string();
    // the 70 bits before the checksum: hi = bits 69..64, lo = bits 63..0
    const uint64_t tag = Tag(joinKey & InviteCode::kKeyMask, ip, port);
    const uint64_t hi = (uint64_t)kFrame << 4 | (uint64_t)kVersion << 1 | (uint64_t)(ip >> 31);
    const uint64_t lo = (uint64_t)(ip & 0x7FFFFFFF) << 33 | (uint64_t)port << 17 | tag;
    uint32_t crc = InviteCode::Crc10(hi, 6);
    crc = InviteCode::Crc10(lo, 64, crc);
    // shifted left by ten for the checksum: 80 bits
    const uint64_t h = hi << 10 | lo >> 54;
    const uint64_t l = lo << 10 | crc;
    return InviteCode::Grouped(h, l, kSymbols);
}

struct Code
{
    uint32_t ip = 0;
    uint16_t port = 0;
    ZNDNet::NetAddr six;
};

// A reply only names outside addresses. A private IPv6 network is fine for a
// direct invite but cannot be advertised as an outside route in a reply.
inline bool Outside6(const ZNDNet::NetAddr &a, bool loopbackOk)
{
    return a.Is6() && a.Port() && ((loopbackOk && ZNDNet::Addr6::Loopback(a.ip)) ||
           (ZNDNet::Addr6::Global(a.ip) && InviteCode::UsableAddress6(a.ip, a.Port())));
}

// The version byte and every endpoint are authenticated together in network byte order.
inline uint32_t Tag6(uint64_t joinKey, const Code &c)
{
    uint8_t key[16] = {'U', 'A', 'r', 'e', 'p', 'l', 'y', '1'};
    for ( int i = 0; i < 5; i++ )
        key[8 + i] = (uint8_t)(joinKey >> (8 * i));
    uint8_t bytes[25];
    size_t n = 0;
    bytes[n++] = c.ip ? kVersionBoth : kVersion6;
    if ( c.ip )
    {
        for ( int i = 3; i >= 0; i-- )
            bytes[n++] = (uint8_t)(c.ip >> (8 * i));
        bytes[n++] = (uint8_t)(c.port >> 8);
        bytes[n++] = (uint8_t)c.port;
    }
    for ( uint8_t b : c.six.ip )
        bytes[n++] = b;
    bytes[n++] = (uint8_t)(c.six.Port() >> 8);
    bytes[n++] = (uint8_t)c.six.Port();
    return (uint32_t)(ZNDNet::Secure::SipHash24(key, bytes, n) & ((1u << kTagBits) - 1));
}

// Frame 0, version 2 or 3. Five version bits, optional IPv4 and port, IPv6
// and port, 17-bit tag, four or one zero padding bits and the usual CRC-10.
inline std::string Encode(const Code &c, uint64_t joinKey, bool loopbackOk = false)
{
    if ( !c.six.Is6() )
        return Encode(c.ip, c.port, joinKey, loopbackOk);
    if ( !Outside6(c.six, loopbackOk) || ((c.ip || c.port) && !OutsideAddress(c.ip, c.port, loopbackOk)) )
        return {};
    InviteCode::BitOut b;
    b.Put(c.ip ? kVersionBoth : kVersion6, 5);
    if ( c.ip )
    {
        b.Put(c.ip, 32);
        b.Put(c.port, 16);
    }
    for ( uint8_t byte : c.six.ip )
        b.Put(byte, 8);
    b.Put(c.six.Port(), 16);
    b.Put(Tag6(joinKey, c), kTagBits);
    return InviteCode::FinishV2(b, c.ip ? kSymbolsBoth : kSymbols6);
}

// a text as a reply code for the host whose join key is `joinKey`. Dashes, spaces and look-alikes as in invite codes.
// `out` is filled only for OK.
inline Result Read(const std::string &text, uint64_t joinKey, Code *out, bool loopbackOk = false)
{
    InviteCode::Code inv;
    const InviteCode::Result ir = InviteCode::Read(text, &inv);
    if ( ir == InviteCode::OK || ir == InviteCode::NO_ADDRESS )
        return INVITE;
    if ( ir == InviteCode::BAD )
        return BAD;
    // NEWER: a checked code of a version the invite reader does not know; a reply code has frame 0
    std::string sym;
    for ( char c : text )
    {
        if ( c == '-' || c == ' ' || c == '\t' || c == '\r' || c == '\n' )
            continue;
        sym += InviteCode::Alphabet()[InviteCode::SymbolValue(c)];   // (Read above refused every other character)
    }
    const int frame = InviteCode::SymbolValue(sym[0]) >> 3;
    if ( frame != kFrame )
        return BAD;   // a code of a kind meant for the invite box of a later game: not a reply code
    const int ver = InviteCode::SymbolValue(sym[0]) & 7;
    if ( ver != kVersion && ver != kVersion6 && ver != kVersionBoth )
        return NEWER;
    if ( (int)sym.size() != (ver == kVersion ? kSymbols : ver == kVersion6 ? kSymbols6 : kSymbolsBoth) )
        return BAD;
    auto bits = [&](int from, int count) {   // `count` bits starting at bit `from` (0 = the first bit of the code)
        uint64_t r = 0;
        for ( int b = from; b < from + count; b++ )
            r = r << 1 | (uint64_t)(InviteCode::SymbolValue(sym[b / 5]) >> (4 - b % 5) & 1);
        return r;
    };
    if ( ver != kVersion )
    {
        Code c;
        int at = 5;
        if ( ver == kVersionBoth )
        {
            c.ip = (uint32_t)bits(at, 32);
            c.port = (uint16_t)bits(at + 32, 16);
            if ( !OutsideAddress(c.ip, c.port, loopbackOk) )
                return NO_ADDRESS;
            at += 48;
        }
        uint8_t addr[16];
        for ( uint8_t &b : addr )
        {
            b = (uint8_t)bits(at, 8);
            at += 8;
        }
        c.six = ZNDNet::NetAddr::V6(addr, (uint16_t)bits(at, 16));
        at += 16;
        if ( !Outside6(c.six, loopbackOk) )
            return NO_ADDRESS;
        if ( bits(at + kTagBits, ver == kVersion6 ? 4 : 1) )
            return BAD;
        if ( !ZNDNet::Secure::SameU64(bits(at, kTagBits), Tag6(joinKey, c)) )
            return OTHER_GAME;
        *out = c;
        return OK;
    }
    const uint32_t ip = (uint32_t)bits(5, 32);
    const uint16_t port = (uint16_t)bits(37, 16);
    const uint32_t tag = (uint32_t)bits(53, kTagBits);
    if ( !OutsideAddress(ip, port, loopbackOk) )
        return NO_ADDRESS;
    if ( !ZNDNet::Secure::SameU64(tag, Tag(joinKey & InviteCode::kKeyMask, ip, port)) )
        return OTHER_GAME;
    *out = Code();
    out->ip = ip;
    out->port = port;
    return OK;
}

// a reply code as log lines may name it: by its address only (it carries no key, but its tag is not printed either)
inline std::string LogText(const Code &c)
{
    std::string text = "a reply code for ";
    if ( c.ip )
        text += LogMask::V4(c.ip, c.port);
    if ( c.six.Is6() )
        text += (c.ip ? " and " : "") + LogMask::V6(c.six.ip, c.six.Port());
    return text;
}

}

#endif
