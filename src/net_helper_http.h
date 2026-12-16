#ifndef UA_NET_HELPER_HTTP_H
#define UA_NET_HELPER_HTTP_H

// 2026-12-06: the co-op host's router helper (src/net_helper.h), its HTTP: the two requests it sends to the home router
// (the description, a control call) and the judgement of a reply while it arrives: complete, still coming, too big, or
// broken. The header and the body have caps that are checked before anything is kept; a reply is complete only by its
// declared length, its final chunk, or (with neither) the router closing the connection. No sockets here
// (src/net_helper_net.cpp sends and receives; tests/net_helper_test.cpp checks this part alone).

#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "net_helper.h"

namespace NetHelp
{
struct HttpMsg
{
    int status = 0;
    std::string body;
};

enum HttpProgress : uint8_t
{
    HP_MORE = 0,       // not complete yet
    HP_DONE,           // complete: status and body in the message
    HP_TOO_BIG,        // the header or the body is past its cap
    HP_BAD             // not an HTTP reply, a broken length or chunk, or cut off before its end
};

inline std::string LowerAscii(std::string s)
{
    for ( char &c : s )
        if ( c >= 'A' && c <= 'Z' )
            c = (char)(c - 'A' + 'a');
    return s;
}

// a decimal or hexadecimal number of at most `maxDigits` digits, nothing else
inline bool ParseCount(const std::string &s, int base, size_t maxDigits, size_t *out)
{
    if ( s.empty() || s.size() > maxDigits )
        return false;
    size_t v = 0;
    for ( char c : s )
    {
        int d = c >= '0' && c <= '9' ? c - '0' : base == 16 && c >= 'a' && c <= 'f' ? c - 'a' + 10 : base == 16 && c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if ( d < 0 )
            return false;
        v = v * (size_t)base + (size_t)d;
    }
    *out = v;
    return true;
}

// The reply received so far (`buf`), and whether the router closed the connection. Called after every receive.
inline HttpProgress HttpCheck(const std::string &buf, size_t bodyCap, bool closed, HttpMsg *out)
{
    const size_t hdrEnd = buf.find("\r\n\r\n");
    if ( hdrEnd == std::string::npos )
    {
        if ( buf.size() > kHeaderCap )
            return HP_TOO_BIG;
        return closed ? HP_BAD : HP_MORE;
    }
    if ( hdrEnd + 4 > kHeaderCap )
        return HP_TOO_BIG;
    // the status line: HTTP/1.x <3 digits>
    const size_t lineEnd = buf.find("\r\n");
    const std::string status = buf.substr(0, lineEnd);
    if ( status.size() < 12 || (status.compare(0, 9, "HTTP/1.1 ") != 0 && status.compare(0, 9, "HTTP/1.0 ") != 0) )
        return HP_BAD;
    size_t code = 0;
    if ( !ParseCount(status.substr(9, 3), 10, 3, &code) || (status.size() > 12 && status[12] != ' ') )
        return HP_BAD;
    // the headers this needs
    bool haveLength = false, chunked = false;
    size_t length = 0;
    size_t at = lineEnd + 2;
    while ( at < hdrEnd )
    {
        const size_t e = buf.find("\r\n", at);
        const std::string line = buf.substr(at, e - at);
        at = e + 2;
        // no folded line (it starts with a space or tab), a token for a name (no space, no control character)
        if ( line.empty() || line[0] == ' ' || line[0] == '\t' )
            return HP_BAD;
        const size_t colon = line.find(':');
        if ( colon == std::string::npos || colon == 0 )
            return HP_BAD;
        for ( size_t i = 0; i < colon; i++ )
            if ( (unsigned char)line[i] <= 32 || (unsigned char)line[i] >= 127 )
                return HP_BAD;
        for ( char ch : line )
            if ( ch == '\r' || ch == '\n' || ch == '\0' )
                return HP_BAD;
        const std::string name = LowerAscii(line.substr(0, colon));
        std::string value = line.substr(colon + 1);
        while ( !value.empty() && (value[0] == ' ' || value[0] == '\t') )
            value.erase(0, 1);
        while ( !value.empty() && (value.back() == ' ' || value.back() == '\t') )
            value.pop_back();
        if ( name == "content-length" )
        {
            size_t n = 0;
            if ( haveLength || !ParseCount(value, 10, 9, &n) )
                return HP_BAD;
            haveLength = true;
            length = n;
        }
        else if ( name == "transfer-encoding" )
        {
            if ( chunked || LowerAscii(value) != "chunked" )
                return HP_BAD;
            chunked = true;
        }
    }
    if ( chunked && haveLength )
        return HP_BAD;   // two framings at once: which one ends the reply is not clear
    const size_t start = hdrEnd + 4;
    out->status = (int)code;
    if ( chunked )
    {
        std::string body;
        size_t p = start;
        for ( ;; )
        {
            const size_t e = buf.find("\r\n", p);
            if ( e == std::string::npos )
                return buf.size() - p > 16 ? HP_BAD : (closed ? HP_BAD : HP_MORE);
            std::string sz = buf.substr(p, e - p);
            const size_t semi = sz.find(';');
            if ( semi != std::string::npos )
                sz = sz.substr(0, semi);
            size_t n = 0;
            if ( !ParseCount(sz, 16, 8, &n) )
                return HP_BAD;
            if ( n > bodyCap - body.size() )
                return HP_TOO_BIG;
            if ( n == 0 )
            {
                // the last chunk: trailer lines (at most 1 KB) end with an empty line
                const size_t tr = e + 2;
                if ( buf.compare(tr, 2, "\r\n") == 0 )
                {
                    out->body = body;
                    return HP_DONE;
                }
                const size_t end = buf.find("\r\n\r\n", tr);
                if ( end != std::string::npos && end - tr <= 1024 )
                {
                    out->body = body;
                    return HP_DONE;
                }
                if ( buf.size() - tr > 1024 )
                    return HP_BAD;
                return closed ? HP_BAD : HP_MORE;
            }
            if ( buf.size() - (e + 2) < n + 2 )   // (by subtraction: no sum that could wrap)
                return closed ? HP_BAD : HP_MORE;
            if ( buf.compare(e + 2 + n, 2, "\r\n") != 0 )
                return HP_BAD;
            body.append(buf, e + 2, n);
            p = e + 2 + n + 2;
        }
    }
    if ( haveLength )
    {
        if ( length > bodyCap )
            return HP_TOO_BIG;
        if ( buf.size() - start < length )
            return closed ? HP_BAD : HP_MORE;   // cut off before its declared end
        out->body = buf.substr(start, length);
        return HP_DONE;
    }
    if ( buf.size() - start > bodyCap )
        return HP_TOO_BIG;
    if ( !closed )
        return HP_MORE;
    out->body = buf.substr(start);
    return HP_DONE;
}

inline std::string HostField(const HttpUrl &u)
{
    return IPv4Text(u.ip) + ":" + std::to_string(u.port);
}

inline std::string HttpGet(const HttpUrl &u)
{
    return "GET " + u.path + " HTTP/1.1\r\nHost: " + HostField(u) + "\r\nConnection: close\r\nUser-Agent: Game UPnP/1.1\r\n\r\n";
}

inline std::string XmlEscape(const std::string &s)
{
    std::string o;
    for ( char c : s )
        o += c == '&' ? std::string("&amp;") : c == '<' ? std::string("&lt;") : c == '>' ? std::string("&gt;") : std::string(1, c);
    return o;
}

// a control call: the action of the service with its arguments in this order
inline std::string SoapCall(const HttpUrl &u, const std::string &service, const std::string &action,
                            const std::vector<std::pair<std::string, std::string>> &args)
{
    std::string body = "<?xml version=\"1.0\"?>\r\n<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
                       "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:" + action + " xmlns:u=\"" +
                       XmlEscape(service) + "\">";
    for ( const auto &a : args )
        body += "<" + a.first + ">" + XmlEscape(a.second) + "</" + a.first + ">";
    body += "</u:" + action + "></s:Body></s:Envelope>\r\n";
    return "POST " + u.path + " HTTP/1.1\r\nHost: " + HostField(u) + "\r\nConnection: close\r\nUser-Agent: Game UPnP/1.1\r\n"
           "Content-Type: text/xml; charset=\"utf-8\"\r\nSOAPAction: \"" + service + "#" + action + "\"\r\nContent-Length: " +
           std::to_string(body.size()) + "\r\n\r\n" + body;
}

// the search: one M-SEARCH for gateway devices (sent to the multicast group on the home link and to the gateway itself)
inline std::string SsdpSearch()
{
    return "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nST: urn:schemas-upnp-org:device:InternetGatewayDevice:1\r\n"
           "MAN: \"ssdp:discover\"\r\nMX: 2\r\n\r\n";
}

// a search answer's description address ("" when it has none, or is not a reply)
inline std::string SsdpLocation(const std::string &datagram)
{
    if ( datagram.size() > kMaxDatagram || datagram.compare(0, 13, "HTTP/1.1 200 ") != 0 )
        return std::string();   // only a successful search answer
    size_t at = 0;
    while ( (at = datagram.find("\r\n", at)) != std::string::npos )
    {
        at += 2;
        const size_t e = datagram.find("\r\n", at);
        if ( e == std::string::npos )
            break;
        const std::string line = datagram.substr(at, e - at);
        const size_t colon = line.find(':');
        if ( colon != std::string::npos && LowerAscii(line.substr(0, colon)) == "location" )
        {
            std::string v = line.substr(colon + 1);
            while ( !v.empty() && (v[0] == ' ' || v[0] == '\t') )
                v.erase(0, 1);
            while ( !v.empty() && (v.back() == ' ' || v.back() == '\t') )
                v.pop_back();
            return v;
        }
    }
    return std::string();
}
} // namespace NetHelp

#endif
