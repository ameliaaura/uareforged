#ifndef UA_NET_RATELIMIT_H
#define UA_NET_RATELIMIT_H

// One action per key per gap (full-update requests and answers per player, src/yw_net.cpp). Bounded: at most
// kMaxKeys keys are remembered (a player list has four). No engine headers: tests/net_ratelimit_test.cpp.

#include <cstdint>
#include <map>
#include <string>

namespace NetRateLimit {

constexpr size_t kMaxKeys = 32;

// A log line that network input can cause: written the first `first` times, then every `every`-th (the caller prints
// `count` with it), so no sender can make a log grow at the rate its packets arrive.
struct LogLine
{
    uint32_t first, every;
    uint32_t count = 0;
    explicit LogLine(uint32_t f = 20, uint32_t e = 1000) : first(f), every(e) {}
    bool Take()
    {
        count++;
        return count <= first || (every && count % every == 0);
    }
};

struct Gap
{
    std::map<std::string, uint32_t> last;

    // true (and remembered) when `key` acted no sooner than `gapMs` ago; time wraps safely
    bool Allow(const std::string &key, uint32_t now, uint32_t gapMs)
    {
        auto it = last.find(key);
        if ( it != last.end() && now - it->second < gapMs )
            return false;
        if ( it == last.end() && last.size() >= kMaxKeys )
            last.erase(last.begin());
        last[key] = now;
        return true;
    }

    // true when `key` acted within `windowMs` (e.g. an update that was asked for)
    bool Within(const std::string &key, uint32_t now, uint32_t windowMs) const
    {
        auto it = last.find(key);
        return it != last.end() && now - it->second <= windowMs;
    }

    void Forget(const std::string &key) { last.erase(key); }
    void Clear() { last.clear(); }
};

}

#endif
