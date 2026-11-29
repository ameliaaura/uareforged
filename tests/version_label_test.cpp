// The title screen's version label comes from the build's version (src/version.h), never a
// hand-written number. No SDL, no game data:
//   c++ -std=c++14 -Wall -Isrc tests/version_label_test.cpp -o /tmp/vlt && /tmp/vlt
//   (and once more with -DUA_VR_NEWLOOK for the Quest app's label)
#include "version.h"

#include <cstdio>
#include <cstring>
#include <string>

static int checks = 0, failures = 0;
#define CHECK(cond) do { checks++; if ( !(cond) ) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

int main()
{
    const std::string label = Common::ShellLabel();
    const std::string ver = Common::PortVersion;
    // "UA Reforged 0.8.6" (desktop) / "UA Reforged VR 0.9.2" (Quest): the prefix, then the full version
    CHECK(label.compare(0, 12, "UA Reforged ") == 0);
    CHECK(label.size() > ver.size() && label.compare(label.size() - ver.size(), ver.size(), ver) == 0);
    CHECK(label == std::string(Common::ShellPrefix) + ver);
    // three-part version (major.minor.patch), digits and dots only
    int dots = 0;
    bool digits = !ver.empty();
    for (char c : ver)
    {
        if ( c == '.' )
            dots++;
        else if ( c < '0' || c > '9' )
            digits = false;
    }
    CHECK(digits && dots == 2);
    // no internal engine name on the title screen (the credit is on the About page)
    CHECK(label.find("OpenUA") == std::string::npos);
    CHECK(label.find('(') == std::string::npos);
    // the long identity (window title, logs) carries the same version
    CHECK(Common::PortIdentity().find(ver) != std::string::npos);
    std::printf("version_label_test: %s, %d checks, %d failures\n", label.c_str(), checks, failures);
    return failures ? 1 : 0;
}
