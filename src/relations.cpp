#include "relations.h"

namespace Relations
{
uint8_t g_friends[MAX_OWNERS] = {1 << 0, 1 << 1, 1 << 2, 1 << 3, 1 << 4, 1 << 5, 1 << 6, 1 << 7};
bool g_any = false;

void Reset()
{
    for ( int i = 0; i < MAX_OWNERS; i++ )
        g_friends[i] = (uint8_t)(1 << i);
    g_any = false;
}

bool SetAllied(int a, int b)
{
    if ( a == b || a <= 0 || b <= 0 || a >= MAX_OWNERS || b >= MAX_OWNERS )
        return false;
    g_friends[a] |= (uint8_t)(1 << b);
    g_friends[b] |= (uint8_t)(1 << a);
    g_any = true;
    return true;
}

bool AnyAlliance()
{
    for ( int i = 0; i < MAX_OWNERS; i++ )
        if ( g_friends[i] != (uint8_t)(1 << i) )
            return true;
    return false;
}
}
