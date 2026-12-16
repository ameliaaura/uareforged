#ifndef FAKE_SDL_THREAD_H
#define FAKE_SDL_THREAD_H
#include <chrono>
#include <thread>
#include "SDL_mutex.h"
struct SDL_Thread;
typedef int (*SDL_ThreadFunction)(void *);
inline SDL_Thread *SDL_CreateThread(SDL_ThreadFunction, const char *, void *) { return nullptr; }   // never started here
inline void SDL_WaitThread(SDL_Thread *, int *) {}
inline void SDL_Delay(Uint32 ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
inline Uint64 SDL_GetPerformanceCounter()
{
    return (Uint64)std::chrono::steady_clock::now().time_since_epoch().count();
}
#endif
