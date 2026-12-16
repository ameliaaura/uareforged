#ifndef START_PROFILE_H_INCLUDED
#define START_PROFILE_H_INCLUDED

// Start-up profile recovery (main.cpp yw_initGameWithSettings). Pure, no game headers: tests/start_profile_test.cpp.
//
// A profile that exists but cannot be read (a damaged file, no read permission, a read error) is never written to or
// replaced, and the stored default (ENV/user.def) is not moved away from it because of such a failure. A recovery
// profile is made only when nothing readable exists, and always in a folder that did not exist before. The new
// profile becomes the default only after it was written and loaded, and only when there was no usable default to
// keep (no default named, or the named profile's folder is gone: a first run).

#include <string>

namespace StartProfile
{

// the recovery profile's name: SDU7, then SDU7-2, SDU7-3 ... the first whose folder does not exist ("" if none)
template <class FolderExists>
std::string RecoveryName(FolderExists folderExists)
{
    for (int n = 1; n < 100; n++)
    {
        const std::string cand = (n == 1) ? std::string("SDU7") : "SDU7-" + std::to_string(n);
        if ( !folderExists(cand) )
            return cand;
    }
    return "";
}

// is the named default profile one to keep (it is there, even if it could not be read now)?
inline bool DefaultIsKept(bool defaultNamed, bool defaultFolderExists)
{
    return defaultNamed && defaultFolderExists;
}

struct Outcome
{
    bool publishDefault; // write ENV/user.def now
    bool pinDefault;     // and never from quitting or a won mission until the player picks a profile himself
};

// after another existing profile was loaded instead of the default
inline Outcome AfterFallback(bool defaultNamed, bool defaultFolderExists)
{
    return {false, DefaultIsKept(defaultNamed, defaultFolderExists)};
}

// after a recovery profile was tried: created (a new folder), saved (its settings written), loaded
inline Outcome AfterRecovery(bool defaultNamed, bool defaultFolderExists, bool created, bool saved, bool loaded)
{
    const bool ok = created && saved && loaded;
    const bool publish = ok && !DefaultIsKept(defaultNamed, defaultFolderExists);
    return {publish, !publish};
}

}

#endif
