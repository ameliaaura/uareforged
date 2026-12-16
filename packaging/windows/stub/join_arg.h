/* UA Reforged - the join link start of "UA Reforged.exe" (Windows).
 *
 * Setup.exe registers the uareforged scheme for this user (HKCU\Software\Classes\uareforged) with the command
 *     "<install folder>\UA Reforged.exe" -joinlink "%1"
 * Windows puts the clicked link in place of %1 as it is, so the command line is hostile input: a link holding a quote
 * or a space could add arguments of its own. join_arg_check reads the arguments as one plain text and accepts only
 *     -joinlink <link>   or   -joinlink "<link>"
 * with a link of at most 128 characters made of letters, digits, ':', '/' and '-' (no quote, space, backslash or '%'
 * can be in it, so nothing can break out), starting with "uareforged:". Anything else after -joinlink: the game starts
 * with no arguments at all. The game checks the code inside the link again (src/join_link.h).
 * Plain C (tests/join_link_test.cpp builds it on any system).
 */
#ifndef UA_JOIN_ARG_H
#define UA_JOIN_ARG_H

#include <stddef.h>
#include <wchar.h>

#define JOINARG_MAX 128

static int joinarg_char_ok(wchar_t c)
{
    return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9') || c == L':' || c == L'/' ||
           c == L'-';
}

/* 0: not a join link start (the arguments go on as they are)
 * 1: a join link start; `out` holds "-joinlink <link>" (safe to pass on as it is)
 * -1: a join link start that is not well formed: start with no arguments */
static int join_arg_check(const wchar_t *args, wchar_t *out, size_t outLen)
{
    static const wchar_t marker[] = L"-joinlink";
    static const wchar_t scheme[] = L"uareforged:";
    const size_t mlen = sizeof marker / sizeof marker[0] - 1, slen = sizeof scheme / sizeof scheme[0] - 1;
    const wchar_t *p = args, *link;
    size_t n = 0, i;
    int quoted = 0;
    if (out && outLen)
        out[0] = 0;
    if (!p)
        return 0;
    while (*p == L' ' || *p == L'\t')
        p++;
    if (wcsncmp(p, marker, mlen) != 0 || (p[mlen] != 0 && p[mlen] != L' ' && p[mlen] != L'\t'))
        return 0;
    p += mlen;
    while (*p == L' ' || *p == L'\t')
        p++;
    if (*p == L'"')
    {
        quoted = 1;
        p++;
    }
    link = p;
    while (joinarg_char_ok(*p))
    {
        p++;
        if (++n > JOINARG_MAX)
            return -1;
    }
    if (quoted)
    {
        if (*p != L'"')
            return -1;
        p++;
    }
    while (*p == L' ' || *p == L'\t')
        p++;
    if (*p != 0 || n <= slen)
        return -1;
    for (i = 0; i < slen; i++)
    {
        wchar_t c = link[i];
        if (c >= L'A' && c <= L'Z')
            c = (wchar_t)(c - L'A' + L'a');
        if (c != scheme[i])
            return -1;
    }
    if (!out || outLen < mlen + 1 + n + 1)
        return -1;
    wmemcpy(out, marker, mlen);
    out[mlen] = L' ';
    wmemcpy(out + mlen + 1, link, n);
    out[mlen + 1 + n] = 0;
    return 1;
}

#endif
