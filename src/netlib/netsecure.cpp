// The operating system's random generator for the transport's tokens and join-check key (netsecure.h).
#include "netsecure.h"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <bcrypt.h>
#elif defined(__APPLE__) || defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__)
#include <stdlib.h>
#else
#include <cstdio>
#include <cerrno>
#include <sys/random.h>
#endif

namespace ZNDNet
{
namespace Secure
{

bool OsRandom(void *dst, size_t n)
{
    if ( !dst || !n )
        return n == 0;
#if defined(_WIN32)
    return BCryptGenRandom(NULL, (PUCHAR)dst, (ULONG)n, BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
#elif defined(__APPLE__) || defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__)
    arc4random_buf(dst, n);
    return true;
#else
    uint8_t *p = (uint8_t *)dst;
    size_t got = 0;
    while ( got < n )
    {
        const ssize_t r = getrandom(p + got, n - got, 0);
        if ( r < 0 )
        {
            if ( errno == EINTR )
                continue;
            break;
        }
        got += (size_t)r;
    }
    if ( got == n )
        return true;
    // (a kernel older than getrandom): the device
    FILE *f = fopen("/dev/urandom", "rb");
    if ( !f )
        return false;
    const bool ok = fread(p, 1, n, f) == n;
    fclose(f);
    return ok;
#endif
}

}
}
