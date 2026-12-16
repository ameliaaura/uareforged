#ifndef FAKE_SDL_MUTEX_H
#define FAKE_SDL_MUTEX_H
// tests/znd_transport_test.cpp: the network library's SDL calls without SDL (no sockets, no threads are started)
#include <cstdint>
#include <mutex>
typedef uint8_t Uint8;
typedef uint16_t Uint16;
typedef uint32_t Uint32;
typedef uint64_t Uint64;
struct SDL_mutex { std::recursive_mutex m; };   // SDL's mutexes are recursive too
inline SDL_mutex *SDL_CreateMutex() { return new SDL_mutex; }
inline void SDL_DestroyMutex(SDL_mutex *m) { delete m; }
inline int SDL_LockMutex(SDL_mutex *m) { m->m.lock(); return 0; }
inline int SDL_UnlockMutex(SDL_mutex *m) { m->m.unlock(); return 0; }
#endif
