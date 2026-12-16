// Start-up profile recovery decisions (src/start_profile.h): an existing profile that cannot be read is never chosen
// for a recovery profile and stays the default; a first run makes SDU7 and publishes it once written and loaded; a
// read-only save folder gives no default change. No SDL, no game data.
//   c++ -std=c++14 -Wall -Isrc tests/start_profile_test.cpp -o start_profile_test
#include "start_profile.h"

#include <cstdio>
#include <set>

static int g_checks = 0, g_failed = 0;

static void Check(bool ok, const char *what)
{
    g_checks++;
    if ( !ok )
    {
        g_failed++;
        printf("FAIL: %s\n", what);
    }
}

int main()
{
    using namespace StartProfile;

    // first run: an empty SAVE folder, no ENV/user.def
    {
        std::set<std::string> folders;
        auto exists = [&](const std::string &n) { return folders.count(n) > 0; };
        Check(RecoveryName(exists) == "SDU7", "first run: SDU7");
        const Outcome o = AfterRecovery(false, false, true, true, true);
        Check(o.publishDefault && !o.pinDefault, "first run: the new profile becomes the default");
    }
    // an existing SDU7 that cannot be read (damaged file, no read permission): never the recovery target
    {
        std::set<std::string> folders = {"SDU7"};
        auto exists = [&](const std::string &n) { return folders.count(n) > 0; };
        Check(RecoveryName(exists) == "SDU7-2", "unreadable SDU7: the recovery goes to a new folder");
        folders.insert("SDU7-2");
        folders.insert("SDU7-3");
        Check(RecoveryName(exists) == "SDU7-4", "the next free folder");
        // ENV/user.def names SDU7, which exists: it stays the default even when the recovery worked
        const Outcome o = AfterRecovery(true, true, true, true, true);
        Check(!o.publishDefault && o.pinDefault, "unreadable default: not redirected, pinned");
    }
    // the default exists but cannot be read, another profile loads instead
    {
        const Outcome o = AfterFallback(true, true);
        Check(!o.publishDefault && o.pinDefault, "fallback: the unreadable default stays the default");
        const Outcome gone = AfterFallback(true, false);
        Check(!gone.publishDefault && !gone.pinDefault, "fallback from a default whose folder is gone: not pinned");
        const Outcome none = AfterFallback(false, false);
        Check(!none.publishDefault && !none.pinDefault, "fallback with no default named: not pinned");
    }
    // a read-only save folder (or a full disk): the folder or the settings could not be written
    {
        Check(!AfterRecovery(false, false, false, false, false).publishDefault, "folder not created: no default");
        Check(AfterRecovery(false, false, false, false, false).pinDefault, "folder not created: nothing published later either");
        Check(!AfterRecovery(false, false, true, false, false).publishDefault, "settings not written: no default");
        Check(!AfterRecovery(false, false, true, true, false).publishDefault, "written but not loaded: no default");
    }
    // the default's folder is gone (deleted): a first run for the default, the new profile may replace it
    Check(AfterRecovery(true, false, true, true, true).publishDefault, "default folder gone: the new profile is published");
    Check(DefaultIsKept(true, true) && !DefaultIsKept(true, false) && !DefaultIsKept(false, false), "DefaultIsKept");

    printf("start_profile: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
