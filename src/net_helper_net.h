#ifndef UA_NET_HELPER_NET_H
#define UA_NET_HELPER_NET_H

// 2026-12-06: the co-op host's router helper (src/net_helper.h), its transport: the home link (this computer's own
// routing data: the default route's gateway and the interface it goes out of), the search on that link, and one HTTP
// exchange with that gateway. Every call has an absolute deadline and is cancellable; nothing goes to any address but
// the gateway's (and the search's multicast group on that link); no name is ever looked up.
// SocketTransport is the real one (src/net_helper_net.cpp); tests and test builds use stand-ins
// (src/net_helper_standin.h).

#include <cstdint>
#include <string>
#include <vector>

#include "net_helper.h"
#include "net_helper_http.h"

namespace NetHelp
{
struct Link
{
    uint32_t gateway = 0;      // the default gateway (numeric, host order)
    uint32_t local = 0;        // this computer's address on that link
    uint32_t mask = 0;         // the link's netmask
    uint32_t ifindex = 0;      // the interface's index: every socket is pinned to it, a renewal and a clean-up check it
    std::string iface;         // the interface's name (Linux pins by it)
    bool operator==(const Link &o) const
    {
        return gateway == o.gateway && local == o.local && mask == o.mask && ifindex == o.ifindex && iface == o.iface;
    }
    bool operator!=(const Link &o) const { return !(*this == o); }
};

// the home link is usable: a gateway inside the interface's own network, not this computer itself
inline bool LinkUsable(const Link &l)
{
    return l.gateway && l.local && l.mask && l.ifindex && l.gateway != l.local && (l.gateway & l.mask) == (l.local & l.mask);
}

enum NetResult : uint8_t
{
    NR_OK = 0,
    NR_TIMEOUT,        // the deadline passed
    NR_TOO_BIG,        // past a size cap (nothing more was read)
    NR_CUT,            // the reply ended before it was complete, or was not HTTP
    NR_CONNECT,        // the connection was refused or could not be made
    NR_CANCELLED,      // the question was given up
    NR_REFUSED_ADDR,   // an address that is not the gateway's: nothing was sent
    NR_BIND            // the socket could not be pinned to the home interface, or the gateway is not directly on it:
                       // nothing was sent
};

const char *NetResultName(NetResult r);

struct Cancel
{
    bool (*fn)(void *) = nullptr;
    void *ctx = nullptr;
    bool operator()() const { return fn && fn(ctx); }
};

class Transport
{
public:
    virtual ~Transport() {}
    // the home link from this computer's routing data; false (with why) when there is none
    virtual bool HomeLink(Link *out, std::string *why) = 0;
    // the search on that link until the deadline: description addresses of answers that came from the gateway itself
    // (at most kMaxAnswers)
    virtual NetResult Search(const Link &link, uint32_t deadlineMs, const Cancel &c, std::vector<std::string> *locations) = 0;
    // one request to the gateway and its complete reply (body at most bodyCap); NR_REFUSED_ADDR for any other address
    virtual NetResult Http(const Link &link, const HttpUrl &u, const std::string &request, size_t bodyCap, uint32_t deadlineMs,
                           const Cancel &c, HttpMsg *reply) = 0;
    // a monotonic clock in ms (the deadlines' clock)
    virtual uint32_t NowMs() = 0;
};

// the real one: sockets
class SocketTransport : public Transport
{
public:
    bool HomeLink(Link *out, std::string *why) override;
    NetResult Search(const Link &link, uint32_t deadlineMs, const Cancel &c, std::vector<std::string> *locations) override;
    NetResult Http(const Link &link, const HttpUrl &u, const std::string &request, size_t bodyCap, uint32_t deadlineMs,
                   const Cancel &c, HttpMsg *reply) override;
    uint32_t NowMs() override;

    // the interface that owns this computer's address `local` (its index and name), for a link built by hand (tests)
    static bool InterfaceOf(uint32_t local, Link *l);

    // the IPv4 addresses currently assigned to interfaces that may carry the invite code's home-network address: real
    // network hardware only (src/invite_code.h WindowsAdapterEligible / LinuxLinkEligible; read fresh, no network)
    static bool HomeAddresses(std::vector<uint32_t> *out, std::string *why);
};
} // namespace NetHelp

#endif
