#ifndef UA_MEET_PROTOCOL_H
#define UA_MEET_PROTOCOL_H

#include <algorithm>
#include <map>
#include <vector>
#include "meet_code.h"
#include "reply_code.h"

namespace Meet
{
// The v1 answers contain only ASCII strings, integers, bools, null, arrays
// and objects. Reject duplicate keys, unsupported syntax and trailing data.
struct Value
{
    enum Kind { EMPTY, STRING, NUMBER, BOOL, OBJECT, ARRAY } kind = EMPTY;
    std::string text;
    std::map<std::string, Value> fields;
    std::vector<Value> items;

    const Value &operator[](const char *name) const
    {
        static const Value missing;
        auto it = fields.find(name);
        return it == fields.end() ? missing : it->second;
    }
    std::string String() const { return kind == STRING ? text : std::string(); }
    bool Yes() const { return kind == BOOL && text == "true"; }
    int Number() const { return kind == NUMBER ? std::stoi(text) : 0; }
    uint16_t Port() const
    {
        const int n = Number();
        return n > 0 && n <= 65535 ? (uint16_t)n : 0;
    }
};

class Reader
{
    const std::string &s;
    size_t i = 0;
    bool Take(char c)
    {
        while ( i < s.size() && (s[i] == ' ' || s[i] == '\n' || s[i] == '\r' || s[i] == '\t') ) ++i;
        if ( i >= s.size() || s[i] != c ) return false;
        ++i;
        return true;
    }
    bool Quoted(std::string &out)
    {
        if ( !Take('"') ) return false;
        while ( i < s.size() )
        {
            char c = s[i++];
            if ( c == '"' ) return true;
            if ( c == '\\' )
            {
                if ( i == s.size() ) return false;
                c = s[i++];
                if ( c != '\\' && c != '"' && c != '/' ) return false;
            }
            if ( c < 32 || c > 126 ) return false;
            out += c;
        }
        return false;
    }
    bool Read(Value &v, int depth)
    {
        if ( depth > 5 ) return false;
        if ( Take('{') )
        {
            v.kind = Value::OBJECT;
            if ( Take('}') ) return true;
            do
            {
                std::string key;
                if ( !Quoted(key) || !Take(':') || v.fields.count(key) || !Read(v.fields[key], depth + 1) ) return false;
            } while ( Take(',') );
            return Take('}');
        }
        if ( Take('[') )
        {
            v.kind = Value::ARRAY;
            if ( Take(']') ) return true;
            do
            {
                if ( v.items.size() >= 32 ) return false;
                v.items.emplace_back();
                if ( !Read(v.items.back(), depth + 1) ) return false;
            } while ( Take(',') );
            return Take(']');
        }
        if ( i == s.size() ) return false;
        if ( s[i] == '"' ) { v.kind = Value::STRING; return Quoted(v.text); }
        if ( s.compare(i, 4, "null") == 0 ) { i += 4; return true; }
        if ( s.compare(i, 4, "true") == 0 || s.compare(i, 5, "false") == 0 )
        {
            v.kind = Value::BOOL;
            v.text = s.substr(i, s[i] == 't' ? 4 : 5);
            i += v.text.size();
            return true;
        }
        const size_t start = i;
        while ( i < s.size() && s[i] >= '0' && s[i] <= '9' ) ++i;
        if ( i == start || i - start > 9 || (s[start] == '0' && i - start != 1) ) return false;
        v.kind = Value::NUMBER;
        v.text = s.substr(start, i - start);
        return true;
    }
public:
    explicit Reader(const std::string &str) : s(str) {}
    bool Parse(Value &v)
    {
        v = Value();
        if ( s.size() > 16384 || !Read(v, 0) || v["status"].String().empty() ) return false;
        Take(' '); // skip trailing JSON whitespace
        return i == s.size();
    }
};

struct Address
{
    uint32_t ip = 0, home = 0;
    uint16_t port = 0, homePort = 0;
    ZNDNet::NetAddr six;
    bool Any() const { return ip || six.Is6(); }
    std::string Fields() const
    {
        std::string s;
        if ( ip && port )
            s += ",\"out4\":\"" + InviteCode::IPv4Text(ip) + "\",\"port4\":" + std::to_string(port);
        if ( six.Is6() )
            s += ",\"addr6\":\"" + ZNDNet::Text6(six.ip) + "\",\"port6\":" + std::to_string(six.Port());
        if ( home && homePort && InviteCode::Private4(home) )
            s += ",\"home4\":\"" + InviteCode::IPv4Text(home) + "\",\"home_port\":" + std::to_string(homePort);
        return s;
    }
};

inline Address Candidates(const Value &v, bool loopback)
{
    Address a;
    uint32_t ip = 0;
    const uint16_t p = v["port4"].Port();
    if ( InviteCode::ParseIPv4(v["ip4"].String(), &ip) &&
         ReplyCode::OutsideAddress(ip, p, loopback) && (ip >> 16) != 0xa9fe &&
         ((ip >> 24) != 127 || (loopback && ip == 0x7f000001)) )
    {
        a.ip = ip;
        a.port = p;
    }
    ZNDNet::NetAddr six;
    const uint16_t p6 = v["port6"].Port();
    if ( p6 && ZNDNet::ParseHostPort("[" + v["ip6"].String() + "]:" + std::to_string(p6), &six) &&
         ReplyCode::Outside6(six, false) && !six.scope )
        a.six = six;
    // The main thread must check this against its own interfaces before use.
    if ( v["home_port"].Port() && InviteCode::ParseIPv4(v["home4"].String(), &ip) && InviteCode::Private4(ip) )
    {
        a.home = ip;
        a.homePort = v["home_port"].Port();
    }
    return a;
}

inline bool Key(const std::string &s, uint64_t &key)
{
    if ( s.size() != 8 ) return false;
    key = 0;
    for ( char c : s )
    {
        const int n = InviteCode::SymbolValue(c);
        if ( n < 0 || InviteCode::Alphabet()[n] != c ) return false;
        key = key * 32 + n;
    }
    return true;
}

inline bool Secret(const std::string &s)
{
    return s.size() == 22 && s.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-") == std::string::npos;
}
}
#endif
