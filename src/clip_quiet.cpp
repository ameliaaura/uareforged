#include "clip_quiet.h"

// (macOS: clip_quiet_apple.mm)
#if !defined(__APPLE__)
namespace ClipQuiet
{

bool Allowed()
{
#if defined(__ANDROID__)
    return false;   // Android shows "pasted from your clipboard" on every read the player did not make
#else
    return true;
#endif
}

const char *Why()
{
#if defined(__ANDROID__)
    return "Android tells the player about every clipboard read";
#elif defined(_WIN32)
    return "Windows reads the clipboard without asking";
#else
    return "this system reads the clipboard without asking";
#endif
}

}
#endif
