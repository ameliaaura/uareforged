#ifndef UA_NET_FINGERPRINT_H
#define UA_NET_FINGERPRINT_H

// Fingerprint of the gameplay data a network level uses (src/yw_net.cpp SendCRC): the level file, the files it
// includes (followed recursively), the set description of its set, and the rules scripts. The same data gives the
// same fingerprint on every platform and install:
//   - text is compared without carriage returns (CRLF and LF copies of one file are equal);
//   - file names are compared in lower case, with their names and lengths framed in, so files cannot run together;
//   - a missing file counts as "missing" (two installs missing the same file agree; one missing it does not);
//   - nothing from the graphics pack or the chosen look is read (only the original data: levels: and data: paths).
// A difference is a WARNING (players bring their own copy of the 1998 data), never a refusal.
// No engine headers: tests/net_fingerprint_test.cpp checks it on its own.

#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <set>
#include <string>
#include <vector>

namespace NetFingerprint {

constexpr size_t kMaxFiles = 48;          // includes are followed up to this many files in all
constexpr int kMaxDepth = 4;

inline std::string Lower(std::string s)
{
    for (char &c : s)
        c = (char)std::tolower((unsigned char)c);
    return s;
}

// 64-bit FNV-1a over framed, normalised input; folded to the 32-bit checksum field of the network message
struct Hasher
{
    uint64_t h = 1469598103934665603ULL;

    void Byte(uint8_t b) { h ^= b; h *= 1099511628211ULL; }
    void Bytes(const std::string &s) { for (unsigned char c : s) Byte(c); }
    void Frame(const std::string &tag, const std::string &value)
    {
        Bytes(tag);
        Bytes(std::to_string(value.size()));
        Byte(':');
        Bytes(value);
        Byte(0);
    }

    // one file: its lower-case name, then its text without carriage returns (or the word missing)
    void File(const std::string &name, bool present, const std::string &content)
    {
        Frame("name", Lower(name));
        if ( !present )
        {
            Frame("missing", "");
            return;
        }
        std::string text;
        text.reserve(content.size());
        for (char c : content)
            if ( c != '\r' )
                text += c;
        Frame("text", text);
    }

    uint32_t Value() const
    {
        const uint32_t v = (uint32_t)(h ^ (h >> 32));
        return v ? v : 1;   // 0 means "no checksum" in the lobby
    }
};

// The "include <path>" lines of a script, in order (comments after ';' and surrounding spaces ignored)
inline std::vector<std::string> Includes(const std::string &text)
{
    std::vector<std::string> out;
    size_t at = 0;
    while ( at < text.size() )
    {
        size_t end = text.find('\n', at);
        if ( end == std::string::npos )
            end = text.size();
        std::string line = text.substr(at, end - at);
        at = end + 1;
        const size_t semi = line.find(';');
        if ( semi != std::string::npos )
            line.resize(semi);
        size_t i = line.find_first_not_of(" \t\r");
        if ( i == std::string::npos || Lower(line.substr(i, 7)) != "include" || i + 7 >= line.size() ||
             (line[i + 7] != ' ' && line[i + 7] != '\t') )
            continue;
        i = line.find_first_not_of(" \t", i + 7);
        if ( i == std::string::npos )
            continue;
        const size_t j = line.find_first_of(" \t\r", i);
        const std::string path = line.substr(i, j == std::string::npos ? std::string::npos : j - i);
        if ( !path.empty() )
            out.push_back(path);
    }
    return out;
}

// The "set = N" of a level file (0 when there is none)
inline int SetNumber(const std::string &text)
{
    size_t at = 0;
    while ( at < text.size() )
    {
        size_t end = text.find('\n', at);
        if ( end == std::string::npos )
            end = text.size();
        std::string line = Lower(text.substr(at, end - at));
        at = end + 1;
        const size_t i = line.find_first_not_of(" \t");
        if ( i == std::string::npos || line.compare(i, 3, "set") != 0 )
            continue;
        size_t k = line.find_first_not_of(" \t", i + 3);
        if ( k == std::string::npos || line[k] != '=' )
            continue;
        k = line.find_first_not_of(" \t", k + 1);
        if ( k == std::string::npos || !std::isdigit((unsigned char)line[k]) )
            continue;
        return std::atoi(line.c_str() + k);
    }
    return 0;
}

// The whole fingerprint. read(name, &content) returns false for a missing file.
template <typename Reader>
uint32_t Compute(const std::string &levelFile, const std::vector<std::string> &rules, Reader read, bool *complete = nullptr)
{
    if ( complete )
        *complete = true;
    Hasher h;
    std::set<std::string> done;
    struct Item { std::string name; int depth; };
    std::vector<Item> todo;
    todo.push_back({levelFile, 0});
    bool first = true;
    while ( !todo.empty() && done.size() < kMaxFiles )
    {
        const Item it = todo.front();
        todo.erase(todo.begin());
        if ( !done.insert(Lower(it.name)).second )
            continue;
        std::string content;
        const bool present = read(it.name, &content);
        h.File(it.name, present, content);
        if ( first )
        {
            first = false;
            const int set = present ? SetNumber(content) : 0;
            if ( set > 0 )
                todo.push_back({"data:set" + std::to_string(set) + "/scripts/set.sdf", kMaxDepth});   // as the game loads it
        }
        if ( present && it.depth < kMaxDepth )
            for (const std::string &inc : Includes(content))
                todo.push_back({inc, it.depth + 1});
    }
    if ( complete && !todo.empty() )
        *complete = false;
    for (const std::string &r : rules)
    {
        if ( done.size() >= kMaxFiles )
        {
            if ( complete && !done.count(Lower(r)) )
                *complete = false;
            continue;
        }
        if ( done.insert(Lower(r)).second )
        {
            std::string content;
            const bool present = read(r, &content);
            h.File(r, present, content);
        }
    }
    return h.Value();
}

}

#endif
