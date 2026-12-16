// 2026-12-06: the co-op host's router helper (src/net_helper.h), the router exchange: UPnP (IGD) with the home link's
// gateway over a transport (src/net_helper_net.h). miniupnpc (BSD-3-Clause, src/third_party/miniupnpc, unmodified)
// parses the router's description and its control replies; the search, every request and every reply are this file's
// and the transport's own, with deadlines and size caps. Adapted in part from UA-Coop-Edition by Lukimator (commit
// 98e9c9e), GPL-2: the order of the exchange (search, addresses, mapping; delete at the end). What is done
// differently: only the gateway of the home link is talked to; the port is checked first and only an explicit "no such
// entry" (or an earlier run's own rule for this computer and port, taken over) lets an entry be added; every entry is read back (UDP, this port, this computer, enabled, a finite lease, our
// marker) before it counts; only an entry read back as ours is renewed or deleted, anything unsure is left to the lease.
// Runs on the helper's worker only (src/net_helper_worker.h). Built with UA_UPNP (src/CMakeLists.txt); the unit test
// builds it too (tests/net_helper_test.cpp).

#ifdef UA_UPNP   // (built with the router helper only: src/CMakeLists.txt)

#include "net_helper_upnp.h"

#include <cctype>
#include <cstdlib>
#include <cstring>
#include <random>

extern "C" {
#include "minixml.h"
}

namespace NetHelp
{
namespace
{
long ToLong(const std::string &s)
{
    size_t v = 0;
    return ParseCount(s, 10, 9, &v) ? (long)v : -1;
}
} // namespace

// ---- the router's XML as a small element tree (miniupnpc's minixml reads it; this keeps the nesting) ----
namespace
{
const size_t kMaxNodes = 512;    // elements in one reply or description at most
const size_t kMaxText = 4096;    // one element's text at most

// the parse's state: the tree, and the end of the text (to see whether a start tag closes itself)
struct XmlParse
{
    XmlTree *t;
    const char *end;
};

// a start tag that closes itself ("<a/>", "<u:AddPortMappingResponse xmlns:u=\"...\"/>"): minixml reports no end for
// it, so its own tag is read up to its '>' (outside quoted attribute values); a tag cut off before its '>' is not
bool SelfClosing(const char *p, const char *end)
{
    char quote = 0, last = 0;
    for ( ; p < end; p++ )
    {
        const char c = *p;
        if ( quote )
        {
            if ( c == quote )
                quote = 0;
            continue;
        }
        if ( c == '"' || c == '\'' )
            quote = c;
        else if ( c == '>' )
            return last == '/';
        else if ( c != ' ' && c != '\t' && c != '\r' && c != '\n' )
            last = c;
    }
    return false;
}

void XStart(void *d, const char *name, int l)
{
    XmlParse *ps = (XmlParse *)d;
    XmlTree *t = ps->t;
    if ( t->bad )
        return;
    if ( t->n.size() >= kMaxNodes || (t->open.empty() && !t->n.empty()) || l <= 0 || l > 128 )
    {
        t->bad = true;   // too many elements, a second root, a broken name
        return;
    }
    XmlNode x;
    x.name.assign(name, (size_t)l);   // (minixml gives a start tag's name without its prefix)
    x.parent = t->open.empty() ? -1 : t->open.back();
    if ( SelfClosing(name + l, ps->end) )
    {
        x.closed = true;   // complete as it stands; it holds nothing, and what follows is its sibling
        t->n.push_back(x);
        return;
    }
    t->n.push_back(x);
    t->open.push_back((int)t->n.size() - 1);
}

void XEnd(void *d, const char *name, int l)
{
    XmlTree *t = ((XmlParse *)d)->t;
    if ( t->bad )
        return;
    std::string nm(name, (size_t)std::max(0, l));
    const size_t colon = nm.find(':');
    if ( colon != std::string::npos )
        nm = nm.substr(colon + 1);   // (an end tag comes with its prefix)
    // elements left open inside it have no end tag of their own (a broken reply's): closed with it, never complete
    while ( !t->open.empty() && t->n[t->open.back()].name != nm )
        t->open.pop_back();
    if ( t->open.empty() )
    {
        t->bad = true;   // an end tag without its start
        return;
    }
    t->n[t->open.back()].closed = true;
    t->open.pop_back();
}

void XData(void *d, const char *s, int l)
{
    XmlTree *t = ((XmlParse *)d)->t;
    if ( t->bad || t->open.empty() || l <= 0 )
        return;
    std::string &x = t->n[t->open.back()].text;
    if ( x.size() + (size_t)l > kMaxText )
        t->bad = true;
    else
        x.append(s, (size_t)l);
}

std::string TrimWs(const std::string &s)
{
    const size_t b = s.find_first_not_of(" \t\r\n");
    if ( b == std::string::npos )
        return std::string();
    return s.substr(b, s.find_last_not_of(" \t\r\n") - b + 1);
}
} // namespace

XmlTree ParseXml(const std::string &body)
{
    XmlTree t;
    XmlParse ps{&t, body.data() + body.size()};
    xmlparser p;
    memset(&p, 0, sizeof(p));
    p.xmlstart = body.data();
    p.xmlsize = (int)body.size();
    p.data = &ps;
    p.starteltfunc = XStart;
    p.endeltfunc = XEnd;
    p.datafunc = XData;
    parsexml(&p);
    for ( XmlNode &x : t.n )
        x.text = TrimWs(x.text);
    return t;
}

std::vector<int> XmlChildren(const XmlTree &t, int parent, const std::string &name)
{
    std::vector<int> out;
    for ( size_t i = 0; i < t.n.size(); i++ )
        if ( t.n[i].parent == parent && (name.empty() || t.n[i].name == name) )
            out.push_back((int)i);
    return out;
}

// A control reply: a complete envelope (its root "Envelope", closed), exactly one Body in it, exactly one element in the
// Body. Success: 200 and that element is the action's response (closed); its fields are its own direct children only.
// A UPnP error: 500 and that element is the Fault, with detail / UPnPError / errorCode, the code digits only.
CallReply JudgeSoap(const HttpMsg &m, const std::string &action)
{
    CallReply r;
    const XmlTree t = ParseXml(m.body);
    if ( t.bad || t.n.empty() || t.n[0].name != "Envelope" || !t.n[0].closed )
        return r;   // cut off, not SOAP, or broken
    const std::vector<int> body = XmlChildren(t, 0, "Body");
    if ( body.size() != 1 || !t.n[body[0]].closed )
        return r;
    const std::vector<int> inner = XmlChildren(t, body[0], std::string());
    if ( inner.size() != 1 )
        return r;
    const int e = inner[0];
    if ( m.status == 200 && t.n[e].name == action + "Response" && t.n[e].closed )
    {
        for ( int c : XmlChildren(t, e, std::string()) )
            r.values.push_back(std::make_pair(t.n[c].name, t.n[c].text));
        r.kind = CALL_OK;
        return r;
    }
    if ( m.status == 500 && t.n[e].name == "Fault" )
    {
        const std::vector<int> detail = XmlChildren(t, e, "detail");
        const std::vector<int> err = detail.size() == 1 ? XmlChildren(t, detail[0], "UPnPError") : std::vector<int>();
        const std::vector<int> code = err.size() == 1 ? XmlChildren(t, err[0], "errorCode") : std::vector<int>();
        size_t v = 0;
        if ( code.size() == 1 && ParseCount(t.n[code[0]].text, 10, 4, &v) )
        {
            r.kind = CALL_FAULT;
            r.fault = (int)v;
        }
    }
    return r;
}

// the WAN connection services of a description, in document order, that are on the allowlist, with their control
// addresses made absolute; empty when the description is broken or any field this reads is longer than 127 characters
std::vector<std::pair<std::string, std::string>> DescriptionServices(const std::string &body, const std::string &location)
{
    std::vector<std::pair<std::string, std::string>> out;
    const XmlTree t = ParseXml(body);
    if ( t.bad || t.n.empty() )
        return out;
    for ( const XmlNode &x : t.n )
        if ( (x.name == "serviceType" || x.name == "controlURL" || x.name == "URLBase") && x.text.size() > 127 )
            return out;   // (a field the router's description should never have that long: the description is not used)
    const std::vector<int> bases = XmlChildren(t, 0, "URLBase");
    const std::string base = bases.size() == 1 && !t.n[bases[0]].text.empty() ? t.n[bases[0]].text : location;
    for ( size_t i = 0; i < t.n.size(); i++ )
    {
        if ( t.n[i].name != "service" )
            continue;
        const std::vector<int> type = XmlChildren(t, (int)i, "serviceType"), ctl = XmlChildren(t, (int)i, "controlURL");
        if ( type.size() != 1 || ctl.size() != 1 || !WanService(t.n[type[0]].text) || t.n[ctl[0]].text.empty() )
            continue;
        out.push_back(std::make_pair(t.n[type[0]].text, JoinUrl(base, t.n[ctl[0]].text)));
    }
    return out;
}

UpnpRouter::UpnpRouter(std::unique_ptr<Transport> t) : m_t(std::move(t))
{
    std::random_device rd;
    m_token = rd() ^ (uint32_t)m_t->NowMs();
}

bool UpnpRouter::Late(uint32_t deadline) const
{
    return (int32_t)(deadline - m_t->NowMs()) <= 0;
}

uint32_t UpnpRouter::Step(uint32_t deadline) const
{
    const uint32_t now = m_t->NowMs();
    const int32_t left = (int32_t)(deadline - now);
    return left <= 0 ? now : (uint32_t)left > kExchangeMs ? now + kExchangeMs : deadline;
}

// the gateway service: the search on the home link, then the first answer whose description (fetched from the
// gateway) names a WAN connection service whose control address is the gateway too
NetResult UpnpRouter::Find(uint32_t deadline, const Cancel &c)
{
    m_haveIgd = false;
    std::vector<std::string> locs;
    const uint32_t searchEnd = m_t->NowMs() + kSearchMs;
    NetResult nr = m_t->Search(m_link, (int32_t)(searchEnd - deadline) < 0 ? searchEnd : deadline, c, &locs);
    if ( nr != NR_OK )
        return nr;
    int skipped = 0;
    for ( const std::string &loc : locs )
    {
        HttpUrl du;
        if ( !OnGateway(loc, m_link.gateway, &du) )
        {
            skipped++;   // (the transport passes only the gateway's; checked again here)
            continue;
        }
        HttpMsg m;
        nr = m_t->Http(m_link, du, HttpGet(du), kDescCap, Step(deadline), c, &m);
        if ( nr == NR_CANCELLED || nr == NR_TIMEOUT || nr == NR_BIND )
            return nr;
        if ( nr != NR_OK || m.status != 200 )
            continue;
        for ( const auto &svc : DescriptionServices(m.body, loc) )
        {
            HttpUrl cu;
            if ( !OnGateway(svc.second, m_link.gateway, &cu) )
            {
                skipped++;   // a control address that is not the gateway's: nothing is sent there
                continue;
            }
            m_ctl = cu;
            m_service = svc.first;   // (an allowlisted service type: safe in the request's header and XML)
            m_haveIgd = true;
            m_note = "router found on the home link (" + std::to_string(locs.size()) + " answered, " + std::to_string(skipped) + " skipped)";
            return NR_OK;
        }
    }
    m_note = "no usable router on the home link (" + std::to_string(locs.size()) + " answered, " + std::to_string(skipped) +
             " not the gateway's or no gateway service)";
    return NR_CONNECT;
}

CallReply UpnpRouter::CallAction(const std::string &action, const std::vector<std::pair<std::string, std::string>> &args,
                                      uint32_t deadline, const Cancel &c)
{
    HttpMsg m;
    const NetResult nr = m_t->Http(m_link, m_ctl, SoapCall(m_ctl, m_service, action, args), kSoapCap, Step(deadline), c, &m);
    if ( nr != NR_OK )
    {
        CallReply out;
        out.net = nr;
        return out;
    }
    return JudgeSoap(m, action);
}

// the router's entry for our UDP port: 1 found (filled in), 0 explicitly none (error 714), -1 unknown
int UpnpRouter::ReadEntry(uint16_t port, uint32_t deadline, const Cancel &c, Entry *e, NetResult *nr)
{
    const CallReply r = CallAction("GetSpecificPortMappingEntry",
                                        {{"NewRemoteHost", ""}, {"NewExternalPort", std::to_string(port)}, {"NewProtocol", "UDP"}},
                                        deadline, c);
    *nr = r.net;
    if ( r.kind == CALL_FAULT )
        return r.fault == 714 ? 0 : -1;
    if ( r.kind != CALL_OK )
        return -1;
    auto value = [&r](const char *n) {
        for ( const auto &v : r.values )
            if ( v.first == n )
                return v.second;
        return std::string();
    };
    if ( value("NewInternalClient").empty() )
        return -1;   // an answer without the entry's fields
    e->client = value("NewInternalClient");
    e->internalPort = ToLong(value("NewInternalPort"));
    e->enabled = value("NewEnabled");
    e->lease = ToLong(value("NewLeaseDuration"));
    e->description = value("NewPortMappingDescription");
    return 1;
}

// remove an entry only if a read-back shows it ours (our marker, this computer, this port); unsure: left to the lease
bool UpnpRouter::RemoveIfOurs(uint32_t deadline, const Cancel &c)
{
    Entry e;
    NetResult nr = NR_OK;
    const int got = ReadEntry(m_port, deadline, c, &e, &nr);
    m_mapped = m_maybe = false;
    if ( got == 0 )
    {
        m_note = "nothing to remove: the router has no entry for the port";
        return false;
    }
    if ( got < 0 )
    {
        m_note = std::string("not removed: the entry could not be read back (") + NetResultName(nr) + "); the lease ends it";
        return false;
    }
    const Verdict v = Judge(e, IPv4Text(m_client), m_port, m_marker, m_lease);
    if ( v != V_OURS && v != V_OURS_BAD )
    {
        m_note = "not removed: the entry for the port is not ours";
        return false;
    }
    const CallReply r = CallAction("DeletePortMapping",
                                        {{"NewRemoteHost", ""}, {"NewExternalPort", std::to_string(m_port)}, {"NewProtocol", "UDP"}},
                                        deadline, c);
    m_note = r.kind == CALL_OK ? "UDP " + std::to_string(m_port) + " removed" : "the removal was not confirmed; the lease ends it";
    return r.kind == CALL_OK;
}

Reply UpnpRouter::Map(uint16_t port, uint32_t lease, uint32_t deadline, const Cancel &c, bool renewal)
{
    Reply r;
    r.lan = IPv4Text(m_link.local);
    // the internet address as the router reports it: the whole field must be one valid address, else none is shown
    const CallReply ext = CallAction("GetExternalIPAddress", {}, deadline, c);
    if ( ext.net == NR_CANCELLED )
        return Cancelled(r);
    if ( ext.kind == CALL_OK )
    {
        for ( const auto &v : ext.values )
            if ( v.first == "NewExternalIPAddress" && Classify(v.second) != ADDR_NONE )
                r.external = v.second;
    }
    // the port: only an explicit "no such entry" (or our own entry, or an earlier run's left behind) lets this add
    Entry e;
    NetResult nr = NR_OK;
    const int got = ReadEntry(port, deadline, c, &e, &nr);
    if ( nr == NR_CANCELLED )
        return Cancelled(r);
    if ( got < 0 )
    {
        m_note = std::string("the port's entry could not be read (") + NetResultName(nr) + "): nothing added";
        r.answer = nr == NR_BIND ? ANS_NOT_CONFINED : Late(deadline) || nr == NR_TIMEOUT ? ANS_TIMED_OUT : ANS_REFUSED;
        if ( renewal )
            r.answer = ANS_LOST;
        return r;
    }
    bool takenOver = false;
    if ( got == 1 )
    {
        const Verdict v = Judge(e, r.lan, port, m_marker, lease);
        if ( v == V_NOT_OURS && !renewal && Leftover(e, r.lan, port) )
            takenOver = true;   // an earlier run's rule for this computer and port: renewed below with the new marker
        else if ( v == V_OTHER_DEVICE || v == V_NOT_OURS )
        {
            m_note = v == V_OTHER_DEVICE ? "the router forwards the port to another device: left alone"
                                         : "the router has a rule for the port to this computer that is not ours: left alone";
            if ( renewal )
            {
                m_mapped = m_maybe = false;
                r.answer = ANS_LOST;
            }
            else
                r.answer = v == V_OTHER_DEVICE ? ANS_TAKEN : ANS_EXISTING;
            return r;
        }
        // ours (a renewal, or our earlier question's): renewed below
    }
    else if ( renewal )
    {
        m_mapped = m_maybe = false;
        m_note = "the router has no entry for the port any more";
        r.answer = ANS_LOST;
        return r;
    }
    if ( c() )
        return Cancelled(r);
    // add (or renew), marked as ours; from the moment it is sent it may be in place (a reply can be lost)
    m_port = port;
    m_client = m_link.local;
    m_lease = lease;
    m_maybe = true;
    const CallReply add = CallAction("AddPortMapping",
                                          {{"NewRemoteHost", ""}, {"NewExternalPort", std::to_string(port)}, {"NewProtocol", "UDP"},
                                           {"NewInternalPort", std::to_string(port)}, {"NewInternalClient", r.lan}, {"NewEnabled", "1"},
                                           {"NewPortMappingDescription", m_marker}, {"NewLeaseDuration", std::to_string(lease)}},
                                          deadline, c);
    if ( add.net == NR_CANCELLED )
        return Cancelled(r);
    if ( add.kind == CALL_FAULT )
    {
        // 718 conflict: another device's; 725 only permanent mappings: refused (none is asked for); others: refused
        m_note = "the mapping was refused: error " + std::to_string(add.fault);
        if ( renewal )
            return Lost(r);
        m_maybe = false;   // (a UPnP error: nothing was added)
        if ( takenOver )
        {
            // the earlier run's rule could not be renewed: it stays as it was, left alone (its lease ends it)
            m_note = "an earlier run's rule for the port could not be taken over (error " + std::to_string(add.fault) + "): left alone";
            r.answer = ANS_EXISTING;
            return r;
        }
        r.answer = add.fault == 718 ? ANS_TAKEN : ANS_REFUSED;
        return r;
    }
    // OK, or no usable reply (it may have been added): the read-back decides, within the question's own deadline and
    // cancel; given up or out of time from here on: one bounded reconciliation (TimedOutAfterAdd / Cancelled)
    if ( c() )
        return Cancelled(r);
    if ( Late(deadline) )
        return TimedOutAfterAdd(r, renewal);
    const int back = ReadEntry(port, deadline, c, &e, &nr);
    if ( nr == NR_CANCELLED )
        return Cancelled(r);
    if ( back < 0 && (nr == NR_TIMEOUT || Late(deadline)) )
        return TimedOutAfterAdd(r, renewal);
    const Verdict v = back == 1 ? Judge(e, r.lan, port, m_marker, lease) : V_NOT_OURS;
    if ( back == 1 && v == V_OURS )
    {
        m_mapped = true;
        m_maybe = false;
        r.leaseSecs = (uint32_t)e.lease;
        m_note = std::string(renewal ? "renewed" : takenOver ? "an earlier run's rule taken over" : "mapped") + " and read back: UDP " +
                 std::to_string(port) + " for " + std::to_string(e.lease) + " s" + (add.kind == CALL_OK ? "" : " (the add's own reply was lost)");
        if ( c() )
            return Cancelled(r);   // given up meanwhile: what was just added goes at once
        r.answer = ANS_OK;
        return r;
    }
    if ( back == 1 && v == V_OURS_BAD )
    {
        // ours, but disabled or permanent / longer than asked: removed again, never left like that
        m_note = "the entry read back with a permanent or longer lease, or disabled: removed";
        RemoveIfOurs(m_t->NowMs() + kRemoveMs, Cancel());
        r.answer = renewal ? ANS_LOST : ANS_REFUSED;
        return r;
    }
    if ( back == 0 || back == 1 )
    {
        // nothing of ours at the port: the router answered yes but did not set up what was asked (another external
        // port, or nothing); a rule at the port is not ours
        m_mapped = m_maybe = false;
        m_note = back == 0 ? "the router said yes, but has no entry for the port" : "the entry at the port is not ours after the add";
        r.answer = renewal ? ANS_LOST : ANS_UNVERIFIED;
        return r;
    }
    // the read-back failed: it may be ours; shown as not confirmed, cleaned up (if ours) when it ends
    m_note = std::string("the entry could not be read back (") + NetResultName(nr) + ")";
    if ( c() )
        return Cancelled(r);
    r.answer = renewal ? ANS_LOST : Late(deadline) ? ANS_TIMED_OUT : ANS_UNVERIFIED;
    return r;
}

// Given up (Off, the session's end, quit) or out of time after an add: one reconciliation within kRemoveMs, which fits
// the quit wait: a fresh read-back, and the delete only when it shows our entry; anything unsure is left to the lease.
Reply UpnpRouter::TimedOutAfterAdd(Reply r, bool renewal)
{
    RemoveIfOurs(m_t->NowMs() + kRemoveMs, Cancel());
    m_note = "no answer in time after the add (" + m_note + ")";
    r.answer = renewal ? ANS_LOST : ANS_TIMED_OUT;
    return r;
}

Reply UpnpRouter::Cancelled(Reply r)
{
    if ( m_mapped || m_maybe )
        RemoveIfOurs(m_t->NowMs() + kRemoveMs, Cancel());
    m_note = "the question was given up" + (m_note.empty() ? std::string() : " (" + m_note + ")");
    r.answer = ANS_CANCELLED;
    return r;
}

Reply UpnpRouter::Lost(Reply r)
{
    if ( m_mapped || m_maybe )
        RemoveIfOurs(m_t->NowMs() + kRemoveMs, Cancel());
    r.answer = ANS_LOST;
    return r;
}

Reply UpnpRouter::Ask(uint16_t port, uint32_t leaseSecs, bool (*cancelled)(void *), void *ctx)
{
    Cancel c;
    c.fn = cancelled;
    c.ctx = ctx;
    const uint32_t deadline = m_t->NowMs() + kAskLimitMs;
    Reply r;
    m_note.clear();
    if ( m_mapped || m_maybe )
        RemoveIfOurs(m_t->NowMs() + kRemoveMs, Cancel());   // (a new question never stacks on an older entry)
    m_token++;
    m_marker = Marker(m_token);
    std::string why;
    if ( !m_t->HomeLink(&m_link, &why) )
    {
        m_note = "no home link: " + why;
        r.answer = ANS_NO_ROUTER;
        return r;
    }
    const NetResult nr = Find(deadline, c);
    if ( nr == NR_CANCELLED )
        return Cancelled(r);
    if ( nr == NR_BIND )
    {
        m_note = "the exchange could not be pinned to the home interface: nothing sent";
        r.answer = ANS_NOT_CONFINED;
        return r;
    }
    if ( nr == NR_TIMEOUT || (nr != NR_OK && Late(deadline)) )
    {
        m_note = "no answer from the router in time";
        r.answer = ANS_TIMED_OUT;
        return r;
    }
    if ( nr != NR_OK )
    {
        r.answer = ANS_NO_ROUTER;
        return r;
    }
    return Map(port, leaseSecs, deadline, c, false);
}

Reply UpnpRouter::Renew(uint16_t port, uint32_t leaseSecs, bool (*cancelled)(void *), void *ctx)
{
    Cancel c;
    c.fn = cancelled;
    c.ctx = ctx;
    const uint32_t deadline = m_t->NowMs() + kAskLimitMs;
    Reply r;
    if ( !m_mapped || !m_haveIgd )
    {
        r.answer = ANS_LOST;
        return r;
    }
    // the home link again: the same gateway and the same address of this computer, else the old entry is left to
    // its lease (it names an address this computer no longer has) and the frame asks once more
    Link now;
    std::string why;
    if ( !m_t->HomeLink(&now, &why) || now != m_link )
    {
        m_note = "this computer's home link or address changed: the old entry is left to its lease";
        m_mapped = m_maybe = false;
        r.answer = ANS_LOST;
        return r;
    }
    return Map(port, leaseSecs, deadline, c, true);
}

bool UpnpRouter::Remove()
{
    if ( !m_mapped && !m_maybe )
        return false;
    if ( !m_haveIgd )
    {
        m_mapped = m_maybe = false;
        return false;
    }
    Link now;
    std::string why;
    if ( !m_t->HomeLink(&now, &why) || now != m_link )
    {
        m_mapped = m_maybe = false;
        m_note = "not removed: the home link changed; the lease ends it";
        return false;
    }
    return RemoveIfOurs(m_t->NowMs() + kRemoveMs, Cancel());
}

std::unique_ptr<Router> MakeRouterUpnp()
{
    return std::unique_ptr<Router>(new UpnpRouter(std::unique_ptr<Transport>(new SocketTransport())));
}
} // namespace NetHelp

#endif // UA_UPNP
