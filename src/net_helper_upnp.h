#ifndef UA_NET_HELPER_UPNP_H
#define UA_NET_HELPER_UPNP_H

// 2026-12-06: the co-op host's router helper (src/net_helper.h), the UPnP exchange with the home link's gateway over a
// transport (src/net_helper_net.h): the real sockets in the game, a stand-in router in tests and test builds.

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "net_helper.h"
#include "net_helper_net.h"

namespace NetHelp
{
// one control call, judged: a complete reply of the action, a complete UPnP error (its code), or nothing usable
enum CallKind : uint8_t
{
    CALL_OK = 0,
    CALL_FAULT,
    CALL_UNKNOWN
};

struct CallReply
{
    CallKind kind = CALL_UNKNOWN;
    int fault = 0;
    NetResult net = NR_OK;
    std::vector<std::pair<std::string, std::string>> values;
};

// the router's XML as elements (names without prefixes, their text trimmed, the parent of each); bad when broken,
// too big or with a second root
struct XmlNode
{
    std::string name;
    int parent = -1;
    std::string text;
    bool closed = false;
};
struct XmlTree
{
    std::vector<XmlNode> n;
    std::vector<int> open;
    bool bad = false;
};
XmlTree ParseXml(const std::string &body);
std::vector<int> XmlChildren(const XmlTree &t, int parent, const std::string &name);   // "" = every child element

CallReply JudgeSoap(const HttpMsg &m, const std::string &action);
// the description's allowlisted WAN connection services: (service type, absolute control address), in document order
std::vector<std::pair<std::string, std::string>> DescriptionServices(const std::string &body, const std::string &location);

class UpnpRouter : public Router
{
public:
    explicit UpnpRouter(std::unique_ptr<Transport> t);
    Reply Ask(uint16_t port, uint32_t leaseSecs, bool (*cancelled)(void *), void *ctx) override;
    Reply Renew(uint16_t port, uint32_t leaseSecs, bool (*cancelled)(void *), void *ctx) override;
    bool Remove() override;
    bool Holds() const override { return m_mapped || m_maybe; }
    std::string Note() const override { return m_note; }

    const std::string &MarkerText() const { return m_marker; }   // (tests)

private:
    bool Late(uint32_t deadline) const;
    uint32_t Step(uint32_t deadline) const;
    NetResult Find(uint32_t deadline, const Cancel &c);
    CallReply CallAction(const std::string &action, const std::vector<std::pair<std::string, std::string>> &args, uint32_t deadline,
                         const Cancel &c);
    int ReadEntry(uint16_t port, uint32_t deadline, const Cancel &c, Entry *e, NetResult *nr);
    bool RemoveIfOurs(uint32_t deadline, const Cancel &c);
    Reply Map(uint16_t port, uint32_t lease, uint32_t deadline, const Cancel &c, bool renewal);
    Reply Cancelled(Reply r);
    Reply TimedOutAfterAdd(Reply r, bool renewal);
    Reply Lost(Reply r);

    std::unique_ptr<Transport> m_t;
    Link m_link;
    bool m_haveIgd = false;
    HttpUrl m_ctl;
    std::string m_service;
    uint32_t m_token = 0;
    std::string m_marker;
    bool m_mapped = false;     // an entry read back as ours
    bool m_maybe = false;      // an add whose result is not known (cleaned up if a read-back shows it ours)
    uint16_t m_port = 0;
    uint32_t m_client = 0;
    uint32_t m_lease = 0;
    std::string m_note;
};

#ifdef UA_UPNP
std::unique_ptr<Router> MakeRouterUpnp();   // the real router: UpnpRouter over SocketTransport
#endif
} // namespace NetHelp

#endif
