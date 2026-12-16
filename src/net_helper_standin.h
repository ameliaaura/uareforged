#ifndef UA_NET_HELPER_STANDIN_H
#define UA_NET_HELPER_STANDIN_H

// 2026-12-06: stand-ins for the co-op host's router helper (src/net_helper.h), without any network:
//   - StandInRouter answers at the router interface (the worker's timing: slow answers, renewals, quit);
//   - StandInIgd is a home link with a gateway that answers the real exchange (src/net_helper_upnp.cpp) as an IGD
//     would: the search, its description, the control calls, its table of entries; with settings for every case the
//     helper must handle (refusal, no router, a slow router, private / carrier-grade / missing internet address, the
//     port taken by another device or by a rule of this computer that is not ours, a lost reply to the add with the
//     entry in place, another external port, a permanent lease, a failed renewal, a failed read-back at clean-up,
//     description or control addresses on another network, a rule an earlier run left behind). Its entries end when
//     their lease runs out, and a read gives the lease left, as a router does. It records every request and where it went.
// The unit test (tests/net_helper_test.cpp) uses both; a test build of the game uses StandInIgd under the real exchange
// when UA_TEST_ROUTER names its kinds (src/net_helper_game.cpp, UA_TEST_HOOKS only), so a scripted run never asks a
// real router. A list of kinds ("slow,refuse,none") answers each new question with the next kind (a renewal keeps it).

#include <algorithm>
#include <atomic>
#include <chrono>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "net_helper.h"
#ifdef UA_UPNP
#include "net_helper_upnp.h"
#endif

namespace NetHelp
{
class StandInRouter : public Router
{
public:
    enum Kind
    {
        SI_OK = 0,     // forwards; reports a public internet address
        SI_REFUSE,     // a router that refuses the mapping
        SI_NONE,       // nobody answers the search
        SI_SLOW,       // answers OK, but only after `delayMs` (the question may be given up first)
        SI_PRIVATE,    // forwards; reports a private internet address (another router in front of it)
        SI_SHARED,     // forwards; reports a carrier-grade address (100.64/10)
        SI_TAKEN,      // the port is forwarded to another device already
        SI_NOEXT,      // forwards; does not say its internet address
        SI_RENEW_FAIL  // forwards once, every renewal finds the entry gone
    };

    struct Step
    {
        Kind kind;
        uint32_t delayMs;
    };

    explicit StandInRouter(Kind k, uint32_t delayMs = 0) : m_kind(k), m_delayMs(delayMs) { m_steps.push_back(Step{k, delayMs}); }
    explicit StandInRouter(const std::vector<Step> &steps) : m_kind(steps.at(0).kind), m_delayMs(steps.at(0).delayMs), m_steps(steps) {}

    // "ok", "refuse", "none", "slow[:ms]", "private", "cgnat", "taken", "noext", "renewfail"; false: not a kind
    static bool KindOf(const std::string &s, Kind *k, uint32_t *delayMs)
    {
        *delayMs = 0;
        std::string name = s;
        const size_t colon = s.find(':');
        if ( colon != std::string::npos )
        {
            name = s.substr(0, colon);
            const std::string ms = s.substr(colon + 1);
            if ( ms.empty() || ms.size() > 6 || ms.find_first_not_of("0123456789") != std::string::npos )
                return false;
            *delayMs = (uint32_t)std::stoul(ms);
        }
        static const char *names[] = {"ok", "refuse", "none", "slow", "private", "cgnat", "taken", "noext", "renewfail"};
        for ( int i = 0; i < 9; i++ )
            if ( name == names[i] )
            {
                *k = (Kind)i;
                if ( *k == SI_SLOW && *delayMs == 0 )
                    *delayMs = 20000;
                return colon == std::string::npos || *k == SI_SLOW;
            }
        return false;
    }

    // a list of kinds separated by commas (at most 16); false: an entry is not a kind
    static bool Parse(const std::string &list, std::vector<Step> *out)
    {
        out->clear();
        size_t at = 0;
        while ( at <= list.size() && out->size() < 16 )
        {
            size_t end = list.find(',', at);
            if ( end == std::string::npos )
                end = list.size();
            Step s;
            if ( !KindOf(list.substr(at, end - at), &s.kind, &s.delayMs) )
                return false;
            out->push_back(s);
            at = end + 1;
        }
        return !out->empty() && at > list.size();
    }

    Reply Ask(uint16_t port, uint32_t leaseSecs, bool (*cancelled)(void *), void *ctx) override
    {
        if ( m_asks > 0 && !m_holds && m_at + 1 < m_steps.size() )
        {
            m_at++;   // a new question (not a renewal): the next kind of the list
            m_kind = m_steps[m_at].kind;
            m_delayMs = m_steps[m_at].delayMs;
        }
        m_asks++;
        Reply r;
        // the search takes a moment (as a real one does, shorter)
        const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(Search());
        while ( std::chrono::steady_clock::now() < until )
        {
            if ( cancelled && cancelled(ctx) )
                return Cancelled();
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        if ( m_kind == SI_NONE )
        {
            m_note = "stand-in: nobody answered the search";
            r.answer = ANS_NO_ROUTER;
            return r;
        }
        r.lan = "192.168.77.20";
        r.external = m_kind == SI_PRIVATE ? "10.20.30.40" : m_kind == SI_SHARED ? "100.72.1.9" : m_kind == SI_NOEXT ? "" : "203.0.113.9";
        if ( m_kind == SI_REFUSE )
        {
            m_note = "stand-in: the mapping was refused (error 501)";
            r.answer = ANS_REFUSED;
            return r;
        }
        if ( m_kind == SI_TAKEN )
        {
            m_note = "stand-in: the port is forwarded to another device";
            r.answer = ANS_TAKEN;
            return r;
        }
        if ( cancelled && cancelled(ctx) )
            return Cancelled();
        m_holds = true;
        m_port = port;
        r.answer = ANS_OK;
        r.leaseSecs = leaseSecs;
        m_note = "stand-in: UDP " + std::to_string(port) + " mapped for " + std::to_string(leaseSecs) + " s";
        return r;
    }

    Reply Renew(uint16_t port, uint32_t leaseSecs, bool (*cancelled)(void *), void *ctx) override
    {
        m_asks++;
        Reply r;
        if ( cancelled && cancelled(ctx) )
            return Cancelled();
        if ( m_kind == SI_RENEW_FAIL || !m_holds )
        {
            m_holds = false;
            m_note = "stand-in: the entry is gone at the renewal";
            r.answer = ANS_LOST;
            return r;
        }
        r.answer = ANS_OK;
        r.lan = "192.168.77.20";
        r.leaseSecs = leaseSecs;
        m_note = "stand-in: UDP " + std::to_string(port) + " renewed";
        return r;
    }

    bool Remove() override
    {
        if ( !m_holds )
            return false;
        m_holds = false;
        m_removes++;
        m_note = "stand-in: UDP " + std::to_string(m_port) + " removed";
        return true;
    }

    bool Holds() const override { return m_holds; }
    std::string Note() const override { return m_note; }

    int Asks() const { return m_asks; }
    int Removes() const { return m_removes; }

private:
    uint32_t Search() const { return m_kind == SI_SLOW ? m_delayMs : 50; }

    Reply Cancelled()
    {
        m_note = "stand-in: the question was given up";
        Reply r;
        r.answer = ANS_CANCELLED;
        return r;
    }

    Kind m_kind;
    uint32_t m_delayMs;
    std::vector<Step> m_steps;
    size_t m_at = 0;
    std::atomic<bool> m_holds{false};   // (read by a test while the worker runs)
    uint16_t m_port = 0;
    std::atomic<int> m_asks{0};
    std::atomic<int> m_removes{0};
    std::string m_note;
};

#ifdef UA_UPNP
// ---- a home link with an IGD gateway, answering the real exchange ----
class StandInIgd : public Transport
{
public:
    struct Rule
    {
        std::string client;
        long port = 0;
        std::string description;
        long lease = 0;
        bool enabled = true;
        bool timed = false;            // added through the exchange (or preset as such): ends when its lease runs out
        uint32_t untilMs = 0;          // ... at this time
    };

    struct Config
    {
        bool noLink = false;           // no home link (no default route)
        bool noAnswer = false;         // nobody answers the search
        std::string external = "203.0.113.9";   // (a documentation address: see NetHelp::StandInExternalPublic)
        bool descOffLink = false;      // the search answer names a description on another network
        bool ctlOffLink = false;       // the description names a control address on another network
        int addFault = 0;              // the add answers this UPnP error
        uint32_t slowMs = 0;           // every exchange takes this long (the deadline may pass first)
        bool otherPort = false;        // the add sets up another external port than asked
        bool lostAdd = false;          // the add is done, its reply is lost
        bool droppedAdd = false;       // the add is not done and its reply is lost
        bool permanent = false;        // the add stores a permanent entry
        bool renewFail = false;        // a second add for the same entry is refused (error 501)
        bool readFailAfterAdd = false; // after the first add, every read of the entry fails (no answer)
        bool entryUnknown = false;     // the entry check answers an error other than "no such entry"
        bool presetOther = false;      // a rule for the port to another device is there already
        bool presetMine = false;       // a rule for the port to this computer, not ours, is there already
        bool presetLeftover = false;   // an earlier run's rule for the port to this computer (our marker's form) is there
        bool bindFail = false;         // its sockets cannot be pinned to the home interface (nothing is sent)
        uint32_t slowReadMs = 0;       // after the first add, every read of the entry takes this long
        bool oddService = false;       // its description offers a service type that is not on the allowlist
    };

    static const uint32_t kGateway = 0xC0A84D01u;   // 192.168.77.1
    static const uint32_t kLocal = 0xC0A84D14u;     // 192.168.77.20

    explicit StandInIgd(const Config &c, uint16_t presetPort = 61234) : m_c(c)
    {
        if ( c.presetOther )
            m_rules[presetPort] = Rule{"192.168.77.99", presetPort, "a console", 3600, true};
        if ( c.presetMine )
            m_rules[presetPort] = Rule{"192.168.77.20", presetPort, "set up by hand", 0, true};
        if ( c.presetLeftover )
            m_rules[presetPort] = Rule{"192.168.77.20", presetPort, "UA Reforged co-op 0badc0de", 600, true, true, NowMs() + 600000u};
    }

    // "ok", "refuse", "none", "slow[:ms]", "private", "cgnat", "taken", "noext", "renewfail", "unverified" (another
    // external port), "existing" (a rule of this computer, not ours), "lostadd", "offlink" (control address on another
    // network), "offdesc" (description on another network), "permanent", "nolink", "readfail", "bindfail" (the home
    // interface cannot be pinned), "slowread[:ms]" (the read-back after the add is slow), "oddservice" (a service type
    // not on the allowlist), "leftover" (an earlier run's rule for this computer, as after a crash)
    static bool ConfigOf(const std::string &s, Config *c)
    {
        *c = Config();
        std::string name = s;
        uint32_t ms = 0;
        const size_t colon = s.find(':');
        if ( colon != std::string::npos )
        {
            name = s.substr(0, colon);
            const std::string t = s.substr(colon + 1);
            if ( (name != "slow" && name != "slowread") || t.empty() || t.size() > 6 || t.find_first_not_of("0123456789") != std::string::npos )
                return false;
            ms = (uint32_t)std::stoul(t);
        }
        if ( name == "ok" ) {}
        else if ( name == "refuse" ) c->addFault = 501;
        else if ( name == "none" ) c->noAnswer = true;
        else if ( name == "slow" ) c->slowMs = ms ? ms : 30000;
        else if ( name == "private" ) c->external = "10.20.30.40";
        else if ( name == "cgnat" ) c->external = "100.72.1.9";
        else if ( name == "noext" ) c->external = "";
        else if ( name == "taken" ) c->presetOther = true;
        else if ( name == "existing" ) c->presetMine = true;
        else if ( name == "renewfail" ) c->renewFail = true;
        else if ( name == "unverified" ) c->otherPort = true;
        else if ( name == "lostadd" ) c->lostAdd = true;
        else if ( name == "offlink" ) c->ctlOffLink = true;
        else if ( name == "offdesc" ) c->descOffLink = true;
        else if ( name == "permanent" ) c->permanent = true;
        else if ( name == "nolink" ) c->noLink = true;
        else if ( name == "readfail" ) c->readFailAfterAdd = true;
        else if ( name == "bindfail" ) c->bindFail = true;
        else if ( name == "slowread" ) c->slowReadMs = ms ? ms : 3000;
        else if ( name == "oddservice" ) c->oddService = true;
        else if ( name == "leftover" ) c->presetLeftover = true;
        else
            return false;
        return true;
    }

    bool HomeLink(Link *out, std::string *why) override
    {
        if ( m_c.noLink )
        {
            *why = "stand-in: no default route";
            return false;
        }
        out->gateway = kGateway;
        out->local = m_local;
        out->mask = 0xFFFFFF00u;
        out->ifindex = 7;
        out->iface = "standin0";
        return true;
    }

    NetResult Search(const Link &link, uint32_t deadlineMs, const Cancel &c, std::vector<std::string> *locations) override
    {
        locations->clear();
        if ( !Wait(50, deadlineMs, c) )
            return c() ? NR_CANCELLED : NR_TIMEOUT;
        if ( link.gateway != kGateway )
            return NR_REFUSED_ADDR;
        if ( m_c.bindFail )
            return NR_BIND;   // (as the real transport: before anything is sent)
        if ( !m_c.noAnswer )
            locations->push_back(m_c.descOffLink ? "http://10.9.9.9:5000/rootDesc.xml" : "http://192.168.77.1:5000/rootDesc.xml");
        return NR_OK;
    }

    NetResult Http(const Link &link, const HttpUrl &u, const std::string &request, size_t bodyCap, uint32_t deadlineMs, const Cancel &c,
                   HttpMsg *reply) override
    {
        if ( m_c.bindFail )
            return NR_BIND;   // (before anything is sent: not counted as a request)
        if ( c() )
            return NR_CANCELLED;
        m_requests++;
        if ( u.ip != link.gateway || u.ip != kGateway )
        {
            m_elsewhere++;   // (the real transport refuses these too; the exchange must never get here)
            return NR_REFUSED_ADDR;
        }
        if ( m_c.slowMs && !Wait(m_c.slowMs, deadlineMs, c) )
            return c() ? NR_CANCELLED : NR_TIMEOUT;
        (void)bodyCap;
        if ( request.compare(0, 4, "GET ") == 0 )
        {
            reply->status = 200;
            reply->body = Description();
            return NR_OK;
        }
        const std::string action = Between(request, "#", "\"");
        m_actions.push_back(action);
        const long port = ToLong(Tag(request, "NewExternalPort"));
        if ( action == "GetExternalIPAddress" )
            return Ok(reply, action, "<NewExternalIPAddress>" + m_c.external + "</NewExternalIPAddress>");
        if ( action == "GetSpecificPortMappingEntry" )
        {
            if ( m_c.entryUnknown )
                return Fault(reply, 501);
            if ( m_c.readFailAfterAdd && m_added > 0 )
                return NR_TIMEOUT;
            if ( m_c.slowReadMs && m_added > 0 && !Wait(m_c.slowReadMs, deadlineMs, c) )
                return c() ? NR_CANCELLED : NR_TIMEOUT;
            std::lock_guard<std::mutex> g(m_mx);
            Lapse();
            auto it = m_rules.find(port);
            if ( it == m_rules.end() )
                return Fault(reply, 714);
            const Rule &r = it->second;
            long lease = r.lease;
            if ( r.timed )   // the lease left, in whole seconds rounded up
                lease = (long)(((uint32_t)(r.untilMs - NowMs()) + 999u) / 1000u);
            return Ok(reply, action, "<NewInternalPort>" + std::to_string(r.port) + "</NewInternalPort><NewInternalClient>" + r.client +
                      "</NewInternalClient><NewEnabled>" + (r.enabled ? "1" : "0") + "</NewEnabled><NewPortMappingDescription>" +
                      r.description + "</NewPortMappingDescription><NewLeaseDuration>" + std::to_string(lease) + "</NewLeaseDuration>");
        }
        if ( action == "AddPortMapping" )
        {
            if ( m_c.addFault )
                return Fault(reply, m_c.addFault);
            if ( (m_c.renewFail && m_added > 0) || m_failAdds )
                return Fault(reply, 501);
            if ( m_c.droppedAdd )
            {
                m_dropped++;
                return NR_CUT;
            }
            std::lock_guard<std::mutex> g(m_mx);
            Lapse();
            auto it = m_rules.find(port);
            if ( it != m_rules.end() && it->second.client != Tag(request, "NewInternalClient") )
                return Fault(reply, 718);
            m_added++;
            Rule r{Tag(request, "NewInternalClient"), ToLong(Tag(request, "NewInternalPort")), Tag(request, "NewPortMappingDescription"),
                   m_c.permanent ? 0 : ToLong(Tag(request, "NewLeaseDuration")), Tag(request, "NewEnabled") == "1"};
            if ( r.lease > 0 )
            {
                r.timed = true;   // (the same client's add of an existing entry replaces it: a new lease, as a router does)
                r.untilMs = NowMs() + (uint32_t)r.lease * 1000u;
            }
            m_rules[m_c.otherPort ? port + 1 : port] = r;
            if ( m_c.lostAdd && m_added == 1 )
                return NR_CUT;
            return Ok(reply, action, "");
        }
        if ( action == "DeletePortMapping" )
        {
            m_deletes++;
            std::lock_guard<std::mutex> g(m_mx);
            Lapse();
            if ( m_rules.erase(port) == 0 )
                return Fault(reply, 714);
            return Ok(reply, action, "");
        }
        return Fault(reply, 401);
    }

    uint32_t NowMs() override
    {
        return (uint32_t)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    // (tests) the router's table, what was asked, and how often anything was meant for another address
    std::map<long, Rule> &Rules() { return m_rules; }
    int Requests() const { return m_requests; }
    int Elsewhere() const { return m_elsewhere; }
    int Deletes() const { return m_deletes; }
    const std::vector<std::string> &Actions() const { return m_actions; }
    void SetLocal(uint32_t l) { m_local = l; }   // this computer's address changes (a renewal must notice)
    void SetReadFail(bool on) { m_c.readFailAfterAdd = on; }
    // (tests, from another thread while a worker runs) the table under its lock, the adds, entries ended by their lease
    bool Has(long port, std::string *description = nullptr)
    {
        std::lock_guard<std::mutex> g(m_mx);
        Lapse();
        auto it = m_rules.find(port);
        if ( it == m_rules.end() )
            return false;
        if ( description )
            *description = it->second.description;
        return true;
    }
    int Adds() const { return m_added; }
    int DroppedAdds() const { return m_dropped; }
    int Lapsed() const { return m_lapsed; }
    void SetFailAdds(bool on) { m_failAdds = on; }   // every add from now on is refused (error 501)
    void Forget(long port)   // the entry is gone (the router restarted)
    {
        std::lock_guard<std::mutex> g(m_mx);
        m_rules.erase(port);
    }

private:
    // entries whose lease ran out are gone (under m_mx)
    void Lapse()
    {
        const uint32_t now = NowMs();
        for ( auto it = m_rules.begin(); it != m_rules.end(); )
        {
            if ( it->second.timed && (int32_t)(it->second.untilMs - now) <= 0 )
            {
                it = m_rules.erase(it);
                m_lapsed++;
            }
            else
                ++it;
        }
    }

    bool Wait(uint32_t ms, uint32_t deadlineMs, const Cancel &c)
    {
        const uint32_t until = NowMs() + ms;
        for ( ;; )
        {
            if ( c() )
                return false;
            const uint32_t now = NowMs();
            if ( (int32_t)(until - now) <= 0 )
                return true;
            if ( (int32_t)(deadlineMs - now) <= 0 )
                return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }

    std::string Description() const
    {
        const std::string ctl = m_c.ctlOffLink ? "http://192.168.50.1:5000/ctl/IPConn" : "/ctl/IPConn";
        return "<?xml version=\"1.0\"?><root xmlns=\"urn:schemas-upnp-org:device-1-0\"><device>"
               "<deviceType>urn:schemas-upnp-org:device:InternetGatewayDevice:1</deviceType><deviceList><device>"
               "<deviceType>urn:schemas-upnp-org:device:WANDevice:1</deviceType><deviceList><device>"
               "<deviceType>urn:schemas-upnp-org:device:WANConnectionDevice:1</deviceType><serviceList><service>"
               "<serviceType>" + std::string(m_c.oddService ? "urn:schemas-upnp-org:service:WANIPConnection:3" :
                                              "urn:schemas-upnp-org:service:WANIPConnection:1") + "</serviceType>"
               "<serviceId>urn:upnp-org:serviceId:WANIPConn1</serviceId><controlURL>" + ctl + "</controlURL>"
               "<eventSubURL>/evt/IPConn</eventSubURL><SCPDURL>/WANIPCn.xml</SCPDURL></service></serviceList>"
               "</device></deviceList></device></deviceList></device></root>";
    }

    static std::string Between(const std::string &s, const std::string &a, const std::string &b)
    {
        const size_t i = s.find(a);
        if ( i == std::string::npos )
            return std::string();
        const size_t j = s.find(b, i + a.size());
        return j == std::string::npos ? std::string() : s.substr(i + a.size(), j - i - a.size());
    }

    static std::string Tag(const std::string &s, const std::string &name)
    {
        return Between(s, "<" + name + ">", "</" + name + ">");
    }

    static long ToLong(const std::string &s)
    {
        if ( s.empty() || s.size() > 9 || s.find_first_not_of("0123456789") != std::string::npos )
            return -1;
        return std::stol(s);
    }

    static NetResult Ok(HttpMsg *m, const std::string &action, const std::string &fields)
    {
        m->status = 200;
        // (a reply without fields as MiniUPnPd writes it: one self-closing element)
        m->body = "<?xml version=\"1.0\"?><s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\"><s:Body><u:" + action +
                  "Response xmlns:u=\"urn:schemas-upnp-org:service:WANIPConnection:1\"" +
                  (fields.empty() ? std::string("/>") : ">" + fields + "</u:" + action + "Response>") + "</s:Body></s:Envelope>";
        return NR_OK;
    }

    static NetResult Fault(HttpMsg *m, int code)
    {
        m->status = 500;
        m->body = "<?xml version=\"1.0\"?><s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\"><s:Body><s:Fault>"
                  "<faultcode>s:Client</faultcode><faultstring>UPnPError</faultstring><detail><UPnPError xmlns=\"urn:schemas-upnp-org:control-1-0\">"
                  "<errorCode>" + std::to_string(code) + "</errorCode><errorDescription>x</errorDescription></UPnPError></detail>"
                  "</s:Fault></s:Body></s:Envelope>";
        return NR_OK;
    }

    Config m_c;
    uint32_t m_local = kLocal;
    std::map<long, Rule> m_rules;
    std::mutex m_mx;
    std::atomic<int> m_added{0};
    std::atomic<int> m_dropped{0};
    std::atomic<int> m_lapsed{0};
    std::atomic<bool> m_failAdds{false};
    int m_requests = 0;
    int m_elsewhere = 0;
    int m_deletes = 0;
    std::vector<std::string> m_actions;
};

// a list of stand-in gateways, one per new question (the game's UA_TEST_ROUTER list); a renewal and a removal go to the
// gateway of the question they belong to
class StandInSequence : public Router
{
public:
    static bool Parse(const std::string &list, std::vector<StandInIgd::Config> *out)
    {
        out->clear();
        size_t at = 0;
        while ( at <= list.size() && out->size() < 16 )
        {
            size_t end = list.find(',', at);
            if ( end == std::string::npos )
                end = list.size();
            StandInIgd::Config c;
            if ( !StandInIgd::ConfigOf(list.substr(at, end - at), &c) )
                return false;
            out->push_back(c);
            at = end + 1;
        }
        return !out->empty() && at > list.size();
    }

    StandInSequence(const std::vector<StandInIgd::Config> &configs, uint16_t port) : m_configs(configs), m_port(port) {}

    Reply Ask(uint16_t port, uint32_t leaseSecs, bool (*cancelled)(void *), void *ctx) override
    {
        if ( m_router && m_router->Holds() )
            m_router->Remove();
        const StandInIgd::Config &c = m_configs[std::min(m_next, m_configs.size() - 1)];
        m_next++;
        m_router.reset(new UpnpRouter(std::unique_ptr<Transport>(new StandInIgd(c, m_port))));
        return m_router->Ask(port, leaseSecs, cancelled, ctx);
    }
    Reply Renew(uint16_t port, uint32_t leaseSecs, bool (*cancelled)(void *), void *ctx) override
    {
        if ( !m_router )
        {
            Reply r;
            r.answer = ANS_LOST;
            return r;
        }
        return m_router->Renew(port, leaseSecs, cancelled, ctx);
    }
    bool Remove() override { return m_router && m_router->Remove(); }
    bool Holds() const override { return m_router && m_router->Holds(); }
    std::string Note() const override { return m_router ? "stand-in gateway: " + m_router->Note() : std::string(); }

private:
    std::vector<StandInIgd::Config> m_configs;
    uint16_t m_port;
    size_t m_next = 0;
    std::unique_ptr<UpnpRouter> m_router;
};
#endif // UA_UPNP
} // namespace NetHelp

#endif
