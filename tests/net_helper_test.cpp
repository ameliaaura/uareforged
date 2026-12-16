// The co-op host's router helper (src/net_helper.h): its decisions, its HTTP judgement, the UPnP exchange against a
// stand-in gateway (src/net_helper_standin.h) for every case it must handle, the socket transport against a loopback
// server (slow drip, oversized replies, cut-off replies, a closed connection, an address that is not the gateway's,
// cancel), and the worker. No game data; the only network is this computer's loopback.
//   c++ -Wall -DUA_UPNP -Isrc -Isrc/third_party/miniupnpc/src -x c src/third_party/miniupnpc/src/minixml.c
//       -x none tests/net_helper_test.cpp src/net_helper_upnp.cpp src/net_helper_net.cpp -pthread
//       -o net_helper_test          (Windows: -static ... -lws2_32 -liphlpapi; the exact lines are in .github/workflows/build.yml)

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET TSock;
#define T_BAD INVALID_SOCKET
static void TClose(TSock s) { closesocket(s); }
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int TSock;
#define T_BAD (-1)
static void TClose(TSock s) { close(s); }
#endif

#include "net_helper.h"
#include "net_helper_http.h"
#include "net_helper_net.h"
#include "net_helper_standin.h"
#include "net_helper_upnp.h"
#include "net_helper_worker.h"

using namespace NetHelp;

static int g_checks = 0, g_failed = 0;

static void Check(bool ok, const char *what, const std::string &detail = std::string())
{
    g_checks++;
    if ( !ok )
    {
        g_failed++;
        printf("FAIL: %s %s\n", what, detail.c_str());
    }
}

static uint32_t Ms()
{
    return (uint32_t)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// ---------------------------------------------------------------------------------------------------------- pure parts
static void Addresses()
{
    struct { const char *ip; AddrKind k; } cases[] = {
        {"8.8.8.8", ADDR_PUBLIC}, {"1.1.1.1", ADDR_PUBLIC},
        {"10.0.0.1", ADDR_PRIVATE}, {"10.255.255.255", ADDR_PRIVATE},
        {"172.16.0.1", ADDR_PRIVATE}, {"172.31.255.254", ADDR_PRIVATE}, {"172.15.0.1", ADDR_PUBLIC}, {"172.32.0.1", ADDR_PUBLIC},
        {"192.168.1.1", ADDR_PRIVATE}, {"192.169.1.1", ADDR_PUBLIC},
        {"100.64.0.1", ADDR_SHARED}, {"100.127.255.255", ADDR_SHARED}, {"100.63.255.255", ADDR_PUBLIC}, {"100.128.0.0", ADDR_PUBLIC},
        {"127.0.0.1", ADDR_OTHER}, {"0.0.0.0", ADDR_OTHER}, {"169.254.3.4", ADDR_OTHER}, {"224.0.0.1", ADDR_OTHER},
        {"255.255.255.255", ADDR_OTHER}, {"192.0.0.8", ADDR_OTHER}, {"198.18.0.1", ADDR_OTHER}, {"198.19.255.1", ADDR_OTHER},
        {"198.20.0.1", ADDR_PUBLIC},
        // the documentation ranges: never shown as an internet address
        {"192.0.2.5", ADDR_OTHER}, {"198.51.100.7", ADDR_OTHER}, {"203.0.113.45", ADDR_OTHER}, {"203.0.114.1", ADDR_PUBLIC},
        {"", ADDR_NONE}, {"1.2.3", ADDR_NONE}, {"1.2.3.4.5", ADDR_NONE}, {"256.1.1.1", ADDR_NONE}, {"01.2.3.4", ADDR_NONE},
        {"1..2.3", ADDR_NONE}, {"a.b.c.d", ADDR_NONE}, {" 1.2.3.4", ADDR_NONE}, {"1.2.3.4 ", ADDR_NONE}, {"1.2.3.", ADDR_NONE},
        {"::1", ADDR_NONE}, {"1234.1.1.1", ADDR_NONE},
        // a field longer than an address whose first 15 characters are one: not an address (no truncation)
        {"203.0.113.91234", ADDR_NONE}, {"203.0.113.9xyz", ADDR_NONE}, {"203.0.113.9\n", ADDR_NONE},
    };
    for ( const auto &c : cases )
        Check(Classify(c.ip) == c.k, "address class", c.ip);
    Check(IPv4Value("192.168.77.1") == 0xC0A84D01u && IPv4Text(0xC0A84D01u) == "192.168.77.1", "address as a number and back");
    // test builds' stand-in router reports 203.0.113.9: only while it answers does that range count as public
    Check(Classify("203.0.113.9") == ADDR_OTHER, "the stand-in's address: not public by default");
    StandInExternalPublic() = true;
    Check(Classify("203.0.113.9") == ADDR_PUBLIC && Classify("192.0.2.5") == ADDR_OTHER && Classify("198.51.100.7") == ADDR_OTHER &&
          Classify("10.0.0.1") == ADDR_PRIVATE, "with a stand-in: 203.0.113/24 public, nothing else changes");
    StandInExternalPublic() = false;
}

static void Urls()
{
    const uint32_t gw = IPv4Value("192.168.1.1");
    struct { const char *url; bool ok; } urls[] = {
        {"http://192.168.1.1:5000/rootDesc.xml", true}, {"http://192.168.1.1/ctl/IPConn", true}, {"http://192.168.1.1", true},
        {"http://192.168.1.1/", true}, {"http://192.168.1.1:80/x?y=1", true},
        // another host on a private network (a VPN, a second routed network): never
        {"http://192.168.1.2:5000/x", false}, {"http://10.0.0.138/ctl", false}, {"http://172.20.1.1:49152/x", false},
        {"http://203.0.113.9/x", false}, {"http://100.64.0.1/x", false}, {"http://127.0.0.1:5000/x", false},
        // the forms another parser may read as a different host: never
        {"http://192.168.1.1?x/", false}, {"http://192.168.1.1#x", false}, {"http://192.168.1.1@10.0.0.1/x", false},
        {"http://user@192.168.1.1/x", false}, {"http://192.168.1.1.evil/x", false}, {"http://router.lan/x", false},
        {"http://[fe80::1]/x", false}, {"http://192.168.1.1%2f/x", false}, {"http://192.168.001.1/x", false},
        {"http://192.168.1.1:0/x", false}, {"http://192.168.1.1:70000/x", false}, {"http://192.168.1.1:80x/x", false},
        {"http://192.168.1.1:/x", false}, {"http://192.168.1.1 /x", false}, {"http://192.168.1.1/a b", false},
        {"https://192.168.1.1/x", false}, {"ftp://192.168.1.1/x", false}, {"HTTP://192.168.1.1/x", false}, {"", false}, {"http://", false},
        {"http://192.168.1.1/\r\nHost: evil", false}, {"http://192.168.1.1/x#frag", false}, {"http://192.168.1.1:080/x", false},
        {"http://192.168.1.1:00080/x", false},
    };
    for ( const auto &u : urls )
        Check(OnGateway(u.url, gw) == u.ok, "the gateway's address only", u.url);
    Check(!OnGateway("http://192.168.1.1/x", 0), "no gateway: nothing");
    HttpUrl p;
    Check(ParseHttpUrl("http://192.168.1.1:5000/ctl/IPConn", &p) && p.ip == gw && p.port == 5000 && p.path == "/ctl/IPConn", "parsed parts");
    Check(ParseHttpUrl("http://192.168.1.1", &p) && p.port == 80 && p.path == "/", "default port and path");
    Check(!ParseHttpUrl(std::string("http://192.168.1.1/") + std::string(300, 'a'), &p), "too long");
    Check(JoinUrl("http://192.168.1.1:5000/rootDesc.xml", "/ctl/IPConn") == "http://192.168.1.1:5000/ctl/IPConn", "relative to the root");
    Check(JoinUrl("http://192.168.1.1:5000/dev/rootDesc.xml", "ctl/IPConn") == "http://192.168.1.1:5000/dev/ctl/IPConn", "relative to the folder");
    Check(JoinUrl("http://192.168.1.1:5000/rootDesc.xml", "http://10.9.9.9/ctl") == "http://10.9.9.9/ctl", "absolute stays (and is refused)");
}

static void Http()
{
    HttpMsg m;
    const std::string ok = "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nhello";
    Check(HttpCheck(ok, 100, false, &m) == HP_DONE && m.status == 200 && m.body == "hello", "complete by its length");
    Check(HttpCheck(ok.substr(0, ok.size() - 2), 100, false, &m) == HP_MORE, "not yet complete");
    Check(HttpCheck(ok.substr(0, ok.size() - 2), 100, true, &m) == HP_BAD, "cut off before its length");
    Check(HttpCheck("HTTP/1.1 200 OK\r\nContent-Length: 5000000\r\n\r\nx", 65536, false, &m) == HP_TOO_BIG, "a declared body past the cap");
    Check(HttpCheck("HTTP/1.1 200 OK\r\nX: " + std::string(kHeaderCap + 10, 'a'), 65536, false, &m) == HP_TOO_BIG, "a header past the cap");
    Check(HttpCheck("HTTP/1.1 200 OK\r\n\r\n" + std::string(70000, 'a'), 65536, false, &m) == HP_TOO_BIG, "a body without length past the cap");
    Check(HttpCheck("HTTP/1.1 200 OK\r\n\r\nabc", 100, false, &m) == HP_MORE, "no length: complete only when closed");
    Check(HttpCheck("HTTP/1.1 200 OK\r\n\r\nabc", 100, true, &m) == HP_DONE && m.body == "abc", "no length, closed");
    const std::string ch = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n3\r\nabc\r\n2;x\r\nde\r\n0\r\n\r\n";
    Check(HttpCheck(ch, 100, false, &m) == HP_DONE && m.body == "abcde", "chunked");
    Check(HttpCheck(ch.substr(0, ch.size() - 7), 100, true, &m) == HP_BAD, "chunked, cut off before its last chunk");
    Check(HttpCheck("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nFFFFF\r\n", 65536, false, &m) == HP_TOO_BIG, "a chunk past the cap");
    Check(HttpCheck("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nzz\r\n", 100, false, &m) == HP_BAD, "a broken chunk size");
    Check(HttpCheck("HTTP/1.1 200 OK\r\nContent-Length: 5\r\nContent-Length: 6\r\n\r\nhello", 100, false, &m) == HP_BAD, "two lengths");
    Check(HttpCheck("HTTP/1.1 200 OK\r\nContent-Length: -5\r\n\r\nhello", 100, false, &m) == HP_BAD, "a bad length");
    Check(HttpCheck("SSH-2.0 hello\r\n\r\n", 100, false, &m) == HP_BAD, "not HTTP");
    Check(HttpCheck("HTTP/1.1 2x0 OK\r\n\r\n", 100, true, &m) == HP_BAD, "a bad status");
    Check(HttpCheck("HTTP/1.1 200 OK\r\nContent-Length: 5\r\n X-Folded: y\r\n\r\nhello", 100, false, &m) == HP_BAD, "a folded header line");
    Check(HttpCheck("HTTP/1.1 200 OK\r\nBad Name: y\r\nContent-Length: 5\r\n\r\nhello", 100, false, &m) == HP_BAD, "a header name with a space");
    Check(HttpCheck("HTTP/1.1 200 OK\r\n: y\r\nContent-Length: 5\r\n\r\nhello", 100, false, &m) == HP_BAD, "an empty header name");
    Check(HttpCheck("HTTP/1.1 200 OK\r\nContent-Length: 5\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhello\r\n0\r\n\r\n", 100, false, &m)
          == HP_BAD, "a length and chunks at once");
    Check(HttpCheck("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2\r\nab\r\n0\r\nX-T: 1\r\n\r\n", 100, false, &m) == HP_DONE &&
          m.body == "ab", "a chunked reply with a trailer");
    Check(HttpCheck("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n0\r\n" + std::string(2000, 'a'), 100, false, &m) == HP_BAD,
          "a trailer past its limit");
    Check(HttpCheck("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nFFFFFFFF\r\n", 100, false, &m) == HP_TOO_BIG,
          "the largest chunk size: past the cap (by subtraction, no wrap)");
    HttpUrl u;
    ParseHttpUrl("http://192.168.1.1:5000/ctl", &u);
    const std::string call = SoapCall(u, "urn:schemas-upnp-org:service:WANIPConnection:1", "AddPortMapping", {{"NewPortMappingDescription", "a<b"}});
    Check(call.find("POST /ctl HTTP/1.1\r\nHost: 192.168.1.1:5000\r\n") == 0 && call.find("a&lt;b") != std::string::npos &&
          call.find("SOAPAction: \"urn:schemas-upnp-org:service:WANIPConnection:1#AddPortMapping\"") != std::string::npos, "a control call");
    Check(SsdpLocation("HTTP/1.1 200 OK\r\nST: x\r\nLocation:  http://192.168.1.1:5000/r.xml \r\n\r\n") == "http://192.168.1.1:5000/r.xml", "search answer");
    Check(SsdpLocation("NOTIFY * HTTP/1.1\r\nLOCATION: http://192.168.1.1/x\r\n\r\n").empty(), "not an answer");
    Check(SsdpLocation("HTTP/1.1 404 Not Found\r\nLOCATION: http://192.168.1.1/x\r\n\r\n").empty(), "a search answer that is not a 200");
    Check(SsdpLocation("HTTP/1.1 200 OK\r\nLOCATION: http://192.168.1.1/x\r\n" + std::string(kMaxDatagram, 'a')).empty(), "an answer past its size");
    // the SOAP judgement: a complete envelope; the action's response, or a UPnP error
    HttpMsg s;
    s.status = 200;
    s.body = "<s:Envelope><s:Body><u:AddPortMappingResponse></u:AddPortMappingResponse></s:Body></s:Envelope>";
    Check(JudgeSoap(s, "AddPortMapping").kind == CALL_OK, "a complete reply of the action");
    Check(JudgeSoap(s, "DeletePortMapping").kind == CALL_UNKNOWN, "a reply of another action is no answer");
    s.body = "<s:Envelope><s:Body><u:AddPortMappingResponse></u:AddPortMappingResponse></s:Body>";
    Check(JudgeSoap(s, "AddPortMapping").kind == CALL_UNKNOWN, "an envelope not closed is no answer");
    s.body = "<html>router error page</html>";
    Check(JudgeSoap(s, "AddPortMapping").kind == CALL_UNKNOWN, "an error page is no answer");
    s.status = 500;
    s.body = "<s:Envelope><s:Body><s:Fault><detail><UPnPError><errorCode>718</errorCode></UPnPError></detail></s:Fault></s:Body></s:Envelope>";
    const CallReply f = JudgeSoap(s, "AddPortMapping");
    Check(f.kind == CALL_FAULT && f.fault == 718, "a UPnP error with its code");
    s.body = "<s:Envelope><s:Body></s:Body></s:Envelope>";
    Check(JudgeSoap(s, "AddPortMapping").kind == CALL_UNKNOWN, "an error without a code is no answer");
    // the reply's structure, not its words: the action's name outside the Body, or not as the Body's element, is no answer
    s.status = 200;
    s.body = "<s:Envelope><s:Header><u:AddPortMappingResponse/></s:Header><s:Body></s:Body></s:Envelope>";
    Check(JudgeSoap(s, "AddPortMapping").kind == CALL_UNKNOWN, "the action's response outside the Body is no answer");
    s.body = "<s:Envelope><s:Body><x>AddPortMappingResponse</x></s:Body></s:Envelope>";
    Check(JudgeSoap(s, "AddPortMapping").kind == CALL_UNKNOWN, "the action's name as text is no answer");
    s.body = "<s:Envelope><s:Body><u:AddPortMappingResponse></u:AddPortMappingResponse><u:Other></u:Other></s:Body></s:Envelope>";
    Check(JudgeSoap(s, "AddPortMapping").kind == CALL_UNKNOWN, "two elements in the Body is no answer");
    s.body = "<s:Envelope><s:Body><u:AddPortMappingResponse></u:AddPortMappingResponse></s:Body></s:Envelope><s:Envelope></s:Envelope>";
    Check(JudgeSoap(s, "AddPortMapping").kind == CALL_UNKNOWN, "a second root is no answer");
    s.body = "<s:Envelope><s:Body><u:GetSpecificPortMappingEntryResponse><NewInternalClient>192.168.77.20</NewInternalClient>"
             "</u:GetSpecificPortMappingEntryResponse></s:Body><NewInternalClient>10.0.0.9</NewInternalClient></s:Envelope>";
    CallReply fields = JudgeSoap(s, "GetSpecificPortMappingEntry");
    Check(fields.kind == CALL_OK && fields.values.size() == 1 && fields.values[0].second == "192.168.77.20", "fields only from the response element");
    // "no such entry" only from the fault's detail
    s.status = 500;
    s.body = "<s:Envelope><s:Body><s:Fault><errorCode>714</errorCode></s:Fault></s:Body></s:Envelope>";
    Check(JudgeSoap(s, "GetSpecificPortMappingEntry").kind == CALL_UNKNOWN, "a 714 outside the fault's detail is no answer");
    s.body = "<s:Envelope><s:Header><errorCode>714</errorCode></s:Header><s:Body><s:Fault><detail><UPnPError><errorCode>501</errorCode>"
             "</UPnPError></detail></s:Fault></s:Body></s:Envelope>";
    const CallReply f2 = JudgeSoap(s, "GetSpecificPortMappingEntry");
    Check(f2.kind == CALL_FAULT && f2.fault == 501, "the code from the fault's detail only (not a 714 in the header)");
    s.body = "<s:Envelope><s:Body><s:Fault><detail><UPnPError><errorCode>7x4</errorCode></UPnPError></detail></s:Fault></s:Body></s:Envelope>";
    Check(JudgeSoap(s, "GetSpecificPortMappingEntry").kind == CALL_UNKNOWN, "a code that is not digits is no answer");
    s.status = 200;
    // MiniUPnPd's reply to an add: the action's response as one self-closing element, with its namespace
    s.body = "<?xml version=\"1.0\"?>\r\n<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
             "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body>"
             "<u:AddPortMappingResponse xmlns:u=\"urn:schemas-upnp-org:service:WANIPConnection:1\"/></s:Body></s:Envelope>\r\n";
    const CallReply selfClosed = JudgeSoap(s, "AddPortMapping");
    Check(selfClosed.kind == CALL_OK && selfClosed.values.empty(), "a self-closing response element (MiniUPnPd's add reply) is a complete reply");
    Check(JudgeSoap(s, "DeletePortMapping").kind == CALL_UNKNOWN, "a self-closing response of another action is no answer");
    s.body = "<s:Envelope><s:Body><u:AddPortMappingResponse/></s:Body></s:Envelope>";
    Check(JudgeSoap(s, "AddPortMapping").kind == CALL_OK, "a self-closing response element without attributes");
    s.body = "<s:Envelope><s:Body><u:AddPortMappingResponse x=\"a/>b\" /></s:Body></s:Envelope>";
    Check(JudgeSoap(s, "AddPortMapping").kind == CALL_OK, "a self-closing element: '/>' inside a quoted value is not its end");
    // ... cut off: never an answer
    for ( const char *cut : {"<s:Envelope><s:Body><u:AddPortMappingResponse xmlns:u=\"urn:x\"/>",
                             "<s:Envelope><s:Body><u:AddPortMappingResponse xmlns:u=\"urn:x\"/></s:Body>",
                             "<s:Envelope><s:Body><u:AddPortMappingResponse xmlns:u=\"urn:x\"/",
                             "<s:Envelope><s:Body><u:AddPortMappingResponse xmlns:u=\"urn:x/></s:Body></s:Envelope>",
                             "<s:Envelope><s:Body><u:AddPortMappingResponse xmlns:u=\"urn:x\"></s:Body></s:Envelope>"} )
    {
        s.body = cut;
        Check(JudgeSoap(s, "AddPortMapping").kind == CALL_UNKNOWN, "a cut-off or unclosed reply is no answer", cut);
    }
    // a self-closing element holds nothing: what follows it is its sibling, not its child
    s.body = "<s:Envelope><s:Body><u:AddPortMappingResponse/><u:Other></u:Other></s:Body></s:Envelope>";
    Check(JudgeSoap(s, "AddPortMapping").kind == CALL_UNKNOWN, "a self-closing element and a sibling: two elements in the Body");
    s.body = "<s:Envelope><s:Body><u:GetSpecificPortMappingEntryResponse><NewRemoteHost/><NewInternalClient>192.168.77.20"
             "</NewInternalClient></u:GetSpecificPortMappingEntryResponse></s:Body></s:Envelope>";
    fields = JudgeSoap(s, "GetSpecificPortMappingEntry");
    Check(fields.kind == CALL_OK && fields.values.size() == 2 && fields.values[0].first == "NewRemoteHost" && fields.values[0].second.empty() &&
              fields.values[1].second == "192.168.77.20", "an empty self-closing field, then the next field beside it");
    s.body = "<a/><b></b>";
    Check(ParseXml(s.body).bad, "a self-closing root, then a second root");
    // the description: only allowlisted service types; a field too long for the description's limit: none used
    const std::string loc = "http://192.168.77.1:5000/rootDesc.xml";
    auto desc = [](const std::string &type, const std::string &ctl) {
        return "<root><device><serviceList><service><serviceType>" + type + "</serviceType><controlURL>" + ctl +
               "</controlURL></service></serviceList></device></root>";
    };
    auto svc = DescriptionServices(desc("urn:schemas-upnp-org:service:WANIPConnection:1", "/ctl"), loc);
    Check(svc.size() == 1 && svc[0].second == "http://192.168.77.1:5000/ctl", "an allowlisted service");
    Check(DescriptionServices(desc("urn:schemas-upnp-org:service:WANPPPConnection:1", "/c"), loc).size() == 1 &&
          DescriptionServices(desc("urn:schemas-upnp-org:service:WANIPConnection:2", "/c"), loc).size() == 1, "the other allowed types");
    for ( const char *odd : {"urn:schemas-upnp-org:service:WANIPConnection:3", "urn:x:service:WANIPConnection:1\r\nX: y",
                             "urn:schemas-upnp-org:service:WANIPConnection:1\" x=\"", "urn:schemas-upnp-org:service:Layer3Forwarding:1"} )
        Check(DescriptionServices(desc(odd, "/ctl"), loc).empty(), "a service type not on the allowlist is not used", odd);
    Check(DescriptionServices(desc("urn:schemas-upnp-org:service:WANIPConnection:1", "/" + std::string(140, 'a')), loc).empty(),
          "a control address longer than the description's limit: not used (no truncation)");
    Check(WanService("urn:schemas-upnp-org:service:WANIPConnection:1") && !WanService("WANIPConnection:1"), "the allowlist");
}

static void Verdicts()
{
    const std::string me = "192.168.77.20", mark = Marker(7);
    Entry e;
    e.client = me;
    e.internalPort = 61234;
    e.enabled = "1";
    e.lease = 900;
    e.description = mark;
    Check(Judge(e, me, 61234, mark, 900) == V_OURS, "ours");
    e.lease = 950;
    Check(Judge(e, me, 61234, mark, 900) == V_OURS, "ours (a lease rounded up a little)");
    e.lease = 0;
    Check(Judge(e, me, 61234, mark, 900) == V_OURS_BAD, "ours, but permanent");
    e.lease = 3600;
    Check(Judge(e, me, 61234, mark, 900) == V_OURS_BAD, "ours, but a longer lease");
    e.lease = 900;
    e.enabled = "0";
    Check(Judge(e, me, 61234, mark, 900) == V_OURS_BAD, "ours, but disabled");
    e.enabled = "1";
    e.description = "set up by hand";
    Check(Judge(e, me, 61234, mark, 900) == V_NOT_OURS, "this computer, not ours (no marker)");
    e.description = Marker(8);
    Check(Judge(e, me, 61234, mark, 900) == V_NOT_OURS, "another mapping's marker");
    e.description = mark;
    e.internalPort = 61235;
    Check(Judge(e, me, 61234, mark, 900) == V_NOT_OURS, "another internal port");
    e.internalPort = 61234;
    e.client = "192.168.77.99";
    Check(Judge(e, me, 61234, mark, 900) == V_OTHER_DEVICE, "another device");
    Check(Marker(7) != Marker(8) && Marker(7).find("UA Reforged co-op ") == 0, "a marker per mapping");
    // an earlier run's rule (our marker's form, this computer, this port): taken over on a new question
    Check(IsMarker(Marker(7)) && IsMarker(Marker(0xfffffffeu)) && IsMarker("UA Reforged co-op 0badc0de"), "our marker's form");
    for ( const char *odd : {"UA Reforged co-op", "UA Reforged co-op ", "UA Reforged co-op 0BADC0DE", "UA Reforged co-op 0badc0d",
                             "UA Reforged co-op 0badc0de1", "UA Reforged co-op 0badc0dx", "UA Reforged co-op by hand",
                             "ua reforged co-op 0badc0de", " UA Reforged co-op 0badc0de", "set up by hand", ""} )
        Check(!IsMarker(odd), "not our marker's form", odd);
    e.client = me;
    e.description = Marker(3);
    Check(Judge(e, me, 61234, mark, 900) == V_NOT_OURS && Leftover(e, me, 61234), "an earlier run's rule: not this run's, taken over");
    Check(!Leftover(e, "192.168.77.21", 61234), "an earlier run's rule for another computer: not taken over");
    Check(!Leftover(e, me, 61235), "an earlier run's rule for another port: not taken over");
    e.description = "set up by hand";
    Check(!Leftover(e, me, 61234), "a rule set up by hand: not taken over");
}

static void States()
{
    Check(StateOf(ANS_OK) == ST_FORWARDED && StateOf(ANS_REFUSED) == ST_REFUSED && StateOf(ANS_NO_ROUTER) == ST_NO_ROUTER &&
          StateOf(ANS_TAKEN) == ST_TAKEN && StateOf(ANS_EXISTING) == ST_EXISTING && StateOf(ANS_UNVERIFIED) == ST_UNVERIFIED &&
          StateOf(ANS_TIMED_OUT) == ST_TIMED_OUT && StateOf(ANS_CANCELLED) == ST_OFF, "answers to states");

    Lifecycle a;
    Check(a.Shown() == ST_OFF && a.gen == 0, "off by default");
    Check(a.Set(false, true) == JOB_NONE, "hosting with the option off: no router call");
    Check(a.Set(true, false) == JOB_NONE, "option on without hosting (a guest, the menus): no router call");

    Lifecycle b;
    Check(b.Set(true, true) == JOB_ASK && b.Shown() == ST_ASKING, "turned on while hosting: asked");
    const uint32_t g = b.gen;
    Reply ok;
    ok.answer = ANS_OK;
    ok.external = "203.0.113.9";
    ok.lan = "192.168.77.20";
    ok.leaseSecs = 900;
    // an answer read long after it came (a mission in between): applied, never judged by when it is read
    Check(b.Answered(g, ok).changed && b.Shown() == ST_FORWARDED, "answered: forwarded");
    Check(!b.Answered(g, ok).changed, "the same answer again changes nothing shown");
    Check(b.Set(true, false) == JOB_REMOVE && b.Shown() == ST_OFF, "session ends: removed");
    Check(!b.Answered(g, ok).changed && b.Shown() == ST_OFF, "a late answer after the end is ignored");

    Lifecycle c;
    c.Set(true, true);
    const uint32_t g1 = c.gen;
    Check(c.Set(false, true) == JOB_REMOVE, "off while asking: removal queued after the question");
    Check(!c.Answered(g1, ok).changed && c.Shown() == ST_OFF, "late answer of a cancelled question ignored");
    Check(c.Set(true, true) == JOB_ASK && c.gen != g1, "on again: a new question");
    Check(!c.Answered(g1, ok).changed && c.Shown() == ST_ASKING, "an answer of the older question does not count");

    // the worker's own deadline: its answer is "no answer in time"
    Lifecycle d;
    d.Set(true, true);
    Reply to;
    to.answer = ANS_TIMED_OUT;
    Check(d.Answered(d.gen, to).changed && d.Shown() == ST_TIMED_OUT, "the worker's deadline: timed out");

    // a renewal that does not confirm the entry: not forwarded any more, asked once more
    Lifecycle e;
    e.Set(true, true);
    e.Answered(e.gen, ok);
    Reply lost;
    lost.answer = ANS_LOST;
    const uint32_t ge = e.gen;
    Outcome o = e.Answered(ge, lost);
    Check(o.changed && o.job == JOB_ASK && e.Shown() == ST_ASKING && e.again && e.gen != ge, "lost: asked once more");
    Check(!e.Answered(e.gen, lost).changed, "lost while asking: nothing more");
    Reply nr;
    nr.answer = ANS_NO_ROUTER;
    o = e.Answered(e.gen, nr);
    Check(o.changed && o.job == JOB_NONE && e.Shown() == ST_NO_ROUTER && !e.again, "asked once more: its answer stays");
    Lifecycle f;
    f.Set(true, true);
    f.Answered(f.gen, ok);
    f.Answered(f.gen, lost);
    Check(f.Answered(f.gen, ok).changed && f.Shown() == ST_FORWARDED && !f.again, "asked once more: forwarded again");

    Lifecycle nc;
    nc.Set(true, true);
    Reply bind;
    bind.answer = ANS_NOT_CONFINED;
    Check(nc.Answered(nc.gen, bind).changed && nc.Shown() == ST_NOT_CONFINED, "not pinned to the home network: shown");

    Lifecycle q;
    q.built = false;
    Check(q.Set(true, true) == JOB_NONE && q.Shown() == ST_UNAVAILABLE, "not in this build: no job");
}

static void Texts()
{
    using namespace Locale;
    View v = Describe(ST_OFF, "");
    Check(v.value == ADV_VAL_OFF && v.state.id == ADV_UPNP_TIP && v.top.id == ADV_UPNP_ADDRESSES, "off: what it does");
    v = Describe(ST_ASKING, "");
    Check(v.state.id == ADV_UPNP_MSG_ASKING, "asking");
    v = Describe(ST_ASKING, "", true);
    Check(v.state.id == ADV_UPNP_MSG_AGAIN && v.value == ADV_UPNP_ASKING, "asking once more after the forwarding stopped");
    v = Describe(ST_FORWARDED, "203.0.113.9");
    Check(v.advice.id == ADV_UPNP_MSG_INTERNET && !v.advice.error && v.externalShown, "forwarded: the reported address");
    for ( const char *ip : {"192.168.0.2", "10.20.30.40", "100.72.1.9"} )
        Check(Describe(ST_FORWARDED, ip).advice.id == ADV_UPNP_MSG_PRIVATE && Describe(ST_FORWARDED, ip).advice.error, "private: the warning", ip);
    for ( const char *ip : {"", "0.0.0.0", "192.0.2.45", "198.51.100.1", "garbage", "203.0.113.91234"} )
        Check(Describe(ST_FORWARDED, ip).advice.id == ADV_UPNP_MSG_NO_EXTERNAL && !Describe(ST_FORWARDED, ip).externalShown,
              "no usable address: none shown", ip);
    struct { State s; int value, state; } fails[] = {
        {ST_REFUSED, ADV_UPNP_REFUSED, ADV_UPNP_MSG_REFUSED}, {ST_NO_ROUTER, ADV_UPNP_NO_ROUTER, ADV_UPNP_MSG_NO_ROUTER},
        {ST_TIMED_OUT, ADV_UPNP_TIMED_OUT, ADV_UPNP_MSG_TIMED_OUT}, {ST_TAKEN, ADV_UPNP_TAKEN, ADV_UPNP_MSG_TAKEN},
        {ST_UNVERIFIED, ADV_UPNP_UNVERIFIED, ADV_UPNP_MSG_UNVERIFIED},
    };
    for ( const auto &c : fails )
    {
        v = Describe(c.s, "203.0.113.9");
        Check(v.value == c.value && v.state.id == c.state && v.state.error && v.advice.id == ADV_UPNP_MSG_BY_HAND && !v.externalShown,
              "a failure: its line, then what to do", StateName(c.s));
    }
    v = Describe(ST_EXISTING, "");
    Check(v.value == ADV_UPNP_EXISTING && v.state.id == ADV_UPNP_MSG_EXISTING && v.advice.id == 0, "a rule of this computer left alone");
    for ( int s = ST_OFF; s <= ST_NOT_CONFINED; s++ )
    {
        v = Describe((State)s, "10.0.0.1", s == ST_ASKING);
        for ( int id : {v.state.id, v.advice.id, v.top.id} )
            Check(id == 0 || (id >= 1070 && id <= 1099), "text ids 1070-1099", std::to_string(id));
    }
    v = Describe(ST_NOT_CONFINED, "");
    Check(v.state.id == ADV_UPNP_MSG_NOT_CONFINED && v.state.error && v.advice.id == ADV_UPNP_MSG_BY_HAND, "nothing sent: said so");
    // a failed save: shown in the row's panel, kept until a save works or the session ends
    SaveState sv;
    Check(!sv.Failed() && Describe(ST_OFF, "", false, sv.Failed()).save.id == 0, "no save warning at first");
    sv.Saved(false);
    v = Describe(ST_FORWARDED, "203.0.113.9", false, sv.Failed());
    Check(sv.Failed() && v.save.id == ADV_UPNP_SAVE_FAILED && v.save.error, "a failed save: its warning in the panel");
    Check(Describe(ST_ASKING, "", false, sv.Failed()).save.id == ADV_UPNP_SAVE_FAILED, "the warning stays while the state changes");
    sv.Saved(true);
    Check(!sv.Failed() && Describe(ST_FORWARDED, "", false, sv.Failed()).save.id == 0, "a save that works: the warning goes");
    sv.Saved(false);
    sv.SessionEnded();
    Check(!sv.Failed(), "the session's end: the warning goes");
    bool on = true;
    Check(ParseOption(FormatOption(true), &on) && on && ParseOption(FormatOption(false), &on) && !on, "the profile's line");
    Check(!ParseOption("router_port_forwarding 2\n", &on) && !ParseOption("", &on), "a bad or missing line is not taken");
}

// --------------------------------------------------------------------------------- the exchange, stand-in gateway
struct Run
{
    StandInIgd *igd;
    std::unique_ptr<UpnpRouter> router;
    explicit Run(const StandInIgd::Config &c) : igd(new StandInIgd(c)), router(new UpnpRouter(std::unique_ptr<Transport>(igd))) {}
    Reply Ask() { return router->Ask(61234, 900, nullptr, nullptr); }
    bool Has(const std::string &action) const
    {
        for ( const std::string &a : igd->Actions() )
            if ( a == action )
                return true;
        return false;
    }
};

static StandInIgd::Config Cfg(const char *kind)
{
    StandInIgd::Config c;
    Check(StandInIgd::ConfigOf(kind, &c), "a stand-in kind", kind);
    return c;
}

static bool g_cancelAfterAdd(void *ctx)
{
    StandInIgd *igd = (StandInIgd *)ctx;
    for ( const std::string &a : igd->Actions() )
        if ( a == "AddPortMapping" )
            return true;
    return false;
}

// gives up once the port's entry has been read, before anything is added
static bool g_cancelAfterRead(void *ctx)
{
    StandInIgd *igd = (StandInIgd *)ctx;
    for ( const std::string &a : igd->Actions() )
        if ( a == "GetSpecificPortMappingEntry" )
            return true;
    return false;
}

static void Exchange()
{
    {
        Run r(Cfg("ok"));
        const Reply a = r.Ask();
        Check(a.answer == ANS_OK && a.lan == "192.168.77.20" && a.external == "203.0.113.9" && a.leaseSecs == 900, "ok: forwarded");
        Check(r.router->Note().find("mapped and read back") == 0 && r.router->Note().find("lost") == std::string::npos,
              "ok: the add's self-closing reply is its answer (not taken as lost)", r.router->Note());
        const auto &rules = r.igd->Rules();
        Check(rules.count(61234) && rules.at(61234).description == r.router->MarkerText() && rules.at(61234).lease == 900 &&
              rules.at(61234).client == "192.168.77.20", "ok: our marked entry, a finite lease");
        Check(r.router->Holds() && r.router->Remove() && !r.igd->Rules().count(61234) && !r.router->Holds(), "ok: removed at the end");
        Check(r.igd->Elsewhere() == 0, "ok: nothing meant for another address");
    }
    {
        // the search answer names a description on another network: nothing is sent anywhere
        Run r(Cfg("offdesc"));
        Check(r.Ask().answer == ANS_NO_ROUTER && r.igd->Requests() == 0 && r.igd->Elsewhere() == 0, "description on another network: nothing sent");
    }
    {
        // the description names a control address on another network: no control call at all
        Run r(Cfg("offlink"));
        Check(r.Ask().answer == ANS_NO_ROUTER && r.igd->Requests() == 1 && r.igd->Actions().empty() && r.igd->Elsewhere() == 0,
              "control address on another network: only the description was fetched, from the gateway");
    }
    {
        Run r(Cfg("nolink"));
        Check(r.Ask().answer == ANS_NO_ROUTER && r.igd->Requests() == 0, "no home link: nothing sent");
    }
    {
        Run r(Cfg("none"));
        Check(r.Ask().answer == ANS_NO_ROUTER && r.igd->Requests() == 0, "no answer to the search");
    }
    {
        Run r(Cfg("refuse"));
        Check(r.Ask().answer == ANS_REFUSED && !r.router->Holds() && r.igd->Rules().empty(), "refused");
    }
    {
        // the add's reply is lost, the entry is in place: the read-back finds it ours
        Run r(Cfg("lostadd"));
        Check(r.Ask().answer == ANS_OK && r.router->Holds() && r.igd->Rules().count(61234), "lost reply to the add: read back as ours");
        r.router->Remove();
        Check(r.igd->Rules().empty(), "lost reply to the add: removed at the end");
    }
    {
        // ... and the question is given up right after the add: what it added is read back and removed
        Run r(Cfg("lostadd"));
        const Reply a = r.router->Ask(61234, 900, &g_cancelAfterAdd, r.igd);
        Check(a.answer == ANS_CANCELLED && r.igd->Rules().empty() && !r.router->Holds(), "given up after a lost add reply: cleaned up");
    }
    {
        // the router sets up another external port than asked: not confirmed, shown as such
        Run r(Cfg("unverified"));
        Check(r.Ask().answer == ANS_UNVERIFIED && !r.router->Holds(), "another external port: not confirmed");
    }
    {
        // a rule for the port to another device: reported, left alone, no add
        Run r(Cfg("taken"));
        Check(r.Ask().answer == ANS_TAKEN && !r.Has("AddPortMapping") && r.igd->Rules().at(61234).client == "192.168.77.99" &&
              r.igd->Deletes() == 0, "another device's rule: left alone");
    }
    {
        // a rule for the port to this computer that is not ours: reported, left alone, no add
        Run r(Cfg("existing"));
        Check(r.Ask().answer == ANS_EXISTING && !r.Has("AddPortMapping") && r.igd->Rules().at(61234).description == "set up by hand" &&
              r.igd->Deletes() == 0, "this computer's rule, not ours: left alone");
        Check(!r.router->Remove() && r.igd->Rules().count(61234), "this computer's rule, not ours: not removed at the end");
    }
    {
        // an earlier run's rule (a crash or a killed game left it): this computer, this port, our marker's form. Taken
        // over: added again with this run's marker and a fresh lease, read back, forwarded; renewed and removed as ours
        Run r(Cfg("leftover"));
        const Reply a = r.Ask();
        const auto &rules = r.igd->Rules();
        Check(a.answer == ANS_OK && a.leaseSecs == 900 && r.router->Holds(), "an earlier run's rule: taken over, forwarded", r.router->Note());
        Check(rules.count(61234) && rules.at(61234).description == r.router->MarkerText() && rules.at(61234).lease == 900 &&
                  rules.at(61234).client == "192.168.77.20" && r.igd->Deletes() == 0,
              "an earlier run's rule: now carries this run's marker and lease, nothing deleted");
        Check(r.router->Note().find("taken over") != std::string::npos && r.router->Note().find("lost") == std::string::npos, "an earlier run's rule: the log says so");
        Check(r.router->Renew(61234, 900, nullptr, nullptr).answer == ANS_OK && r.igd->Rules().count(61234), "an earlier run's rule: renewed as ours");
        Check(r.router->Remove() && r.igd->Rules().empty() && !r.router->Holds() && r.igd->Deletes() == 1, "an earlier run's rule: removed at the end");
    }
    {
        // our marker's form, but the rule forwards to another computer: that computer's, left alone
        StandInIgd::Config c;
        Run r(c);
        r.igd->Rules()[61234] = StandInIgd::Rule{"192.168.77.21", 61234, "UA Reforged co-op 0badc0de", 600, true};
        Check(r.Ask().answer == ANS_TAKEN && !r.Has("AddPortMapping") && r.igd->Rules().at(61234).client == "192.168.77.21" &&
                  r.igd->Rules().at(61234).description == "UA Reforged co-op 0badc0de" && r.igd->Deletes() == 0,
              "an earlier run's rule for another computer: not taken over, left alone");
        Check(!r.router->Remove() && r.igd->Rules().count(61234), "an earlier run's rule for another computer: not removed at the end");
    }
    {
        // this computer, but a description that is not our marker's form: not ours, "Rule exists" as before
        for ( const char *desc : {"set up by hand", "UA Reforged co-op by hand", "UA Reforged co-op 0BADC0DE"} )
        {
            StandInIgd::Config c;
            Run r(c);
            r.igd->Rules()[61234] = StandInIgd::Rule{"192.168.77.20", 61234, desc, 600, true};
            Check(r.Ask().answer == ANS_EXISTING && !r.Has("AddPortMapping") && r.igd->Rules().at(61234).description == desc &&
                      r.igd->Deletes() == 0, "a foreign description for this computer: not taken over, left alone", desc);
            Check(!r.router->Remove() && r.igd->Rules().count(61234), "a foreign description: not removed at the end", desc);
        }
    }
    {
        // our marker's form for this computer, but another internal port: not taken over
        StandInIgd::Config c;
        Run r(c);
        r.igd->Rules()[61234] = StandInIgd::Rule{"192.168.77.20", 61299, "UA Reforged co-op 0badc0de", 600, true};
        Check(r.Ask().answer == ANS_EXISTING && !r.Has("AddPortMapping") && r.igd->Rules().at(61234).port == 61299,
              "an earlier run's rule to another internal port: not taken over");
    }
    {
        // the router refuses to renew the earlier run's rule: it stays as it was, "Rule exists", nothing deleted
        StandInIgd::Config c = Cfg("leftover");
        c.addFault = 501;
        Run r(c);
        Check(r.Ask().answer == ANS_EXISTING && r.igd->Rules().at(61234).description == "UA Reforged co-op 0badc0de" &&
                  r.igd->Deletes() == 0 && !r.router->Holds(),
              "an earlier run's rule the router will not renew: left alone");
    }
    {
        // a renewal never takes over: the rule we hold now carries another run's marker (another copy of the game on
        // this computer re-marked it). Lost, the rule left exactly as it is, nothing added, nothing deleted
        Run r(Cfg("ok"));
        r.Ask();
        const int adds = r.igd->Adds();
        r.igd->Rules()[61234].description = "UA Reforged co-op 0badc0de";
        const Reply a = r.router->Renew(61234, 900, nullptr, nullptr);
        Check(a.answer == ANS_LOST && !r.router->Holds(), "renewal of a rule re-marked by another run: lost", r.router->Note());
        Check(r.igd->Rules().count(61234) && r.igd->Rules().at(61234).description == "UA Reforged co-op 0badc0de" &&
                  r.igd->Adds() == adds && r.igd->Deletes() == 0,
              "renewal of a rule re-marked by another run: not taken over, untouched");
        Check(!r.router->Remove() && r.igd->Rules().count(61234), "renewal of a rule re-marked by another run: not removed at the end");
    }
    {
        // quit during a takeover, before the add: the earlier run's rule stays as it was
        Run r(Cfg("leftover"));
        const Reply a = r.router->Ask(61234, 900, &g_cancelAfterRead, r.igd);
        Check(a.answer == ANS_CANCELLED && !r.router->Holds() && r.igd->Adds() == 0 && r.igd->Deletes() == 0 &&
                  r.igd->Rules().count(61234) && r.igd->Rules().at(61234).description == "UA Reforged co-op 0badc0de",
              "quit during a takeover, before the add: the earlier rule left as it was");
    }
    {
        // quit right after the takeover's add: the rule now carries this run's marker, so it is read back and removed
        Run r(Cfg("leftover"));
        const Reply a = r.router->Ask(61234, 900, &g_cancelAfterAdd, r.igd);
        Check(a.answer == ANS_CANCELLED && !r.router->Holds() && r.igd->Rules().empty() && r.igd->Deletes() == 1,
              "quit right after the takeover's add: read back as ours, removed");
    }
    {
        // ... the add's reply lost, the add applied: the same
        StandInIgd::Config c = Cfg("leftover");
        c.lostAdd = true;
        Run r(c);
        const Reply a = r.router->Ask(61234, 900, &g_cancelAfterAdd, r.igd);
        Check(a.answer == ANS_CANCELLED && !r.router->Holds() && r.igd->Rules().empty() && r.igd->Deletes() == 1,
              "quit after a takeover's add whose reply was lost: read back as ours, removed");
    }
    {
        // ... the add's reply lost and the add not applied: the read-back finds the earlier run's rule, not ours, so
        // nothing is deleted
        StandInIgd::Config c = Cfg("leftover");
        c.droppedAdd = true;
        Run r(c);
        const Reply a = r.router->Ask(61234, 900, &g_cancelAfterAdd, r.igd);
        Check(a.answer == ANS_CANCELLED && r.igd->DroppedAdds() == 1 && !r.router->Holds() && r.igd->Deletes() == 0 &&
                  r.igd->Rules().count(61234) && r.igd->Rules().at(61234).description == "UA Reforged co-op 0badc0de",
              "quit after a takeover's add that was lost and not applied: the earlier rule left as it was", r.router->Note());
    }
    {
        // ... the router did not apply the add: the earlier run's rule is not ours, nothing deleted
        StandInIgd::Config c = Cfg("leftover");
        c.addFault = 501;
        Run r(c);
        const Reply a = r.router->Ask(61234, 900, &g_cancelAfterAdd, r.igd);
        Check(a.answer != ANS_OK && !r.router->Holds() && r.igd->Deletes() == 0 && r.igd->Rules().count(61234) &&
                  r.igd->Rules().at(61234).description == "UA Reforged co-op 0badc0de",
              "quit after a takeover's add the router did not apply: the earlier rule left as it was");
    }
    {
        // quit during the takeover's read-back: one bounded reconciliation removes what is now ours
        StandInIgd::Config c = Cfg("leftover");
        c.slowReadMs = 700;
        Run r(c);
        const uint32_t t0 = Ms();
        const Reply a = r.router->Ask(61234, 900, &g_cancelAfterAdd, r.igd);
        const uint32_t took = Ms() - t0;
        Check(a.answer == ANS_CANCELLED && !r.router->Holds() && r.igd->Rules().empty() && r.igd->Deletes() == 1,
              "quit during the takeover's read-back: reconciled, removed");
        Check(took <= kRemoveMs + 400, "quit during the takeover's read-back: within the quit wait", std::to_string(took));
    }
    {
        // the port check answers something other than "no such entry": nothing is added
        StandInIgd::Config c;
        c.entryUnknown = true;
        Run r(c);
        Check(r.Ask().answer == ANS_REFUSED && !r.Has("AddPortMapping"), "unsure whether the port is free: nothing added");
    }
    {
        // a permanent entry: never left like that
        Run r(Cfg("permanent"));
        Check(r.Ask().answer == ANS_REFUSED && r.igd->Rules().empty(), "a permanent entry: removed again, refused");
    }
    {
        Run r(Cfg("private"));
        const Reply a = r.Ask();
        Check(a.answer == ANS_OK && Classify(a.external) == ADDR_PRIVATE, "private address: forwarded, reported as it is");
    }
    {
        // the external field is longer than an address: none is shown (no truncated prefix)
        StandInIgd::Config c;
        c.external = "203.0.113.91234567";
        Run r(c);
        Check(r.Ask().external.empty(), "an external field that is not exactly an address: none");
    }
    {
        // the clean-up's read-back fails: nothing is deleted, the lease ends it
        Run r(Cfg("ok"));
        r.Ask();
        r.igd->SetReadFail(true);
        Check(!r.router->Remove() && r.igd->Deletes() == 0 && r.igd->Rules().count(61234) && !r.router->Holds(),
              "failed read-back at clean-up: left to the lease");
    }
    {
        // renewal: read back as ours, renewed, read back again
        Run r(Cfg("ok"));
        r.Ask();
        Check(r.router->Renew(61234, 900, nullptr, nullptr).answer == ANS_OK && r.igd->Rules().count(61234), "renewed");
        // the entry was replaced by another device's: lost, left alone
        r.igd->Rules()[61234].client = "192.168.77.99";
        Check(r.router->Renew(61234, 900, nullptr, nullptr).answer == ANS_LOST && r.igd->Rules().at(61234).client == "192.168.77.99" &&
              !r.router->Holds(), "renewal: the entry is another device's now: lost, untouched");
    }
    {
        Run r(Cfg("renewfail"));
        r.Ask();
        Check(r.router->Renew(61234, 900, nullptr, nullptr).answer == ANS_LOST && r.igd->Rules().empty(), "renewal refused: lost, our entry removed");
    }
    {
        // this computer's address changed: lost, the old entry left to its lease
        Run r(Cfg("ok"));
        r.Ask();
        r.igd->SetLocal(0xC0A84D15u);
        Check(r.router->Renew(61234, 900, nullptr, nullptr).answer == ANS_LOST && r.igd->Rules().count(61234) && r.igd->Deletes() == 0,
              "address changed: lost, nothing deleted");
    }
    {
        // a router slower than the deadline: the question ends by itself, no answer in time
        Run r(Cfg("slow:30000"));
        const uint32_t t0 = Ms();
        const Reply a = r.Ask();
        const uint32_t took = Ms() - t0;
        Check(a.answer == ANS_TIMED_OUT && took <= kAskLimitMs + 300, "a slow router: timed out by the deadline", std::to_string(took));
    }
    {
        // the sockets cannot be pinned to the home interface: nothing is sent at all
        Run r(Cfg("bindfail"));
        Check(r.Ask().answer == ANS_NOT_CONFINED && r.igd->Requests() == 0 && r.igd->Actions().empty(), "binding failure: nothing sent");
    }
    {
        // a service type that is not on the allowlist: no control call
        Run r(Cfg("oddservice"));
        Check(r.Ask().answer == ANS_NO_ROUTER && r.igd->Requests() == 1 && r.igd->Actions().empty(), "an unlisted service type: no control call");
    }
    {
        // given up during the read-back after the add (quit): one bounded reconciliation removes our entry
        Run r(Cfg("slowread:700"));
        const uint32_t t0 = Ms();
        const Reply a = r.router->Ask(61234, 900, &g_cancelAfterAdd, r.igd);
        const uint32_t took = Ms() - t0;
        Check(a.answer == ANS_CANCELLED && r.igd->Rules().empty() && r.igd->Deletes() == 1 && !r.router->Holds(),
              "given up during the read-back: reconciled, removed");
        Check(took <= kRemoveMs + 400, "given up during the read-back: within the quit wait", std::to_string(took));
    }
    {
        // ... and a router too slow for the reconciliation's budget: left to the lease, still within the quit wait
        Run r(Cfg("slowread:5000"));
        const uint32_t t0 = Ms();
        const Reply a = r.router->Ask(61234, 900, &g_cancelAfterAdd, r.igd);
        const uint32_t took = Ms() - t0;
        Check(a.answer == ANS_CANCELLED && r.igd->Rules().count(61234) && r.igd->Deletes() == 0 && !r.router->Holds(),
              "too slow to confirm at quit: left to the lease, nothing deleted");
        Check(took < kQuitWaitMs, "too slow to confirm at quit: still within the quit wait", std::to_string(took));
    }
    {
        std::vector<StandInIgd::Config> seq;
        Check(StandInSequence::Parse("slow:300,refuse,ok,unverified,existing,lostadd,offlink,offdesc,permanent,nolink,readfail", &seq) &&
              seq.size() == 11, "a list of stand-in gateways");
        Check(!StandInSequence::Parse("ok,,refuse", &seq) && !StandInSequence::Parse("nope", &seq) && !StandInSequence::Parse("ok:5", &seq),
              "a bad list refused");
    }
}

// -------------------------------------------------------------------------------------- the socket transport, loopback
struct Server
{
    TSock ls = T_BAD;
    uint16_t port = 0;
    std::thread th;
    std::atomic<int> accepted{0};

    template <typename F> bool Start(F serve)
    {
#ifdef _WIN32
        WSADATA d;
        WSAStartup(MAKEWORD(2, 2), &d);
#endif
        ls = socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in a;
        memset(&a, 0, sizeof(a));
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(0x7F000001u);
        a.sin_port = 0;
        if ( bind(ls, (sockaddr *)&a, sizeof(a)) != 0 || listen(ls, 4) != 0 )
            return false;
        socklen_t al = sizeof(a);
        getsockname(ls, (sockaddr *)&a, &al);
        port = ntohs(a.sin_port);
        const TSock listening = ls;
        th = std::thread([this, serve, listening]() {
            TSock c = accept(listening, nullptr, nullptr);
            if ( c == T_BAD )
                return;
#ifdef SO_NOSIGPIPE
            int one = 1;   // (the test server's own writes to a client that hung up raise no signal either)
            setsockopt(c, SOL_SOCKET, SO_NOSIGPIPE, (const char *)&one, sizeof(one));
#endif
            accepted++;
            serve(c);
            TClose(c);
        });
        return true;
    }
    void Stop()
    {
        if ( ls != T_BAD )
        {
#ifndef _WIN32
            shutdown(ls, SHUT_RDWR);   // (an accept still waiting ends)
#endif
            TClose(ls);
            ls = T_BAD;
        }
        if ( th.joinable() )
            th.join();
    }
    ~Server() { Stop(); }
};

static void SendAll(TSock c, const std::string &s)
{
    size_t at = 0;
    while ( at < s.size() )
    {
#ifdef MSG_NOSIGNAL
        const int n = (int)send(c, s.data() + at, (int)(s.size() - at), MSG_NOSIGNAL);
#else
        const int n = (int)send(c, s.data() + at, (int)(s.size() - at), 0);
#endif
        if ( n <= 0 )
            return;
        at += (size_t)n;
    }
}

static void ReadRequest(TSock c)
{
    char b[4096];
    std::string got;
    while ( got.find("\r\n\r\n") == std::string::npos )
    {
        const int n = (int)recv(c, b, sizeof(b), 0);
        if ( n <= 0 )
            return;
        got.append(b, (size_t)n);
    }
}

static bool g_stopSoon(void *ctx)
{
    return (int32_t)(Ms() - *(uint32_t *)ctx) >= 0;
}

static void Sockets()
{
    SocketTransport t;
    Link link;
    link.gateway = 0x7F000001u;   // (the loopback server stands for the gateway)
    link.local = 0x7F000001u;
    link.mask = 0xFF000000u;
    Check(SocketTransport::InterfaceOf(link.local, &link) && link.ifindex != 0, "the loopback interface", link.iface);
    HttpUrl u;
    HttpMsg m;
    auto at = [&u](uint16_t port) { ParseHttpUrl("http://127.0.0.1:" + std::to_string(port) + "/x", &u); };
    {
        Server s;
        Check(s.Start([](TSock c) { ReadRequest(c); SendAll(c, "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nhello"); }), "server");
        at(s.port);
        Check(t.Http(link, u, HttpGet(u), 100, Ms() + 2000, Cancel(), &m) == NR_OK && m.body == "hello", "socket: a complete reply");
    }
    {
        // a server that sends a byte every 300 ms, for ever: the deadline still ends it
        Server s;
        s.Start([](TSock c) {
            ReadRequest(c);
            SendAll(c, "HTTP/1.1 200 OK\r\n");
            for ( int i = 0; i < 20; i++ )
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(300));
#ifdef MSG_NOSIGNAL
                if ( send(c, "a", 1, MSG_NOSIGNAL) <= 0 )   // (the client hangs up at its deadline: no signal here)
#else
                if ( send(c, "a", 1, 0) <= 0 )   // (SO_NOSIGPIPE on this socket: no signal here)
#endif
                    return;
            }
        });
        at(s.port);
        const uint32_t t0 = Ms();
        const NetResult r = t.Http(link, u, HttpGet(u), 100, Ms() + 1500, Cancel(), &m);
        const uint32_t took = Ms() - t0;
        Check(r == NR_TIMEOUT && took >= 1400 && took <= 2100, "socket: a slow drip meets the deadline", std::to_string(took));
    }
    {
        Server s;
        s.Start([](TSock c) { ReadRequest(c); SendAll(c, "HTTP/1.1 200 OK\r\nX: " + std::string(kHeaderCap * 3, 'a')); });
        at(s.port);
        Check(t.Http(link, u, HttpGet(u), 100, Ms() + 2000, Cancel(), &m) == NR_TOO_BIG, "socket: an oversized header");
    }
    {
        Server s;
        s.Start([](TSock c) { ReadRequest(c); SendAll(c, "HTTP/1.1 200 OK\r\nContent-Length: 999999999\r\n\r\nabc"); });
        at(s.port);
        Check(t.Http(link, u, HttpGet(u), kDescCap, Ms() + 2000, Cancel(), &m) == NR_TOO_BIG, "socket: an oversized declared body");
    }
    {
        Server s;
        s.Start([](TSock c) { ReadRequest(c); SendAll(c, "HTTP/1.1 200 OK\r\n\r\n" + std::string(kSoapCap * 4, 'a')); });
        at(s.port);
        Check(t.Http(link, u, HttpGet(u), kSoapCap, Ms() + 2000, Cancel(), &m) == NR_TOO_BIG, "socket: an oversized body without length");
    }
    {
        Server s;
        s.Start([](TSock c) { ReadRequest(c); SendAll(c, "HTTP/1.1 200 OK\r\nContent-Length: 100\r\n\r\nonly a part"); });
        at(s.port);
        Check(t.Http(link, u, HttpGet(u), 1000, Ms() + 2000, Cancel(), &m) == NR_CUT, "socket: a cut-off reply");
    }
    {
        // the server closes at once while a long request is written: the write fails, no signal ends this test
        Server s;
        s.Start([](TSock c) { (void)c; });
        at(s.port);
        const NetResult r = t.Http(link, u, "POST /x HTTP/1.1\r\n\r\n" + std::string(8u << 20, 'a'), 100, Ms() + 3000, Cancel(), &m);
        Check(r == NR_CUT || r == NR_CONNECT, "socket: a closed connection while writing fails quietly", NetResultName(r));
    }
    {
        // not the gateway: nothing is sent, not even a connection
        Server s;
        s.Start([](TSock c) { ReadRequest(c); });
        HttpUrl other;
        ParseHttpUrl("http://127.0.0.2:" + std::to_string(s.port) + "/x", &other);
        Check(t.Http(link, other, HttpGet(other), 100, Ms() + 500, Cancel(), &m) == NR_REFUSED_ADDR && s.accepted == 0,
              "socket: an address that is not the gateway's: refused, nothing sent");
        s.Stop();
    }
    {
        // a link whose interface cannot be pinned (an index no interface has): nothing is sent, not even a connection
        Server s;
        s.Start([](TSock c) { ReadRequest(c); });
        at(s.port);
        Link bad = link;
        bad.ifindex = 0x7ff1;
        bad.iface = "nosuchif0";
        Check(t.Http(bad, u, HttpGet(u), 100, Ms() + 500, Cancel(), &m) == NR_BIND && s.accepted == 0,
              "socket: the interface cannot be pinned: refused, nothing sent");
        std::vector<std::string> locs;
        Link badSearch = bad;
        badSearch.gateway = 0x7F000002u;   // (a link of a usable shape, its interface one no computer has)
        Check(t.Search(badSearch, Ms() + 200, Cancel(), &locs) == NR_BIND && locs.empty(), "search: the interface cannot be pinned: nothing sent");
        s.Stop();
    }
    {
        // nothing starts after a cancel or after the deadline
        Server s;
        s.Start([](TSock c) { ReadRequest(c); });
        at(s.port);
        uint32_t past = Ms() - 10;
        Cancel now;
        now.fn = &g_stopSoon;
        now.ctx = &past;
        Check(t.Http(link, u, HttpGet(u), 100, Ms() + 500, now, &m) == NR_CANCELLED && t.Http(link, u, HttpGet(u), 100, Ms() - 1, Cancel(), &m) == NR_TIMEOUT,
              "socket: given up or out of time before the connect: nothing starts");
        s.Stop();
        Check(s.accepted == 0, "socket: nothing started: no connection");
    }
    {
        // given up while waiting
        Server s;
        s.Start([](TSock c) { ReadRequest(c); std::this_thread::sleep_for(std::chrono::milliseconds(1500)); });
        at(s.port);
        uint32_t stopAt = Ms() + 300;
        Cancel c;
        c.fn = &g_stopSoon;
        c.ctx = &stopAt;
        const uint32_t t0 = Ms();
        Check(t.Http(link, u, HttpGet(u), 100, Ms() + 5000, c, &m) == NR_CANCELLED && Ms() - t0 < 600, "socket: given up within a slice");
    }
    {
        // the search refuses a link that is not usable (nothing sent)
        std::vector<std::string> locs;
        Link bad;
        Check(t.Search(bad, Ms() + 100, Cancel(), &locs) == NR_REFUSED_ADDR && locs.empty(), "search: no usable link, nothing sent");
        // this computer's own home link, if it has one, is consistent (the gateway on the interface's network)
        Link mine;
        std::string why;
        if ( t.HomeLink(&mine, &why) )
            Check(LinkUsable(mine), "home link: the gateway on the interface's own network");
        else
            printf("note: no home link on this computer (%s)\n", why.c_str());
    }
}

// ------------------------------------------------------------------------------------------------------------ the worker
static bool WaitReply(Worker &w, uint32_t gen, Reply *out, int ms)
{
    for ( int t = 0; t < ms; t += 5 )
    {
        Worker::Event e;
        while ( w.Take(&e) )
            if ( e.reply && e.gen == gen )
            {
                *out = e.r;
                return true;
            }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return false;
}

static bool WaitIdle(Worker &w, int ms)
{
    for ( int t = 0; t < ms; t += 5 )
    {
        if ( w.Idle() )
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return false;
}

static void Workers()
{
    // the worker's own deadline: a router that would answer after 60 s is given up, and the worker says so itself
    {
        StandInRouter *si = new StandInRouter(StandInRouter::SI_SLOW, 60000);
        Worker w{std::unique_ptr<Router>(si), kLeaseSecs, 600};
        Lifecycle lc;
        lc.Set(true, true);
        w.SetGeneration(lc.gen);
        w.Ask(lc.gen, 61234);
        Reply r;
        Check(WaitReply(w, lc.gen, &r, 2000) && r.answer == ANS_TIMED_OUT, "worker deadline: no answer in time, told by the worker");
        Check(lc.Answered(lc.gen, r).changed && lc.Shown() == ST_TIMED_OUT, "worker deadline: shown");
        Check(lc.Set(false, true) == JOB_REMOVE, "off after the deadline");
        w.SetGeneration(lc.gen);
        w.Remove();
        Check(WaitIdle(w, 1000), "off after the deadline: the worker is free again");
        Check(lc.Set(true, true) == JOB_ASK, "on again after the deadline");
        w.SetGeneration(lc.gen);
        w.Ask(lc.gen, 61234);
        Check(WaitReply(w, lc.gen, &r, 2000) && r.answer == ANS_TIMED_OUT, "on again: asked again (and timed out again)");
    }
    // an answer read long after it came (the title screen away during a mission): it still counts
    {
        StandInRouter *si = new StandInRouter(StandInRouter::SI_OK);
        Worker w{std::unique_ptr<Router>(si)};
        Lifecycle lc;
        lc.Set(true, true);
        w.SetGeneration(lc.gen);
        w.Ask(lc.gen, 61234);
        for ( int i = 0; i < 400 && !si->Holds(); i++ )
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        std::this_thread::sleep_for(std::chrono::milliseconds(300));   // the frame reads it late
        Reply r;
        Check(WaitReply(w, lc.gen, &r, 2000) && lc.Answered(lc.gen, r).changed && lc.Shown() == ST_FORWARDED && si->Holds(),
              "a late-read answer is applied, the mapping kept");
    }
    // a renewal that finds the entry gone: told at once; the frame asks once more
    {
        StandInRouter *si = new StandInRouter(StandInRouter::SI_RENEW_FAIL);
        Worker w{std::unique_ptr<Router>(si), 2};
        Lifecycle lc;
        lc.Set(true, true);
        w.SetGeneration(lc.gen);
        w.Ask(lc.gen, 61234);
        Reply r;
        Check(WaitReply(w, lc.gen, &r, 2000) && r.answer == ANS_OK, "first answer ok");
        lc.Answered(lc.gen, r);
        Check(WaitReply(w, lc.gen, &r, 3000) && r.answer == ANS_LOST, "renewal: lost, told");
        const Outcome o = lc.Answered(lc.gen, r);
        Check(o.job == JOB_ASK && lc.Shown() == ST_ASKING && lc.again, "renewal lost: not forwarded any more, asked once more");
    }
    // renewals halfway through each lease
    {
        StandInRouter *si = new StandInRouter(StandInRouter::SI_OK);
        Worker w{std::unique_ptr<Router>(si), 2};
        w.SetGeneration(1);
        w.Ask(1, 61234);
        Reply r;
        Check(WaitReply(w, 1, &r, 2000) && r.answer == ANS_OK, "lease asked");
        const uint32_t t0 = Ms();
        for ( int i = 0; i < 1600 && si->Asks() < 3; i++ )
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        Check(si->Asks() >= 3 && Ms() - t0 >= 1800, "renewed halfway through each lease", std::to_string(si->Asks()));
        w.SetGeneration(2);
        w.Remove();
        Check(WaitIdle(w, 2000) && !si->Holds(), "renewals stop at the end");
    }
    // quit while asking (bounded) and while forwarded (removed)
    {
        StandInRouter *si = new StandInRouter(StandInRouter::SI_SLOW, 60000);
        Worker w{std::unique_ptr<Router>(si)};
        w.SetGeneration(1);
        w.Ask(1, 61234);
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        const uint32_t t0 = Ms();
        Check(w.Quit(kQuitWaitMs) && Ms() - t0 < kQuitWaitMs, "quit during a question: bounded");
    }
    {
        StandInRouter *si = new StandInRouter(StandInRouter::SI_OK);
        Worker w{std::unique_ptr<Router>(si)};
        w.SetGeneration(1);
        w.Ask(1, 61234);
        Reply r;
        Check(WaitReply(w, 1, &r, 2000) && si->Holds(), "forwarded");
        Check(w.Quit(kQuitWaitMs) && !si->Holds() && si->Removes() == 1, "quit: the mapping removed");
    }
    // the real exchange under the worker: a lost add reply, then the end
    {
        StandInIgd *igd = new StandInIgd(Cfg("lostadd"));
        Worker w{std::unique_ptr<Router>(new UpnpRouter(std::unique_ptr<Transport>(igd)))};
        w.SetGeneration(1);
        w.Ask(1, 61234);
        Reply r;
        Check(WaitReply(w, 1, &r, 3000) && r.answer == ANS_OK, "worker + exchange: lost add reply reconciled");
        Check(w.Quit(kQuitWaitMs) && igd->Rules().empty(), "worker + exchange: removed at quit");
    }
}

// the half-lease renewal over the real exchange, against a stand-in gateway whose entries end with their lease (a
// 2 s lease here, the game's is 900 s): renewed before it runs out, alive well past the first lease; a renewal the
// router refuses is told at once, the row stops saying Forwarded and the frame asks once more
static void RenewalExchange()
{
    {
        StandInIgd *igd = new StandInIgd(Cfg("ok"));
        Worker w{std::unique_ptr<Router>(new UpnpRouter(std::unique_ptr<Transport>(igd))), 2};
        Lifecycle lc;
        lc.Set(true, true);
        w.SetGeneration(lc.gen);
        w.Ask(lc.gen, 61234);
        Reply a;
        Check(WaitReply(w, lc.gen, &a, 3000) && a.answer == ANS_OK && a.leaseSecs == 2, "short lease: forwarded", std::to_string(a.leaseSecs));
        lc.Answered(lc.gen, a);
        const uint32_t t0 = Ms();
        int missing = 0, polls = 0, told = 0;
        while ( Ms() - t0 < 5500 )   // nearly three leases
        {
            if ( !igd->Has(61234) )
                missing++;
            polls++;
            Worker::Event e;
            while ( w.Take(&e) )
                if ( e.reply )
                {
                    told++;
                    lc.Answered(e.gen, e.r);
                }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        std::string d;
        Check(missing == 0 && igd->Lapsed() == 0, "short lease: the entry never ran out",
              std::to_string(missing) + " of " + std::to_string(polls) + " polls, " + std::to_string(igd->Lapsed()) + " lapsed");
        Check(igd->Adds() >= 4, "short lease: renewed before each lease ran out", std::to_string(igd->Adds()) + " adds");
        Check(igd->Has(61234, &d) && d.find("UA Reforged co-op ") == 0 && told == 0 && lc.Shown() == ST_FORWARDED,
              "short lease: still ours and forwarded after nearly three leases");
        Check(w.Quit(kQuitWaitMs) && !igd->Has(61234) && igd->Lapsed() == 0, "short lease: removed at quit, not left to run out");
    }
    {
        StandInIgd *igd = new StandInIgd(Cfg("ok"));
        Worker w{std::unique_ptr<Router>(new UpnpRouter(std::unique_ptr<Transport>(igd))), 2};
        Lifecycle lc;
        lc.Set(true, true);
        w.SetGeneration(lc.gen);
        w.Ask(lc.gen, 61234);
        Reply a;
        Check(WaitReply(w, lc.gen, &a, 3000) && a.answer == ANS_OK && !lc.Answered(lc.gen, a).job && lc.Shown() == ST_FORWARDED,
              "refused renewal: forwarded first");
        for ( int i = 0; i < 400 && igd->Adds() < 2; i++ )
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        Check(igd->Adds() == 2, "refused renewal: one renewal went through");
        igd->SetFailAdds(true);   // the router refuses every add from now on
        const uint32_t t0 = Ms();
        Check(WaitReply(w, lc.gen, &a, 3000) && a.answer == ANS_LOST, "refused renewal: told at once");
        const uint32_t took = Ms() - t0;
        Check(took < 2000, "refused renewal: told before the lease would have run out", std::to_string(took));
        const Outcome o = lc.Answered(lc.gen, a);
        Check(o.changed && o.job == JOB_ASK && lc.Shown() == ST_ASKING && lc.again, "refused renewal: not shown as forwarded, asked once more");
        const View v = Describe(lc.Shown(), lc.last.external, lc.again);
        Check(v.value == Locale::ADV_UPNP_ASKING && v.state.id == Locale::ADV_UPNP_MSG_AGAIN, "refused renewal: the row says it is asking again");
        Check(!igd->Has(61234) && igd->Deletes() == 1 && igd->Lapsed() == 0, "refused renewal: our entry removed, not left to run out");
        w.SetGeneration(lc.gen);
        w.Ask(lc.gen, 61234);
        Check(WaitReply(w, lc.gen, &a, 3000) && a.answer == ANS_REFUSED && lc.Answered(lc.gen, a).changed && lc.Shown() == ST_REFUSED,
              "refused renewal: asked once more, the router refuses: shown as refused");
        Check(Describe(lc.Shown(), a.external).value == Locale::ADV_UPNP_REFUSED, "refused renewal: the row says Refused");
        Check(w.Quit(kQuitWaitMs) && !igd->Has(61234), "refused renewal: nothing left at quit");
    }
    {
        // the entry disappears before the renewal (the router restarted): lost, told, asked once more
        StandInIgd *igd = new StandInIgd(Cfg("ok"));
        Worker w{std::unique_ptr<Router>(new UpnpRouter(std::unique_ptr<Transport>(igd))), 2};
        Lifecycle lc;
        lc.Set(true, true);
        w.SetGeneration(lc.gen);
        w.Ask(lc.gen, 61234);
        Reply a;
        Check(WaitReply(w, lc.gen, &a, 3000) && a.answer == ANS_OK, "entry gone: forwarded first");
        lc.Answered(lc.gen, a);
        igd->Forget(61234);
        Check(WaitReply(w, lc.gen, &a, 3000) && a.answer == ANS_LOST && lc.Answered(lc.gen, a).job == JOB_ASK && lc.Shown() == ST_ASKING,
              "entry gone at the renewal: told, not shown as forwarded");
        w.SetGeneration(lc.gen);
        w.Ask(lc.gen, 61234);
        Check(WaitReply(w, lc.gen, &a, 3000) && a.answer == ANS_OK && lc.Answered(lc.gen, a).changed && lc.Shown() == ST_FORWARDED &&
                  igd->Has(61234), "entry gone: asked once more, forwarded again");
        Check(w.Quit(kQuitWaitMs) && !igd->Has(61234), "entry gone: removed at quit");
    }
}

// an earlier run's rule taken over, under the worker: forwarded, then removed at quit and at the session's end
static void LeftoverWorker()
{
    {
        // ... the same, removed by the worker at quit
        StandInIgd *igd = new StandInIgd(Cfg("leftover"));
        Worker w{std::unique_ptr<Router>(new UpnpRouter(std::unique_ptr<Transport>(igd)))};
        Lifecycle lc;
        lc.Set(true, true);
        w.SetGeneration(lc.gen);
        w.Ask(lc.gen, 61234);
        Reply a;
        Check(WaitReply(w, lc.gen, &a, 3000) && a.answer == ANS_OK && lc.Answered(lc.gen, a).changed && lc.Shown() == ST_FORWARDED,
              "an earlier run's rule under the worker: shown forwarded");
        Check(Describe(lc.Shown(), a.external).value == Locale::ADV_UPNP_FORWARDED, "an earlier run's rule: the row says Forwarded");
        Check(w.Quit(kQuitWaitMs) && !igd->Has(61234), "an earlier run's rule under the worker: removed at quit");
    }
    {
        // ... and removed when the session ends (the frame's removal job)
        StandInIgd *igd = new StandInIgd(Cfg("leftover"));
        Worker w{std::unique_ptr<Router>(new UpnpRouter(std::unique_ptr<Transport>(igd)))};
        Lifecycle lc;
        lc.Set(true, true);
        w.SetGeneration(lc.gen);
        w.Ask(lc.gen, 61234);
        Reply a;
        Check(WaitReply(w, lc.gen, &a, 3000) && a.answer == ANS_OK, "an earlier run's rule, session: forwarded");
        Check(lc.Set(true, false) == JOB_REMOVE, "an earlier run's rule, session: ends");
        w.SetGeneration(lc.gen);
        w.Remove();
        Check(WaitIdle(w, 3000) && !igd->Has(61234) && igd->Deletes() == 1, "an earlier run's rule: removed at the session's end");
    }
}

int main()
{
    Addresses();
    StandInExternalPublic() = true;   // from here on the stand-in router's address (203.0.113.9) stands for a public one
    Urls();
    Http();
    Verdicts();
    States();
    Texts();
    Exchange();
    Sockets();
    Workers();
    LeftoverWorker();
    RenewalExchange();
    printf("net_helper_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
