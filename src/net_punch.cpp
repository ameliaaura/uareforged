// Joining without router setup: looking the STUN servers' names up off the game's thread (src/net_punch.h).

#include "net_punch.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <thread>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#endif

namespace NetPunch
{

struct Lookup::State
{
    std::atomic<bool> done{false};
    std::vector<ServerName> names;
    std::vector<ZNDNet::Stun::Probe::Server> result;   // written by the thread before `done`
};

bool ResolveIPv4(const std::string &host, uint32_t *ip)
{
    if ( !NameOk(host) )
        return false;
#ifdef _WIN32
    static bool wsa = false;
    if ( !wsa )
    {
        WSADATA d;
        wsa = WSAStartup(MAKEWORD(2, 2), &d) == 0;   // (counted: the game's own network library has started it too)
    }
#endif
    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    struct addrinfo *res = nullptr;
    if ( getaddrinfo(host.c_str(), nullptr, &hints, &res) != 0 || !res )
        return false;
    bool ok = false;
    for ( struct addrinfo *a = res; a && !ok; a = a->ai_next )
        if ( a->ai_family == AF_INET && a->ai_addr )
        {
            const struct sockaddr_in *sin = (const struct sockaddr_in *)a->ai_addr;
            const uint8_t *b = (const uint8_t *)&sin->sin_addr.s_addr;
            *ip = (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3];
            ok = *ip != 0;
        }
    freeaddrinfo(res);
    return ok;
}

void Lookup::Start(const std::vector<ServerName> &names)
{
    std::shared_ptr<State> s = std::make_shared<State>();
    s->names.assign(names.begin(), names.begin() + std::min(names.size(), (size_t)kMaxServers));
    state = s;
    std::thread([s]() {
        std::vector<ZNDNet::Stun::Probe::Server> out;
        for ( const ServerName &n : s->names )
        {
            ZNDNet::Stun::Probe::Server v;
            uint32_t ip = 0;
            if ( ResolveIPv4(n.host, &ip) )
            {
                v.ip = ip;
                v.port = n.port;
            }
            out.push_back(v);
        }
        s->result = out;
        s->done = true;
    }).detach();
}

bool Lookup::Done() const
{
    return state && state->done;
}

std::vector<ZNDNet::Stun::Probe::Server> Lookup::Result() const
{
    if ( !Done() )
        return std::vector<ZNDNet::Stun::Probe::Server>();
    return state->result;
}

}
