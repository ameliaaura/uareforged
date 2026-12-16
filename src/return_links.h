#ifndef UA_RETURN_LINKS_H
#define UA_RETURN_LINKS_H

#include "meet_code.h"
#include "invite_message.h"
#include "usage_stats.h"
#include <sstream>
#include <vector>

namespace UsageStats
{
bool FileRead(const std::string &, std::string *, size_t);
void FileRemove(const std::string &);
bool FileExists(const std::string &);
bool FileWriteAtomic(const std::string &, const std::string &);
}

// Local bookmarks. A label is only a reminder of a callsign. It is
// never peer identity, proof of friendship or permission to enter.
namespace Meet
{
struct Bookmarks
{
    struct Entry { std::string id, name; };
    std::string file, secret;
    std::vector<Entry> saved;

    static std::string Hex(const uint8_t *p, size_t n)
    {
        std::string value;
        static const char digits[] = "0123456789abcdef";
        for ( size_t i = 0; i < n; ++i )
        {
            value += digits[p[i] >> 4];
            value += digits[p[i] & 15];
        }
        return value;
    }

    static std::string Path(const std::string &profile)
    {
        const std::string dir = UsageStats::SettingsDir();
        if ( dir.empty() || profile.empty() || profile.size() > 80 ) return {};
        return dir + "/coop-links-" + Hex((const uint8_t*)profile.data(), profile.size()) + ".txt";
    }

    // Profile names can be reused. Keep local credentials outside shared
    // campaign saves, and remove them before the name becomes available.
    static bool Erase(const std::string &profile)
    {
        const std::string path = Path(profile);
        if ( path.empty() ) return true;
        UsageStats::FileRemove(path + ".tmp");
        UsageStats::FileRemove(path);
        return !UsageStats::FileExists(path) && !UsageStats::FileExists(path + ".tmp");
    }

    void Load(const std::string &profile)
    {
        *this = {};
        file = Path(profile);
        if ( file.empty() ) return;
        std::string data;
        if ( !UsageStats::FileRead(file, &data, 4096) ) return;
        std::istringstream in(data);
        std::string line;
        if ( !std::getline(in, line) || line != "UAR1" || !std::getline(in, line) ) return;
        if ( line.size() == 32 && line.find_first_not_of("0123456789abcdef") == std::string::npos ) secret = line;
        while ( saved.size() < 4 && std::getline(in, line) )
        {
            const auto id = Room(line.substr(0, 28));
            if ( !id.empty() && line.size() > 29 && line[28] == ' ' && Find(id) < 0 )
                saved.push_back({id, InviteMessage::CleanName(line.substr(29, 32))});
        }
    }
    int Find(const std::string &id) const
    {
        for ( size_t i = 0; i < saved.size(); ++i )
            if ( saved[i].id == id ) return (int)i;
        return -1;
    }
    static std::string NewSecret()
    {
        uint8_t bytes[16];
        return UsageStats::OsRandom(bytes) ? Hex(bytes, sizeof(bytes)) : std::string();
    }
    bool Write() const
    {
        if ( file.empty() ) return false;
        std::string text = "UAR1\n" + secret + "\n";
        for ( const auto &e : saved ) text += e.id + " " + e.name + "\n";
        return UsageStats::FileWriteAtomic(file, text);
    }
};
}
#endif
