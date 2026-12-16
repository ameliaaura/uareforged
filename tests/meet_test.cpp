// Short invites. Test the service boundary without an engine, network or SDL.
#include "meet_protocol.h"
#include "return_links.h"
#include <map>

// An isolated settings directory, including the temporary file used by atomic writes.
namespace UsageStats
{
static std::map<std::string, std::string> files;
std::string SettingsDir() { return "settings"; }
bool FileRead(const std::string &p, std::string *out, size_t max)
{
    if ( !files.count(p) ) return false;
    *out = files.at(p).substr(0, max);
    return true;
}
bool FileWriteAtomic(const std::string &p, const std::string &data) { files[p] = data; return true; }
bool FileExists(const std::string &p) { return files.count(p) != 0; }
void FileRemove(const std::string &p) { files.erase(p); }
}
#include <cstdio>

int main()
{
    int tested = 0, failed = 0;
    auto check = [&](bool ok, const char *what) {
        ++tested;
        if ( !ok ) { ++failed; std::printf("failed: %s\n", what); }
    };
    using namespace Meet;
    check(Code("k7q-f2m") == "K7QF2M" && Display("K7QF2M") == "K7Q-F2M", "short code spelling");
    check(GroupedCode("k7q-f2m") && !GroupedCode("server") && !GroupedCode("my-pc.local"),
          "a pasted short invite is kept out of address lookup");
    check(Code(" OI l-1X Y ") == "0111XY", "ambiguous letters");
    check(Code("K7QU2M").empty() && Code("K7Q/2M").empty() && Code("K7QF2M-1").empty(), "invalid input");
    const std::string room = "0H1YT0FFP64YAWMGBF32S12TGJ";
    check(Token("r/" + room) == "r=" + room && Room("r=" + room) == "r=" + room, "room spellings");
    check(Room(room).empty() && Room("r=" + room + "0").empty() && Room("r=/" + room.substr(1)).empty(), "reject malformed room");
    Bookmarks links;
    links.Load("player");
    check(links.secret.empty() && links.saved.empty() && UsageStats::files.empty(), "no automatic save");
    links.saved.push_back({"r=" + room, "Host"});
    links.secret.assign(32, 'a');
    check(links.Write(), "save a link");
    links.Load("another player");
    check(links.secret.empty() && links.saved.empty(), "separate profiles");
    links.Load("player");
    check(links.secret.size() == 32 && links.Find("r=" + room) == 0 && links.saved[0].name == "Host", "restart");
    UsageStats::files[links.file + ".tmp"] = UsageStats::files.at(links.file);
    check(Bookmarks::Erase("player") && UsageStats::files.empty(), "erase profile and temporary file");
    links.Load("player");
    check(links.secret.empty() && links.saved.empty(), "a reused name cannot restore an old link");
    uint64_t key = 0;
    check(Key("00000000", key) && key == 0 && Key("ZZZZZZZZ", key) && key == InviteCode::kKeyMask, "join key range");
    check(!Key("ABCDEFGO", key) && !Key("ABCDE", key) && !Key("abcdefgh", key), "strict wire key");
    check(Secret("Abcd01234_56789-ABCDxy") && !Secret("Abcd01234_56789+ABCDxy"), "host secret");
    Value v;
    for ( const std::string &s : std::vector<std::string>{
            "", "null", "{}", "<html>", "{\"status\":true}", "{\"status\":\"ok\",}", "{\"status\":\"ok\"}x",
            "{\"status\":\"ok\",\"status\":\"open\"}", "{\"status\":\"ok\",\"port\":001}",
            "{\"status\":\"ok\",\"host\":[[[[[[]]]]]]}", "{\"status\":\"ok\"}" + std::string(16384, ' ') } )
        check(!Reader(s).Parse(v), "malformed, ambiguous or oversized response");
    check(Reader(R"({"status":"ok","guests":[{"ip4":"203.0.113.2","port4":51234,"ip6":null}],"posted":true})").Parse(v)
          && v["guests"].items.size() == 1 && v["posted"].Yes() &&
          Candidates(v["guests"].items[0], false).port == 51234, "guest list");
    auto endpoint = [&](std::string ip, std::string port, bool local = false) {
        const std::string body = "{\"status\":\"ok\",\"ip4\":\"" + ip + "\",\"port4\":" + port + "}";
        return Reader(body).Parse(v) && Candidates(v, local).Any();
    };
    for ( const char *ip : {"127.0.0.1","10.0.0.3","192.168.1.2","169.254.1.1","0.1.2.3","224.1.1.1","255.255.255.255","host.name"} )
        check(!endpoint(ip, "4321"), "only public unicast destinations");
    for ( const char *port : {"0","65536","null","\"8888\"","-1"} )
        check(!endpoint("203.0.113.1", port), "port range and type");
    check(endpoint("127.0.0.1", "4334", true) && !endpoint("127.0.0.2", "4334", true), "local stand-in only");
    for ( const char *ip : {"::","::1","ff02::1","fe80::1","::ffff:127.0.0.1","2001:db8::2"} )
    {
        const std::string body = std::string("{\"status\":\"ok\",\"ip6\":\"") + ip + "\",\"port6\":4567}";
        check(Reader(body).Parse(v) && !Candidates(v, false).Any(), "unusable IPv6 destination");
    }
    check(Reader(R"({"status":"ok","ip6":"2606:4700:4700::1111","port6":65535,"ip4":"127.0.0.1","port4":8})").Parse(v) &&
          Candidates(v, false).six.Port() == 65535 && !Candidates(v, false).ip, "keep usable family only");
    std::printf("short invite: %d checks, %d failed\n", tested, failed);
    return failed ? 1 : 0;
}
