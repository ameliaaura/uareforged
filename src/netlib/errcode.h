#ifndef ZNDNET_ERRCODE_H_INCLUDED
#define ZNDNET_ERRCODE_H_INCLUDED

namespace ZNDNet
{

enum ERR_SES
{
    ERR_SES_CREATE = 0x00,
    ERR_SES_JOIN   = 0x01,
};

enum
{
    ERR_CONN_TIMEOUT    = 0x00,
    ERR_CONN_FULL       = 0x01,
    ERR_CONN_NAME       = 0x02,
    ERR_CONN_CLOSED     = 0x03, // the session is closed to new users (game started)
    ERR_CONN_VERSION    = 0x04, // the join identity differs; the server's identity follows (u8 size + text)
    ERR_CONN_SECRET     = 0x05, // the host needs a join secret and this one was missing or wrong
    ERR_CONN_ASKING     = 0x06, // not refused yet: the host's player is being asked (a home joiner without the secret);
                                // the joiner goes on sending its join until the answer
    ERR_CONN_DENIED     = 0x07, // the host's player did not let this joiner in (or did not answer in time)

    ERR_DISCONNECT_TIMEOUT = 0x00,
    ERR_DISCONNECT_SERVER  = 0x01,
};

// The reason byte a session host puts on a disconnect (0: none given, as every host before these). The game names the
// others it uses (src/windp.h kKick*); these two the network library itself sends.
enum
{
    DISCONNECT_HOST_QUIT = 2,   // the host closed its session (its player left)
    DISCONNECT_TIMED_OUT = 3,   // the host stopped hearing this user (no answer to its pings in time) and let it go
};

}


#endif
