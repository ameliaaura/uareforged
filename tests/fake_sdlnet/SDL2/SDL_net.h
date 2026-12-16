#ifndef FAKE_SDL_NET_H
#define FAKE_SDL_NET_H
#include "SDL_mutex.h"
#include "SDL_thread.h"
typedef struct { Uint32 host; Uint16 port; } IPaddress;
typedef struct
{
    int channel;
    Uint8 *data;
    int len;
    int maxlen;
    int status;
    IPaddress address;
} UDPpacket;
typedef struct _UDPsocket *UDPsocket;
inline UDPsocket SDLNet_UDP_Open(Uint16) { return nullptr; }
inline void SDLNet_UDP_Close(UDPsocket) {}
inline IPaddress *SDLNet_UDP_GetPeerAddress(UDPsocket, int) { return nullptr; }
inline int SDLNet_UDP_Send(UDPsocket, int, UDPpacket *) { return 0; }
inline int SDLNet_UDP_RecvV(UDPsocket, UDPpacket **) { return 0; }
#endif
