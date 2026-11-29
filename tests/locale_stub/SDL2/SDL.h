// Stand-in for <SDL2/SDL.h> in tests/locale_builtin_test.cpp: src/common/common.h (needed by the
// built-in English texts, src/locale/default.cpp) only uses SDL_Rect.
#ifndef LOCALE_STUB_SDL_H
#define LOCALE_STUB_SDL_H
struct SDL_Rect { int x, y, w, h; };
#endif
