#ifndef UA_LOG_MASK_H
#define UA_LOG_MASK_H

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>

// Network addresses as the game's ordinary log lines name them. Players share their logs when they ask for help, so a
// log line never names a whole address or port: only what kind of address it is (outside, home network, loopback, IPv6)
// and a short mark that stays the same for the same address and port within one run (a line can still say that the
// address moved, or that two lines name the same one). The mark comes from a number chosen at each start, so it says
// nothing about the address itself and differs between runs.
// UA_LOG_ADDRESSES=1 (set by hand, for a diagnosis) writes the whole addresses instead. No engine (tests/log_mask_test.cpp).
namespace LogMask
{

inline bool &FullForTests()
{
    static bool full = false;
    return full;
}

inline bool Full()
{
    static const bool env = [] {
        const char *e = getenv("UA_LOG_ADDRESSES");
        return e && e[0] == '1';
    }();
    return env || FullForTests();
}

inline uint32_t &Salt()
{
    static uint32_t salt = [] {
        uint32_t s = (uint32_t)time(nullptr) * 2654435761u;
        s ^= (uint32_t)(uintptr_t)&s * 40503u;
        return s | 1;
    }();
    return salt;
}

// four hex digits for these bytes and port in this run
inline std::string Mark(const uint8_t *b, size_t n, uint16_t port)
{
    uint32_t h = 2166136261u ^ Salt();
    for ( size_t i = 0; i < n; i++ )
        h = (h ^ b[i]) * 16777619u;
    h = (h ^ (port >> 8)) * 16777619u;
    h = (h ^ (port & 0xff)) * 16777619u;
    h ^= h >> 15;
    char t[8];
    snprintf(t, sizeof(t), "#%04x", (unsigned)(h & 0xffff));
    return t;
}

// an IPv4 address (host order) and its port (0: none) as a log line may name it
inline std::string V4(uint32_t ip, uint16_t port = 0)
{
    const unsigned a = ip >> 24, b = (ip >> 16) & 0xff;
    if ( Full() )
    {
        char t[32];
        if ( port )
            snprintf(t, sizeof(t), "%u.%u.%u.%u:%u", a, b, (unsigned)((ip >> 8) & 0xff), (unsigned)(ip & 0xff), (unsigned)port);
        else
            snprintf(t, sizeof(t), "%u.%u.%u.%u", a, b, (unsigned)((ip >> 8) & 0xff), (unsigned)(ip & 0xff));
        return t;
    }
    if ( ip == 0 )
        return "no address";
    if ( a == 127 )
        return port ? "loopback (port " + std::to_string(port) + ")" : "loopback";
    const bool home = a == 10 || (a == 172 && (b & 0xf0) == 16) || (a == 192 && b == 168) || (a == 100 && (b & 0xc0) == 64) ||
                      (a == 169 && b == 254);
    const uint8_t bytes[4] = {(uint8_t)a, (uint8_t)b, (uint8_t)(ip >> 8), (uint8_t)ip};
    return std::string(home ? "a home-network address " : "an outside address ") + Mark(bytes, 4, port);
}

// an IPv6 address (16 bytes) and its port
inline std::string V6(const uint8_t *ip, uint16_t port = 0)
{
    static const uint8_t loop[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};
    if ( memcmp(ip, loop, 16) == 0 )
        return port ? "loopback (port " + std::to_string(port) + ")" : "loopback";
    if ( Full() )
    {
        std::string t;
        char g[8];
        for ( int i = 0; i < 16; i += 2 )
        {
            snprintf(g, sizeof(g), "%s%x", i ? ":" : "", (unsigned)(ip[i] << 8 | ip[i + 1]));
            t += g;
        }
        return port ? "[" + t + "]:" + std::to_string(port) : t;
    }
    return "an IPv6 address " + Mark(ip, 16, port);
}

// "a.b.c.d" text (an optional ":port"); any other text as "an address"
inline std::string Text(const std::string &text)
{
    unsigned p[4], port = 0;
    char tail = 0;
    const int n = sscanf(text.c_str(), "%u.%u.%u.%u:%u%c", &p[0], &p[1], &p[2], &p[3], &port, &tail);
    if ( n >= 4 && p[0] < 256 && p[1] < 256 && p[2] < 256 && p[3] < 256 && port < 65536 && n != 6 &&
         (n == 5 || text.find(':') == std::string::npos) )
        return V4(p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3], (uint16_t)port);
    return Full() ? text : "an address";
}

// a list "a.b.c.d, e.f.g.h" (as the game writes its own addresses) with every address masked
inline std::string List(const std::string &list)
{
    std::string out, item;
    size_t at = 0;
    while ( at <= list.size() )
    {
        size_t end = list.find(',', at);
        if ( end == std::string::npos )
            end = list.size();
        item = list.substr(at, end - at);
        while ( !item.empty() && item[0] == ' ' )
            item.erase(0, 1);
        if ( !item.empty() )
            out += (out.empty() ? "" : ", ") + Text(item);
        at = end + 1;
    }
    return out.empty() ? std::string("none") : out;
}

}

#endif
