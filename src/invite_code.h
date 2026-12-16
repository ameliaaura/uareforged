#ifndef UA_INVITE_CODE_H
#define UA_INVITE_CODE_H

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "netlib/netaddr.h"   // the IPv6 address classes (header only, no dependencies of its own)

// Co-op invite codes: a short code the host sends to a friend instead of an internet address. Nothing is looked up
// anywhere and no service is asked: the code carries the host's IPv4 address and UDP port, and the internet kind also
// carries the hosted game's join key.
//
// Two kinds of code exist:
//   version 1, "direct" (home network): the address and the port. NOT secret: anyone who has it can read the address
//     back out of it, exactly as from the address itself. A host whose game is only on the home network shows this kind
//     and asks no join key.
//   version 3, "keyed" (internet): the address, the port and the join key the host made for this hosted game (40 random
//     bits from the system's generator). A host whose game is open to the internet (router port forwarding asked) admits
//     only players that send this key, so only friends who were given the code can join. The key exists only inside the
//     code: it is never written to a log, never shown on its own, and compared in constant time (src/netlib/netsecure.h).
//   version 2 (reserved until now) with a 3-bit sub-kind after it: sub-kind 1 "IPv6", sub-kind 2 "IPv4 and IPv6"
//     (below); sub-kind 0 stays reserved for a code looked up through a meeting service. Both are keyed like version 3.
// The checksum only catches typing mistakes; it is not encryption.
//
// Format, version 1 ("direct"): 60 bits, written as 12 symbols of Crockford base32 (5 bits each, most significant
// first), shown in groups of four: XXXX-XXXX-XXXX.
//     bits 59..58   version (2 bits): 1 = direct address (this one); 2 = reserved for a code that is looked up through
//                   a meeting service (for connecting through routers); 3 = the keyed code below; 0 reserved
//     bits 57..26   the IPv4 address (a.b.c.d = a << 24 | b << 16 | c << 8 | d)
//     bits 25..10   the UDP port
//     bits  9..0    CRC-10 (polynomial x^10+x^9+x^5+x^4+x+1, 0x233; start value 0x3FF) over every bit before it
// Format, version 3 ("keyed"): 100 bits, 20 symbols, shown in groups of four: XXXX-XXXX-XXXX-XXXX-XXXX (24 characters).
//     bits 99..98   version = 3
//     bits 97..66   the IPv4 address
//     bits 65..50   the UDP port
//     bits 49..10   the join key (40 bits)
//     bits  9..0    CRC-10 as above, over every bit before it
// Why 40 bits: the key is checked by the host itself on every join, and wrong keys count against the address's few
// admissions a minute (src/netlib/single.cpp), so guessing 2^40 keys is far out of reach for the life of one hosted game
// (a new key every game). 40 bits is also the most that keeps the code at 24 characters with its dashes, which is the
// most the invite code box of earlier versions takes: an earlier version reads the whole code, finds its checksum right
// and its version unknown, and says the code needs a newer version of the game (instead of calling it a typo).
// Format, version 2 / sub-kind 1 ("IPv6", a host with no IPv4 address): 200 bits, 40 symbols (49 characters)
//     version 2 (2 bits), sub-kind 1 (3), the IPv6 address (128), its UDP port (16), the join key (40), one spare bit
//     (zero), CRC-10 (10)
// Format, version 2 / sub-kind 2 ("IPv4 and IPv6"): 250 bits, 50 symbols (62 characters)
//     version 2 (2), sub-kind 2 (3), the IPv4 address (32), its port (16), the IPv6 address (128), its port (16), the
//     join key (40), three spare bits (zero), CRC-10 (10)
// Format, version 2 / sub-kind 3 ("internet and home network"): 135 bits, 27 symbols (33 characters)
//     version 2 (2), sub-kind 3 (3), the outside IPv4 address (32), its port (16), the host's home-network IPv4 address
//     (32), the join key (40), CRC-10 (10). The home-network address is reached at the game's own port (every co-op
//     host listens on it inside its home). A friend in the same home cannot reach the home's own outside address
//     (most routers do not pass traffic for it back in), so the guest tries the home-network address as well
//     (src/coop_page.cpp Join); a friend outside never sees it answer.
// Format, version 2 / sub-kind 4 ("internet, home network and IPv6"): 280 bits, 56 symbols (69 characters)
//     version 2 (2), sub-kind 4 (3), the outside IPv4 address (32), its port (16), the home-network IPv4 address (32),
//     the IPv6 address (128), its port (16), the join key (40), one spare bit (zero), CRC-10 (10)
// What sub-kinds 3 and 4 add to what a code reveals: the host computer's address inside its own home network (for
// example 192.168.1.20). That address is the same in many homes and says nothing about where the home is.
// Spare bits that are not zero make the code BAD. Version 2 codes are grouped by four from the start (the last group
// of a 50-symbol code has two). An earlier version of the game stops reading at 32 symbols and calls a longer text a
// typo; its paste refuses a text longer than its box (32): it never joins anywhere with such a code.
// The framing is the same for any length: the version is always the first two bits and the checksum always the last
// ten bits, over all the bits before it. So a later kind of code (another version, maybe another length) is told
// apart from a typo: its checksum holds, its version is unknown here. A known version of the wrong length is a typo.
// A CRC of degree 10 catches every error confined to 10 neighbouring bits, whatever the code's length, so every wrong
// symbol (5 bits) and every swap of two neighbouring symbols (10 bits) is caught, never decoded to another address or key.
//
// Alphabet: 0123456789ABCDEFGHJKMNPQRSTVWXYZ (no I, L, O, U). Reading is case-insensitive; O reads as 0, I and L as 1;
// dashes and spaces are ignored. Both kinds are read the same way.
//
// The join box has two modes the player chooses (src/join_target.h): a host address (exactly as before codes existed:
// every name and address spelling is used as typed) and an invite code (judged by Decode only). Nothing guesses
// which one a text is meant to be: any code spelling is also a valid host name.
//
// No dependencies (tests/invite_code_test.cpp). The key's random bits come from the caller (src/coop_page.cpp, the
// system's generator through src/netlib/netsecure.h).
namespace InviteCode
{

enum : int
{
    kVersionDirect = 1,   // this kind: address and port in the code
    kVersionLookup = 2,   // version 2: sub-kind 0 reserved for a code looked up through a meeting service; 1 and 2 below
    kVersionMore = 2,     // (the same version: its sub-kinds 1 and 2 carry an IPv6 address)
    kSub6 = 1,            // version 2 / sub-kind 1: IPv6 only
    kSubBoth = 2,         // version 2 / sub-kind 2: IPv4 and IPv6
    kSubHome = 3,         // version 2 / sub-kind 3: outside IPv4 and the home-network IPv4 address
    kSubHome6 = 4,        // version 2 / sub-kind 4: outside IPv4, the home-network IPv4 address and IPv6
    kVersionKeyed = 3,    // address, port and the hosted game's join key in the code
    kSymbols = 12,        // the length of a version 1 code
    kSymbolsKeyed = 20,   // the length of a version 3 code
    kSymbols6 = 40,       // the length of a version 2 / sub-kind 1 code
    kSymbolsBoth = 50,    // the length of a version 2 / sub-kind 2 code
    kSymbolsHome = 27,    // the length of a version 2 / sub-kind 3 code
    kSymbolsHome6 = 56,   // the length of a version 2 / sub-kind 4 code
    kReadMax = 64,        // Read stops at this many symbols (a longer text is no code)
    kKeyBits = 40,        // the join key's size in a version 3 code
    kKeyTextLen = 8,      // the join key as the transport sends it: 8 symbols of the alphabet (KeyText)
};

constexpr uint64_t kKeyMask = (1ull << 40) - 1;

enum Result
{
    OK = 0,
    BAD,            // looks like a code, but a symbol is wrong, missing or extra (the checksum or the length)
    NEWER,          // a valid code of a kind this game does not know: it needs a newer version of the game
    NO_ADDRESS,     // a valid code whose address or port cannot be used (0.x.x.x, multicast, broadcast, port 0)
};

inline const char *Alphabet()
{
    return "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
}

// one symbol's value (0..31), or -1: not a symbol of the alphabet (look-alikes read as their symbol)
inline int SymbolValue(char c)
{
    if ( c >= 'a' && c <= 'z' )
        c = (char)(c - 'a' + 'A');
    if ( c == 'O' )
        c = '0';
    else if ( c == 'I' || c == 'L' )
        c = '1';
    const char *a = Alphabet();
    for ( int i = 0; i < 32; i++ )
        if ( a[i] == c )
            return i;
    return -1;
}

// CRC-10 of the first `bits` bits of `v` (most significant of them first), carried on from `crc`
inline uint32_t Crc10(uint64_t v, int bits, uint32_t crc = 0x3FF)
{
    for ( int i = bits - 1; i >= 0; i-- )
    {
        const uint32_t in = (uint32_t)(v >> i) & 1u;
        const uint32_t top = (crc >> 9) & 1u;
        crc = (crc << 1) & 0x3FF;
        if ( top ^ in )
            crc ^= 0x233;
    }
    return crc;
}

// an address and port a guest can connect to: not 0.x.x.x ("this network"), not multicast or the reserved range up to
// the broadcast address (224.0.0.0 and up), not port 0
inline bool UsableAddress(uint32_t ip, uint16_t port)
{
    const uint32_t first = ip >> 24;
    return first != 0 && first < 224 && port != 0;
}

// Test switches for the IPv6 address rule below (both off in a release game): loopback (::1) for two games on one
// computer (the game sets it with its loopback-outside test switch), the documentation prefix 2001:db8::/32 (test
// builds and unit tests)
struct Test6
{
    bool loopback = false;
    bool documentation = false;
};
inline Test6 &TestAllow6()
{
    static Test6 t;
    return t;
}

// an IPv6 address and port a guest can connect to: not unspecified, loopback, link-local, multicast, an IPv4 address
// inside IPv6 (::ffff:0:0/96), NAT64 (64:ff9b::/96) or the documentation prefix; not port 0. Unique-local addresses
// (fc00::/7, a home network's own) are fine.
inline bool UsableAddress6(const uint8_t *a, uint16_t port)
{
    if ( port == 0 || ZNDNet::Addr6::Unspecified(a) || ZNDNet::Addr6::LinkLocal(a) || ZNDNet::Addr6::Multicast(a) ||
         ZNDNet::Addr6::V4Mapped(a) || ZNDNet::Addr6::Nat64(a) )
        return false;
    if ( ZNDNet::Addr6::Loopback(a) && !TestAllow6().loopback )
        return false;
    if ( ZNDNet::Addr6::Documentation(a) && !TestAllow6().documentation )
        return false;
    return true;
}

// the home-network address a code may carry (sub-kinds 3 and 4): a private address (10/8, 172.16/12, 192.168/16).
// Loopback only with the test switch (two games on one computer)
inline bool &TestHomeLoopback()
{
    static bool on = false;
    return on;
}

inline bool Private4(uint32_t ip)
{
    const uint32_t a = ip >> 24, b = ip >> 16 & 255;
    return a == 10 || (a == 172 && (b & 0xF0) == 16) || (a == 192 && b == 168);
}

// ... and not a home network's first or last number (x.x.x.0, x.x.x.255: the network and its broadcast address on the
// usual home network of 256 numbers)
inline bool HomeAddressOk(uint32_t ip)
{
    if ( ip >> 24 == 127 )
        return TestHomeLoopback();
    return Private4(ip) && (ip & 255) != 0 && (ip & 255) != 255;
}

// an address and port a code may name as the host's outside (internet) address: usable (UsableAddress), and none of
// loopback (127/8: only with the test switch, two games on one computer), the private ranges, the shared range 100.64/10
// (carrier-grade NAT, Tailscale), link-local 169.254/16. Every outside slot of every kind is checked with this
// (version 2 / sub-kinds 2, 3, 4): a code can never send a friend to an address on the friend's own network there
inline bool OutsideAddressOk(uint32_t ip, uint16_t port)
{
    if ( !UsableAddress(ip, port) )
        return false;
    const uint32_t a = ip >> 24, b = ip >> 16 & 255;
    if ( a == 127 )
        return TestHomeLoopback();
    return !Private4(ip) && !(a == 100 && (b & 0xC0) == 64) && !(a == 169 && b == 254);
}

// the one address of a version 1 or 3 code: an outside address, or the host's home-network address (a home code, for
// friends on the same home network; the guest's join box also wants the game's own port for it: src/join_target.h)
inline bool SingleAddressOk(uint32_t ip, uint16_t port)
{
    return OutsideAddressOk(ip, port) || (HomeAddressOk(ip) && port != 0);
}

inline std::string IPv4Text(uint32_t ip)
{
    return std::to_string(ip >> 24) + "." + std::to_string(ip >> 16 & 255) + "." + std::to_string(ip >> 8 & 255) + "." +
           std::to_string(ip & 255);
}

// "a.b.c.d" (no leading zeros, each part 0..255) as a number; false when it is not one
inline bool ParseIPv4(const std::string &s, uint32_t *ip)
{
    uint32_t v = 0, part = 0;
    int parts = 0, digits = 0;
    for ( size_t i = 0; i <= s.size(); i++ )
    {
        const char c = i < s.size() ? s[i] : '.';
        if ( c >= '0' && c <= '9' )
        {
            if ( digits == 1 && part == 0 )
                return false;
            part = part * 10 + (uint32_t)(c - '0');
            if ( ++digits > 3 || part > 255 )
                return false;
        }
        else if ( c == '.' && digits > 0 && parts < 4 )
        {
            v = v << 8 | part;
            parts++;
            part = 0;
            digits = 0;
        }
        else
            return false;
    }
    if ( parts != 4 )
        return false;
    *ip = v;
    return true;
}

// the low 5 * `symbols` bits of hi:lo (a number of up to 128 bits) as symbols, most significant first, a dash after
// every fourth
inline std::string Grouped(uint64_t hi, uint64_t lo, int symbols)
{
    std::string out;
    for ( int i = symbols - 1; i >= 0; i-- )
    {
        const int at = 5 * i;
        uint64_t v;
        if ( at >= 64 )
            v = hi >> (at - 64);
        else if ( at > 59 )
            v = lo >> at | hi << (64 - at);
        else
            v = lo >> at;
        out += Alphabet()[v & 31];
        if ( i > 0 && i % 4 == 0 )
            out += '-';
    }
    return out;
}

// the code of an address and port, "XXXX-XXXX-XXXX"; "" when they cannot be used (UsableAddress)
inline std::string Encode(uint32_t ip, uint16_t port)
{
    if ( !SingleAddressOk(ip, port) )
        return std::string();
    uint64_t v = (uint64_t)kVersionDirect << 48 | (uint64_t)ip << 16 | port;   // the 50 bits before the checksum
    v = v << 10 | Crc10(v, 50);
    return Grouped(0, v, kSymbols);
}

// the keyed code of an address, a port and a join key (its low 40 bits), "XXXX-XXXX-XXXX-XXXX-XXXX"; "" when the
// address or port cannot be used
inline std::string EncodeKeyed(uint32_t ip, uint16_t port, uint64_t key)
{
    if ( !SingleAddressOk(ip, port) )
        return std::string();
    key &= kKeyMask;
    // the 90 bits before the checksum: hi = bits 89..64, lo = bits 63..0
    const uint64_t top = (uint64_t)kVersionKeyed << 48 | (uint64_t)ip << 16 | port;   // 50 bits: version, address, port
    uint64_t hi = top >> 24, lo = top << 40 | key;
    uint32_t crc = Crc10(hi, 26);
    crc = Crc10(lo, 64, crc);
    // shifted left by ten for the checksum: 100 bits
    hi = hi << 10 | lo >> 54;
    lo = lo << 10 | crc;
    return Grouped(hi, lo, kSymbolsKeyed);
}

// ---- version 2 (IPv6): written bit by bit (up to 250 bits)
struct BitOut
{
    std::vector<uint8_t> bits;   // one bit per entry, most significant first
    void Put(uint64_t v, int n)
    {
        for ( int i = n - 1; i >= 0; i-- )
            bits.push_back((uint8_t)(v >> i & 1));
    }
};

// the bits, spare zeros up to a whole number of symbols with the checksum, then CRC-10, as symbols grouped by four from
// the start
inline std::string FinishV2(BitOut b, int symbols)
{
    while ( (int)b.bits.size() < symbols * 5 - 10 )
        b.bits.push_back(0);
    uint32_t crc = 0x3FF;
    for ( uint8_t bit : b.bits )
        crc = Crc10(bit, 1, crc);
    b.Put(crc, 10);
    std::string out;
    for ( int s = 0; s < symbols; s++ )
    {
        int v = 0;
        for ( int k = 0; k < 5; k++ )
            v = v << 1 | b.bits[s * 5 + k];
        if ( s > 0 && s % 4 == 0 )
            out += '-';
        out += Alphabet()[v];
    }
    return out;
}

// the IPv6 code (version 2 / sub-kind 1) of an IPv6 address, its port and a join key; "" when they cannot be used
inline std::string Encode6(const uint8_t ip6[16], uint16_t port6, uint64_t key)
{
    if ( !UsableAddress6(ip6, port6) )
        return std::string();
    BitOut b;
    b.Put(kVersionMore, 2);
    b.Put(kSub6, 3);
    for ( int i = 0; i < 16; i++ )
        b.Put(ip6[i], 8);
    b.Put(port6, 16);
    b.Put(key & kKeyMask, kKeyBits);
    return FinishV2(b, kSymbols6);
}

// the IPv4 and IPv6 code (version 2 / sub-kind 2); "" when either address cannot be used
inline std::string EncodeBoth(uint32_t ip, uint16_t port, const uint8_t ip6[16], uint16_t port6, uint64_t key)
{
    if ( !OutsideAddressOk(ip, port) || !UsableAddress6(ip6, port6) )
        return std::string();   // (a home-network IPv4 address never goes in this kind's outside slot)
    BitOut b;
    b.Put(kVersionMore, 2);
    b.Put(kSubBoth, 3);
    b.Put(ip, 32);
    b.Put(port, 16);
    for ( int i = 0; i < 16; i++ )
        b.Put(ip6[i], 8);
    b.Put(port6, 16);
    b.Put(key & kKeyMask, kKeyBits);
    return FinishV2(b, kSymbolsBoth);
}

// the code of an outside IPv4 address with the host's home-network address (version 2 / sub-kind 3), or with an IPv6
// address too (sub-kind 4: `ip6` not null); "" when an address cannot be used
inline std::string EncodeHome(uint32_t ip, uint16_t port, uint32_t home, uint64_t key, const uint8_t *ip6 = nullptr, uint16_t port6 = 0)
{
    if ( !OutsideAddressOk(ip, port) || !HomeAddressOk(home) || home == ip || (ip6 && !UsableAddress6(ip6, port6)) )
        return std::string();
    BitOut b;
    b.Put(kVersionMore, 2);
    b.Put(ip6 ? kSubHome6 : kSubHome, 3);
    b.Put(ip, 32);
    b.Put(port, 16);
    b.Put(home, 32);
    if ( ip6 )
    {
        for ( int i = 0; i < 16; i++ )
            b.Put(ip6[i], 8);
        b.Put(port6, 16);
    }
    b.Put(key & kKeyMask, kKeyBits);
    return FinishV2(b, ip6 ? kSymbolsHome6 : kSymbolsHome);
}

// the join key as the transport carries it (src/windp.h SetJoinSecret): its 40 bits as 8 symbols of the alphabet. Only
// the host's own transport and the joiner's are given it; nothing prints it.
inline std::string KeyText(uint64_t key)
{
    key &= kKeyMask;
    std::string out;
    for ( int i = kKeyTextLen - 1; i >= 0; i-- )
        out += Alphabet()[(key >> (5 * i)) & 31];
    return out;
}

// what is read from a code
struct Code
{
    uint32_t ip = 0;
    uint16_t port = 0;
    int version = -1;     // the version a checked code carries (also for NEWER)
    int sub = -1;         // version 2: its sub-kind (also for NEWER)
    bool keyed = false;   // a version 3 or version 2 code: `key` holds its join key
    uint64_t key = 0;
    bool has4 = false;    // ip and port hold an IPv4 address (versions 1 and 3, version 2 / sub-kind 2)
    bool has6 = false;    // ip6 and port6 hold an IPv6 address (version 2)
    bool hasHome = false; // home holds the host's home-network IPv4 address (version 2 / sub-kinds 3 and 4), reached at
    uint32_t home = 0;    // the game's own port
    uint8_t ip6[16] = {0};
    uint16_t port6 = 0;
};

// a version 2 code's symbols (checksum already right) read: sub-kinds 1 and 2; any other sub-kind is NEWER
inline Result ReadV2(const std::string &sym, Code *out)
{
    const int sub = SymbolValue(sym[0]) & 7;
    out->sub = sub;
    if ( sub != kSub6 && sub != kSubBoth && sub != kSubHome && sub != kSubHome6 )
        return NEWER;
    const int want = sub == kSub6 ? kSymbols6 : sub == kSubBoth ? kSymbolsBoth : sub == kSubHome ? kSymbolsHome : kSymbolsHome6;
    if ( (int)sym.size() != want )
        return BAD;   // a known kind of the wrong length
    std::vector<uint8_t> bits;
    for ( size_t i = 0; i + 2 < sym.size(); i++ )
        for ( int b = 4; b >= 0; b-- )
            bits.push_back((uint8_t)(SymbolValue(sym[i]) >> b & 1));
    size_t at = 5;   // after the version and the sub-kind
    auto take = [&](int n) {
        uint64_t v = 0;
        for ( int i = 0; i < n; i++ )
            v = v << 1 | bits[at++];
        return v;
    };
    uint32_t ip = 0, home = 0;
    uint16_t port = 0;
    const bool with4 = sub != kSub6, withHome = sub == kSubHome || sub == kSubHome6, with6 = sub != kSubHome;
    if ( with4 )
    {
        ip = (uint32_t)take(32);
        port = (uint16_t)take(16);
    }
    if ( withHome )
        home = (uint32_t)take(32);
    uint8_t ip6[16] = {0};
    uint16_t port6 = 0;
    if ( with6 )
    {
        for ( int i = 0; i < 16; i++ )
            ip6[i] = (uint8_t)take(8);
        port6 = (uint16_t)take(16);
    }
    const uint64_t key = take(kKeyBits);
    while ( at < bits.size() )
        if ( bits[at++] )
            return BAD;   // a spare bit that is not zero
    // every slot checked before anything is read by family: the IPv4 slot of every version 2 kind is an outside slot
    if ( (with4 && !OutsideAddressOk(ip, port)) || (with6 && !UsableAddress6(ip6, port6)) || (withHome && !HomeAddressOk(home)) )
        return NO_ADDRESS;
    out->has4 = with4;
    out->ip = ip;
    out->port = port;
    out->hasHome = withHome;
    out->home = home;
    out->has6 = with6;
    memcpy(out->ip6, ip6, 16);
    out->port6 = port6;
    out->keyed = true;
    out->key = key & kKeyMask;
    return OK;
}

// a text from the join box's invite code mode read as a code. Nothing here guesses whether the text is meant as a
// code: the player chose the mode, so every text is judged as a code, and anything but OK is a refusal (the caller
// shows its line and connects nowhere). Surrounding whitespace, dashes and spaces are left out; look-alikes read as
// their symbol; any other character makes it BAD. Version 1, version 3 and version 2 / sub-kinds 1 to 4 codes are OK; `out` is filled only for OK
// (but its version is set for every checked code).
inline Result Read(const std::string &text, Code *out)
{
    std::string sym;
    for ( char c : text )
    {
        if ( c == '-' || c == ' ' || c == '\t' || c == '\r' || c == '\n' )
            continue;
        const int v = SymbolValue(c);
        if ( v < 0 || sym.size() >= kReadMax )
            return BAD;   // not a symbol (also a NUL, a non-ASCII byte), or far longer than any code
        sym += Alphabet()[v];
    }
    // the framing (any length): the checksum is the last ten bits (two symbols) over all the symbols before them
    if ( sym.size() < 3 )
        return BAD;
    uint32_t crc = 0x3FF;
    for ( size_t i = 0; i + 2 < sym.size(); i++ )
        crc = Crc10((uint64_t)SymbolValue(sym[i]), 5, crc);
    if ( crc != (uint32_t)(SymbolValue(sym[sym.size() - 2]) << 5 | SymbolValue(sym[sym.size() - 1])) )
        return BAD;
    const int ver = SymbolValue(sym[0]) >> 3;   // the first two bits
    out->version = ver;
    if ( ver == kVersionMore )
        return ReadV2(sym, out);
    if ( ver != kVersionDirect && ver != kVersionKeyed )
        return NEWER;
    if ( (int)sym.size() != (ver == kVersionDirect ? kSymbols : kSymbolsKeyed) )
        return BAD;   // a known kind of the wrong length
    // the bits before the checksum, from the top: version (2), address (32), port (16), then the key (40) for version 3
    uint64_t head = 0;   // the first 50 bits
    uint64_t key = 0;
    int bits = 0;
    for ( size_t i = 0; i + 2 < sym.size(); i++ )
        for ( int b = 4; b >= 0; b-- )
        {
            const uint64_t bit = (uint64_t)(SymbolValue(sym[i]) >> b & 1);
            if ( bits < 50 )
                head = head << 1 | bit;
            else
                key = key << 1 | bit;
            bits++;
        }
    const uint32_t a = (uint32_t)(head >> 16);
    const uint16_t p = (uint16_t)head;
    if ( !SingleAddressOk(a, p) )
        return NO_ADDRESS;
    out->ip = a;
    out->port = p;
    out->has4 = true;
    out->keyed = ver == kVersionKeyed;
    out->key = out->keyed ? key : 0;
    return OK;
}

// Read for the IPv4 address only: `version` (may be null) gets the version a checked code carries; ip and port are set
// only for OK (an IPv6-only code gives 0)
inline Result Decode(const std::string &text, uint32_t *ip, uint16_t *port, int *version = nullptr)
{
    Code c;
    const Result r = Read(text, &c);
    if ( version && c.version >= 0 )
        *version = c.version;
    if ( r == OK )
    {
        *ip = c.ip;
        *port = c.port;
    }
    return r;
}

// a code as log lines may name it: its kind and its addresses as src/log_mask.h names them (kind and a mark for this
// run), never its symbols (they hold the addresses, and a keyed code's the key too); a text that is no code: "a text
// that is no code". Every log line of the game that names a code goes through here.
inline std::string LogText(const std::string &code)
{
    Code c;
    const Result r = Read(code, &c);
    if ( r != OK )
        return "a text that is no code";
    if ( !c.keyed )
        return "a code without a join key, for " + LogMask::V4(c.ip, c.port) + " (the code is not logged)";
    std::string t = "an internet code with a join key, for ";
    if ( c.has4 || !c.has6 )
        t += LogMask::V4(c.ip, c.port);
    if ( c.hasHome )
        t += ", home network " + LogMask::V4(c.home);
    if ( c.has6 )
        t += std::string(c.has4 ? " and " : "") + LogMask::V6(c.ip6, c.port6);
    return t + " (the code is not logged)";
}

// ---- the host's home-network address for its code ----
// An address LAN guests can reach: a private address (10/8, 172.16/12, 192.168/16) or a public one given to the LAN
// itself; never 0/8, loopback, link-local (169.254/16), the shared range 100.64/10 (carrier-grade NAT and Tailscale),
// the benchmark range 198.18/15, multicast or above.
inline bool HomeEligible(uint32_t ip)
{
    const uint32_t a = ip >> 24, b = ip >> 16 & 255;
    if ( a == 0 || a == 127 || a >= 224 || (a == 169 && b == 254) || (a == 100 && b >= 64 && b < 128) || (a == 198 && (b & 0xFE) == 18) )
        return false;
    return true;
}

// Which interfaces may supply the home-network address: real network hardware only, judged from the platform's
// interface metadata (src/net_helper_net.cpp HomeAddresses gathers the facts, these rules decide; no system calls here).
//   Windows: the adapter is up, Ethernet or Wi-Fi, and Windows calls it a hardware interface (MIB_IF_ROW2
//            HardwareInterface); TAP/TUN, Hyper-V and VirtualBox adapters and VPN clients are not hardware.
//   Linux:   the link is up, a broadcast network (not loopback, not point-to-point), its link type is Ethernet (ARPHRD 1,
//            also Wi-Fi), it is backed by a device (/sys/class/net/<name>/device exists) and is not a virtual device
//            (/sys/devices/virtual/net: TAP, bridges, veth, dummy) or a tunnel (/sys/class/net/<name>/tun_flags).
//   macOS:   up, broadcast, not loopback or point-to-point (utun VPNs are point-to-point).
inline bool WindowsAdapterEligible(bool up, unsigned ifType, bool hardware)
{
    return up && hardware && (ifType == 6 /* IF_TYPE_ETHERNET_CSMACD */ || ifType == 71 /* IF_TYPE_IEEE80211 */);
}

struct LinuxLinkFacts
{
    bool up = false, loopback = false, pointToPoint = false, broadcast = false;
    int linkType = -1;        // /sys/class/net/<name>/type (ARPHRD_*); -1: unreadable
    bool hasDevice = false;   // /sys/class/net/<name>/device exists
    bool isVirtual = false;   // the link lives under /sys/devices/virtual/net
    bool isTun = false;       // /sys/class/net/<name>/tun_flags exists (a TUN or TAP device)
};

inline bool LinuxLinkEligible(const LinuxLinkFacts &f)
{
    return f.up && !f.loopback && !f.pointToPoint && f.broadcast && f.linkType == 1 && f.hasDevice && !f.isVirtual && !f.isTun;
}

inline bool Contains(const std::vector<uint32_t> &list, uint32_t ip)
{
    for ( uint32_t a : list )
        if ( a == ip )
            return true;
    return false;
}

// the address for the home-network code. `eligible` holds the addresses currently assigned to eligible interfaces (the
// rules above), read fresh; both candidates must be in it, so an address of a virtual or VPN adapter is never
// advertised and a router reply about an address this computer no longer has is passed over:
//   1. the address the router saw this computer at, while it is still assigned to an eligible interface;
//   2. else this computer's address on the interface the default route goes out of (the router helper's link lookup,
//      which refuses tunnels and point-to-point interfaces), when that interface is eligible;
//   3. else 0 (the lobby shows the no-network line, no code).
// Both must also be HomeEligible. Never the first address of the system's list: a virtual adapter may come first there.
inline uint32_t PickHomeAddress(uint32_t routerSaw, uint32_t defaultRouteLocal, const std::vector<uint32_t> &eligible)
{
    if ( routerSaw && HomeEligible(routerSaw) && Contains(eligible, routerSaw) )
        return routerSaw;
    if ( defaultRouteLocal && HomeEligible(defaultRouteLocal) && Contains(eligible, defaultRouteLocal) )
        return defaultRouteLocal;
    return 0;
}

// ---- the paste chord ----
// Paste is taken from the key-down event itself (src/winp.cpp), from the key's logical meaning in the current layout
// and the modifiers the event carries, never from a key state read a frame later:
//   - the key types V in the current layout (SDL keysym.sym == 'v'); on a layout whose letters are not Latin (the key
//     gives another character) the key in the V position counts, as other programs do;
//   - Ctrl held (macOS: Cmd or Ctrl); Alt not held (Ctrl+Alt is AltGr on Windows, which types characters).
inline bool PasteChord(bool logicalV, bool nonLatinKeyAtV, bool ctrl, bool gui, bool alt, bool mac)
{
    if ( alt || !(logicalV || nonLatinKeyAtV) )
        return false;
    return mac ? (ctrl || gui) : ctrl;
}

// ---- paste ----
// The clipboard's text for the join box, cleaned and bounded: at most `cap` bytes are kept (reading stops there; a
// longer text is refused, never cut into something else). Whitespace (also no-break and thin spaces): in code mode it
// is left out wherever it is (codes are often written in groups); in address mode only around the text, and whitespace
// inside the text refuses it (an address or name never holds any: "127.0.0.1<newline>2" must not become 127.0.0.12).
// In code mode the typographic dashes (U+2010..U+2015, U+2212) count as '-'. `allowed` judges the cleaned text (the
// field's own rule). False: the field must not take it (the caller says so and empties the field).
inline int WhitespaceBytes(const unsigned char *c)
{
    if ( *c == ' ' || *c == '\t' || *c == '\r' || *c == '\n' )
        return 1;
    if ( c[0] == 0xC2 && c[1] == 0xA0 )   // no-break space
        return 2;
    if ( c[0] == 0xE2 && c[1] == 0x80 && c[2] && ((c[2] >= 0x80 && c[2] <= 0x8B) || c[2] == 0xAF) )   // typographic spaces,
        return 3;                                                                                       // zero width, narrow nbsp
    return 0;
}

inline bool CleanPaste(const char *clip, size_t cap, bool codeMode, bool (*allowed)(const std::string &), std::string *out)
{
    out->clear();
    if ( !clip )
        return false;
    const unsigned char *c = (const unsigned char *)clip;
    while ( *c )
    {
        if ( const int ws = WhitespaceBytes(c) )
        {
            c += ws;
            if ( !codeMode && !out->empty() )
            {
                // address mode: whitespace after text is fine only when nothing but whitespace follows
                while ( const int more = WhitespaceBytes(c) )
                    c += more;
                if ( *c )
                {
                    out->clear();
                    return false;
                }
            }
            continue;
        }
        if ( c[0] == 0xE2 && c[1] == 0x80 && c[2] )
        {
            const unsigned char k = c[2];
            if ( codeMode && k >= 0x90 && k <= 0x95 )   // hyphen, non-breaking hyphen, figure dash, en dash, em dash, bar
            {
                c += 3;
                *out += '-';
                if ( out->size() > cap )
                    return false;
                continue;
            }
        }
        if ( codeMode && c[0] == 0xE2 && c[1] == 0x88 && c[2] == 0x92 )   // minus sign
        {
            c += 3;
            *out += '-';
            if ( out->size() > cap )
                return false;
            continue;
        }
        *out += (char)*c++;
        if ( out->size() > cap )
            return false;
    }
    return !out->empty() && allowed(*out);
}

}

#endif
