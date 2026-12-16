/* UA Reforged - the join link's first check (Mac link helper; tests/join_link_test.cpp).
 *
 * A link from the web is hostile input. The helper forwards it to the game only when it is short, plain and ours:
 * at most 128 characters, only letters, digits, ':', '/' and '-', starting with "<scheme>://join/" (any case). The
 * game checks the invite code inside it again (src/join_link.h). Plain C, no dependencies.
 */
#ifndef UA_LINK_CHECK_H
#define UA_LINK_CHECK_H

#include <string.h>

#define UA_LINK_MAX 128

static int ua_link_char_ok(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ':' || c == '/' || c == '-';
}

/* 1: `link` is "<scheme>://join/<something>" in the allowed characters; *rest points at <something> */
static int ua_link_ok(const char *link, const char *scheme, const char **rest)
{
    size_t n, s, i;
    if (!link || !scheme)
        return 0;
    n = strlen(link);
    s = strlen(scheme);
    if (n == 0 || n > UA_LINK_MAX || n <= s + 8)
        return 0;
    for (i = 0; i < n; i++)
        if (!ua_link_char_ok(link[i]))
            return 0;
    for (i = 0; i < s; i++)
    {
        char a = link[i], b = scheme[i];
        if (a >= 'A' && a <= 'Z')
            a = (char)(a - 'A' + 'a');
        if (a != b)
            return 0;
    }
    if (strncmp(link + s, "://", 3) != 0)
        return 0;
    for (i = 0; i < 5; i++)
    {
        char a = link[s + 3 + i];
        if (a >= 'A' && a <= 'Z')
            a = (char)(a - 'A' + 'a');
        if (a != "join/"[i])
            return 0;
    }
    if (rest)
        *rest = link + s + 8;
    return 1;
}

#endif
