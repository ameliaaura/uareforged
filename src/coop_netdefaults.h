#ifndef UA_COOP_NETDEFAULTS_H
#define UA_COOP_NETDEFAULTS_H

#include <string>

// The host's automatic network set-up (src/coop_page.cpp): router port forwarding (coopnet.def) and internet without
// router set-up (cooppunch.def) are on unless the profile's file says otherwise. The files are written only when the
// player changes a row, so a file that holds the line is that player's choice and is kept; no file, or one without the
// line, means the new default. The file format is unchanged. No dependencies (tests/coop_netdefaults_test.cpp).
namespace CoopNetDefaults
{

enum Choice { NONE = -1, OFF = 0, ON = 1 };

// the line "<key> 0" or "<key> 1" (its trailing spaces and CR ignored), the first one found
inline Choice Read(const std::string &text, const std::string &key)
{
    size_t at = 0;
    while ( at < text.size() )
    {
        size_t end = text.find('\n', at);
        if ( end == std::string::npos )
            end = text.size();
        std::string line = text.substr(at, end - at);
        at = end + 1;
        while ( !line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t') )
            line.pop_back();
        if ( line.size() == key.size() + 2 && line.compare(0, key.size(), key) == 0 && line[key.size()] == ' ' &&
             (line.back() == '0' || line.back() == '1') )
            return line.back() == '1' ? ON : OFF;
    }
    return NONE;
}

// on, unless the player turned it off
inline bool On(Choice c)
{
    return c != OFF;
}

inline bool RouterOn(bool fileRead, const std::string &text)
{
    return On(fileRead ? Read(text, "router_port_forwarding") : NONE);
}

inline bool PunchOn(bool fileRead, const std::string &text)
{
    return On(fileRead ? Read(text, "without_router_setup") : NONE);
}

}

#endif
